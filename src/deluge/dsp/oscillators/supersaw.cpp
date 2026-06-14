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

// Per-saw frequency-ratio offset (Q31) at the maximum per-step detune. Using non-linear "golden"
// spacing (1.0, 0.4, 0.15) to avoid harmonic clumping and create a lush, airy shimmer.
constexpr int32_t kRatioAtMaxStep[kNumSupersawSaws] = {
    -80000000, // -3 -> ~65 cents
    -30000000, // -2 -> ~24 cents
    -12000000, // -1 -> ~10 cents
    0,         //  0
    12000000,  // +1 -> ~10 cents
    30000000,  // +2 -> ~24 cents
    80000000,  // +3 -> ~65 cents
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

[[gnu::always_inline]] inline int32_t supersawParamToQ31Norm(int32_t value) {
	// Unidirectional mapping: map bipolar Deluge param [-2^31, 2^31-1] to [0, 2^31-1].
	// This ensures the knob feels like a simple 0-max scaler.
	uint32_t u = (uint32_t)value + 0x80000000u;
	return (int32_t)(u >> 1);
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

void computeGains(int32_t sideMixNorm, int32_t (&gainQ31)[kNumSupersawSaws]) {
	// Center saw is the anchor, fixed at 0.6. Side saws blend in linearly from 0 to 0.45.
	// Linear scaling makes the knob feel predictable and avoids "thin spots".
	const int32_t sideGain = (int32_t)(((int64_t)sideMixNorm * 966367641) >> 31); // 0.45 in Q31

	for (int32_t i = 0; i < kNumSupersawSaws; ++i) {
		gainQ31[i] = (i == kSupersawCentreSaw) ? 1288490188 : sideGain; // 0.6 in Q31
	}
}

} // namespace

void renderSupersaw(uint32_t phaseIncrement, int32_t detune, int32_t sideMix, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, bool stereo, int32_t* bufferStart,
                    int32_t numSamples) {
	AudioEngine::logAction("Osc:Supersaw");

	const int32_t detuneNorm = supersawParamToQ31Norm(detune);
	const int32_t sideMixNorm = supersawParamToQ31Norm(sideMix);

	// Linear detune scaling for predictable resolution.
	const int32_t detuneScale = kDetuneScaleBase + supersawScaleQ31(detuneNorm, kDetuneScaleRange);

	uint32_t perSawIncrement[kNumSupersawSaws];
	for (int32_t i = 0; i < kNumSupersawSaws; ++i) {
		perSawIncrement[i] = supersawApplyDetune(phaseIncrement, supersawScaleQ31(kRatioAtMaxStep[i], detuneScale));
	}

	int32_t gainQ31[kNumSupersawSaws];
	computeGains(sideMixNorm, gainQ31);

	// HPF state for side-oscillator mix (300Hz cutoff at 44.1kHz).
	// zL/zR store the LPF state; HPF = input - LPF.
	int32_t& zL = (int32_t&)phases[7];
	int32_t& zR = (int32_t&)phases[8];
	constexpr int32_t kAlpha = 2800; // ~0.042 in Q16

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
			int64_t sideAccL = 0;
			int64_t sideAccR = 0;
			int64_t centreAccL = 0;
			int64_t centreAccR = 0;

			for (int32_t k = 0; k < kNumSupersawSaws; ++k) {
				phases[k] += perSawIncrement[k];
				int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
				if (k == kSupersawCentreSaw) {
					centreAccL = (int64_t)saw * gainL[k];
					centreAccR = (int64_t)saw * gainR[k];
				}
				else {
					sideAccL += (int64_t)saw * gainL[k];
					sideAccR += (int64_t)saw * gainR[k];
				}
			}

			// Apply HPF to the side-mix only. Use 64-bit precision to prevent wrap-around
			// when sideSum exceeds the 32-bit range before saturation.
			int64_t sideSumL = sideAccL >> kSupersawAccumulatorShift;
			int64_t sideSumR = sideAccR >> kSupersawAccumulatorShift;
			zL += (int32_t)((sideSumL - zL) * kAlpha >> 16);
			zR += (int32_t)((sideSumR - zR) * kAlpha >> 16);
			sideSumL -= zL;
			sideSumR -= zR;

			int32_t outL = supersawSatI32(sideSumL + (centreAccL >> kSupersawAccumulatorShift));
			int32_t outR = supersawSatI32(sideSumR + (centreAccR >> kSupersawAccumulatorShift));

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
		int64_t sideAcc = 0;
		int64_t centreAcc = 0;

		for (int32_t k = 0; k < kNumSupersawSaws; ++k) {
			phases[k] += perSawIncrement[k];
			int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
			if (k == kSupersawCentreSaw) {
				centreAcc = (int64_t)saw * gainQ31[k];
			}
			else {
				sideAcc += (int64_t)saw * gainQ31[k];
			}
		}

		// Apply HPF to the side-mix only.
		int64_t sideSum = sideAcc >> kSupersawAccumulatorShift;
		zL += (int32_t)((sideSum - zL) * kAlpha >> 16);
		sideSum -= zL;

		int32_t out = supersawSatI32(sideSum + (centreAcc >> kSupersawAccumulatorShift));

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
