/*
 * Copyright © 2026 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#include "supersaw.h"
#include "band_limited_saw.h"
#include "util/fixedpoint.h"
#include <algorithm>
#include <cmath>

// See the note in hypersaw.cpp: forward-declare just the logging hook rather than pulling in the
// full audio_engine.h, so this oscillator stays cheap to unit-test in isolation.
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

constexpr int32_t kNumSupersawSaws = 7;
constexpr int32_t kSupersawCentreSaw = 3;
constexpr int32_t kSupersawAccumulatorShift = 27;
constexpr int32_t kSupersawQ15One = 32768;

// Per-saw frequency-ratio offset (Q31) at the maximum per-step detune of ~20 cents, indexed by
// saw 0..6 (steps -3..+3). At max the whole stack spans about ±60 cents.
constexpr int32_t kRatioAtMaxStep[kNumSupersawSaws] = {
    -73151177, // -3 -> -60 cents
    -49048594, // -2 -> -40 cents
    -24665953, // -1 -> -20 cents
    0,         //  0
    24952558,  // +1 -> +20 cents
    50195051,  // +2 -> +40 cents
    75730847,  // +3 -> +60 cents
};

// Fixed stereo positions used when the side saws are present. The centre saw stays centred.
constexpr int32_t kPan[kNumSupersawSaws] = {
    -2147483647, // -3 -> hard left
    -1431655765, // -2 -> 2/3 left
    -715827882,  // -1 -> 1/3 left
    0,           //  0 -> centre
    715827882,   // +1 -> 1/3 right
    1431655765,  // +2 -> 2/3 right
    2147483647,  // +3 -> hard right
};

// Detune param maps to a step scale of 3/20 (min) .. 1.0 (max) of kRatioAtMaxStep.
constexpr int32_t kDetuneScaleBase = 322122547;   // 0.15 in Q31 (= 3-cent step / 20-cent step)
constexpr int32_t kDetuneScaleRange = 1825361101; // 0.85 in Q31

[[gnu::always_inline]] inline uint32_t supersawAbsParam(int32_t value) {
	if (value == INT32_MIN) {
		return 0x80000000u;
	}
	return value < 0 ? (uint32_t)-value : (uint32_t)value;
}

[[gnu::always_inline]] inline int32_t supersawParamToQ31Norm(int32_t value) {
	uint32_t absValue = supersawAbsParam(value);
	if (absValue >= 0x40000000u) {
		return 0x7FFFFFFF;
	}
	return (int32_t)(absValue << 1);
}

[[gnu::always_inline]] inline int32_t supersawQ31ToQ15(int32_t value) {
	return std::min<int32_t>((int32_t)(((int64_t)value + 32767) >> 16), kSupersawQ15One);
}

[[gnu::always_inline]] inline int32_t supersawSmoothstepQ15(int32_t value) {
	int32_t v2 = (int32_t)(((int64_t)value * value) >> 15);
	int32_t v3 = (int32_t)(((int64_t)v2 * value) >> 15);
	return std::clamp<int32_t>(3 * v2 - 2 * v3, 0, kSupersawQ15One);
}

[[gnu::always_inline]] inline int32_t supersawScaleQ31(int32_t a, int32_t b) {
	return (int32_t)(((int64_t)a * b) >> 31);
}

[[gnu::always_inline]] inline uint32_t supersawApplyDetune(uint32_t phaseIncrement, int32_t detuneQ31) {
	int32_t delta = (int32_t)(((int64_t)(int32_t)phaseIncrement * detuneQ31) >> 31);
	return phaseIncrement + (uint32_t)delta;
}

[[gnu::always_inline]] inline int32_t supersawSatI32(int64_t v) {
	if (v > 2147483647) {
		return 2147483647;
	}
	if (v < -2147483647) {
		return -2147483647;
	}
	return (int32_t)v;
}

void computeMonoGains(int32_t sideMixNorm, int32_t (&gainQ31)[kNumSupersawSaws]) {
	const float side = supersawSmoothstepQ15(supersawQ31ToQ15(sideMixNorm)) * (1.0f / (float)kSupersawQ15One);
	const float norm = 1.0f / std::sqrt(1.0f + 6.0f * side * side);

	for (int32_t i = 0; i < kNumSupersawSaws; ++i) {
		const float raw = (i == kSupersawCentreSaw) ? 1.0f : side;
		gainQ31[i] = (int32_t)std::lround(raw * norm * 2147483647.0f);
	}
}

} // namespace

void renderSupersaw(uint32_t phaseIncrement, int32_t detune, int32_t sideMix, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, bool stereo, int32_t* bufferStart,
                    int32_t numSamples) {
	AudioEngine::logAction("Osc:Supersaw");

	const int32_t detuneNorm = supersawParamToQ31Norm(detune);
	const int32_t sideMixNorm = supersawParamToQ31Norm(sideMix);

	// Square the normalized detune so low PULSE WIDTH settings stay subtle, then open quickly near
	// the top of the range.
	const int32_t detuneCurve = supersawScaleQ31(detuneNorm, detuneNorm);
	const int32_t detuneScale = kDetuneScaleBase + supersawScaleQ31(detuneCurve, kDetuneScaleRange);

	uint32_t perSawIncrement[kNumSupersawSaws];
	for (int32_t i = 0; i < kNumSupersawSaws; ++i) {
		perSawIncrement[i] = supersawApplyDetune(phaseIncrement, supersawScaleQ31(kRatioAtMaxStep[i], detuneScale));
	}

	int32_t gainQ31[kNumSupersawSaws];
	computeMonoGains(sideMixNorm, gainQ31);

	int32_t amplitudeNow = amplitude;

	if (stereo) {
		int32_t gainL[kNumSupersawSaws];
		int32_t gainR[kNumSupersawSaws];
		for (int32_t i = 0; i < kNumSupersawSaws; ++i) {
			float panF = (float)kPan[i] * (1.0f / 2147483648.0f);
			gainL[i] = (int32_t)((float)gainQ31[i] * std::sqrt(1.0f - panF));
			gainR[i] = (int32_t)((float)gainQ31[i] * std::sqrt(1.0f + panF));
		}

		for (int32_t i = 0; i < numSamples; ++i) {
			int64_t accL = 0;
			int64_t accR = 0;
			for (int32_t k = 0; k < kNumSupersawSaws; ++k) {
				phases[k] += perSawIncrement[k];
				int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
				accL += (int64_t)saw * gainL[k];
				accR += (int64_t)saw * gainR[k];
			}
			int32_t outL = supersawSatI32(accL >> kSupersawAccumulatorShift);
			int32_t outR = supersawSatI32(accR >> kSupersawAccumulatorShift);

			if (applyAmplitude) {
				amplitudeNow += amplitudeIncrement;
				bufferStart[i << 1] =
				    multiply_accumulate_32x32_rshift32_rounded(bufferStart[i << 1], outL, amplitudeNow);
				bufferStart[(i << 1) + 1] =
				    multiply_accumulate_32x32_rshift32_rounded(bufferStart[(i << 1) + 1], outR, amplitudeNow);
			}
			else {
				bufferStart[i << 1] = outL;
				bufferStart[(i << 1) + 1] = outR;
			}
		}
		return;
	}

	for (int32_t i = 0; i < numSamples; ++i) {
		int64_t acc = 0;
		for (int32_t k = 0; k < kNumSupersawSaws; ++k) {
			phases[k] += perSawIncrement[k];
			int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
			acc += (int64_t)saw * gainQ31[k];
		}
		int32_t out = supersawSatI32(acc >> kSupersawAccumulatorShift);

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], out, amplitudeNow);
		}
		else {
			bufferStart[i] = out;
		}
	}
}

} // namespace deluge::dsp
