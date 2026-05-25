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

#include "hypersaw.h"
#include "band_limited_saw.h"
#include "util/fixedpoint.h"
#include <algorithm>
#include <cmath>

// Forward-declare only the cpuDireness global and the logging hook we actually use. Including
// the full audio_engine.h header would drag in Song / Output / scheduler_api / FatFs etc.,
// which makes unit-testing the oscillator in isolation much harder.
namespace AudioEngine {
extern int32_t cpuDireness;
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

constexpr int32_t kNumHypersawSaws = 9;
constexpr int32_t kCentreSaw = 4;
constexpr int32_t kQ15One = 32768;

// Virus-inspired 9-saw spread table, indexed -4..+4. Values are frequency-ratio offsets in Q31,
// landing near ±12, ±27, ±55 and ±110 cents at full PULSE WIDTH.
constexpr int32_t kDetuneAtFullSpread[kNumHypersawSaws] = {
    -132193000, // -4 -> -110 cents
    -67149200,  // -3 ->  -55 cents
    -33228200,  // -2 ->  -27 cents
    -14832600,  // -1 ->  -12 cents
    0,          //  0
    14935740,   // +1 ->  +12 cents
    33749800,   // +2 ->  +27 cents
    69318500,   // +3 ->  +55 cents
    140866000,  // +4 -> +110 cents
};

[[gnu::always_inline]] inline uint32_t absParam(int32_t value) {
	if (value == INT32_MIN) {
		return 0x80000000u;
	}
	return value < 0 ? (uint32_t)-value : (uint32_t)value;
}

[[gnu::always_inline]] inline int32_t paramToQ31Norm(int32_t value) {
	uint32_t absValue = absParam(value);
	if (absValue >= 0x40000000u) {
		return 0x7FFFFFFF;
	}
	return (int32_t)(absValue << 1);
}

[[gnu::always_inline]] inline int32_t q31ToQ15(int32_t value) {
	return std::min<int32_t>((int32_t)(((int64_t)value + 32767) >> 16), kQ15One);
}

[[gnu::always_inline]] inline int32_t smoothstepQ15(int32_t value) {
	int32_t v2 = (int32_t)(((int64_t)value * value) >> 15);
	int32_t v3 = (int32_t)(((int64_t)v2 * value) >> 15);
	return std::clamp<int32_t>(3 * v2 - 2 * v3, 0, kQ15One);
}

int32_t rampSegmentQ15(int32_t value, int32_t start, int32_t end) {
	if (value <= start) {
		return 0;
	}
	if (value >= end) {
		return kQ15One;
	}
	int32_t t = (int32_t)(((int64_t)(value - start) * kQ15One) / (end - start));
	return smoothstepQ15(t);
}

// Scale a detune ratio by the spread param. Both inputs are Q31; output is Q31.
[[gnu::always_inline]] inline int32_t scaleDetune(int32_t ratioQ31, int32_t spreadQ31) {
	return (int32_t)(((int64_t)ratioQ31 * spreadQ31) >> 31);
}

// Apply a fractional detune to a phase increment.
[[gnu::always_inline]] inline uint32_t applyDetune(uint32_t phaseIncrement, int32_t detuneQ31) {
	int32_t delta = (int32_t)(((int64_t)(int32_t)phaseIncrement * detuneQ31) >> 31);
	return phaseIncrement + (uint32_t)delta;
}

[[gnu::always_inline]] inline int32_t satToQ31(int64_t v) {
	if (v > 2147483647) {
		return 2147483647;
	}
	if (v < -2147483647) {
		return -2147483647;
	}
	return (int32_t)v;
}

void computeWeights(int32_t spreadNorm, int32_t mixNorm, int32_t (&weightsQ15)[kNumHypersawSaws]) {
	int32_t mixQ15 = q31ToQ15(mixNorm);

	float raw[kNumHypersawSaws] = {};
	raw[kCentreSaw] = 1.0f;

	const float pair1 = rampSegmentQ15(mixQ15, 0, 8192) * (1.0f / (float)kQ15One);
	const float pair2 = rampSegmentQ15(mixQ15, 8192, 16384) * (1.0f / (float)kQ15One);
	const float pair3 = rampSegmentQ15(mixQ15, 16384, 24576) * (1.0f / (float)kQ15One);
	const float pair4 = rampSegmentQ15(mixQ15, 24576, kQ15One) * (1.0f / (float)kQ15One);

	raw[3] = raw[5] = pair1;
	raw[2] = raw[6] = pair2;
	raw[1] = raw[7] = pair3;
	raw[0] = raw[8] = pair4;

	float sum = 0.0f;
	float sumSquares = 0.0f;
	for (float weight : raw) {
		sum += weight;
		sumSquares += weight * weight;
	}

	const float coherentNorm = 1.0f / sum;
	const float rmsNorm = 1.0f / std::sqrt(sumSquares);
	const float spreadF = (float)spreadNorm * (1.0f / 2147483647.0f);
	const float norm = coherentNorm + (rmsNorm - coherentNorm) * spreadF;

	for (int32_t i = 0; i < kNumHypersawSaws; ++i) {
		weightsQ15[i] = (int32_t)std::lround(raw[i] * norm * (float)kQ15One);
	}
}

void computeDireWeights(int32_t spreadNorm, int32_t mixNorm, int32_t (&weightsQ15)[3]) {
	const float side = smoothstepQ15(q31ToQ15(mixNorm)) * (1.0f / (float)kQ15One);
	const float raw[3] = {side, 1.0f, side};
	const float sum = raw[0] + raw[1] + raw[2];
	const float sumSquares = raw[0] * raw[0] + raw[1] * raw[1] + raw[2] * raw[2];
	const float coherentNorm = 1.0f / sum;
	const float rmsNorm = 1.0f / std::sqrt(sumSquares);
	const float spreadF = (float)spreadNorm * (1.0f / 2147483647.0f);
	const float norm = coherentNorm + (rmsNorm - coherentNorm) * spreadF;

	for (int32_t i = 0; i < 3; ++i) {
		weightsQ15[i] = (int32_t)std::lround(raw[i] * norm * (float)kQ15One);
	}
}

} // namespace

void renderHypersaw(uint32_t phaseIncrement, int32_t spread, int32_t mix, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	AudioEngine::logAction("Osc:Hypersaw");

	const int32_t spreadNorm = paramToQ31Norm(spread);
	const int32_t mixNorm = paramToQ31Norm(mix);
	const bool direMode = AudioEngine::cpuDireness >= 4;

	uint32_t perSawIncrement[kNumHypersawSaws];
	for (int32_t i = 0; i < kNumHypersawSaws; ++i) {
		int32_t detune = scaleDetune(kDetuneAtFullSpread[i], spreadNorm);
		perSawIncrement[i] = applyDetune(phaseIncrement, detune);
	}

	int32_t amplitudeNow = amplitude;

	if (direMode) {
		constexpr int32_t kDireIndices[3] = {2, kCentreSaw, 6};
		int32_t direWeightsQ15[3];
		computeDireWeights(spreadNorm, mixNorm, direWeightsQ15);

		for (int32_t i = 0; i < numSamples; ++i) {
			int64_t weighted = 0;
			for (int32_t k = 0; k < 3; ++k) {
				const int32_t sawIndex = kDireIndices[k];
				phases[sawIndex] += perSawIncrement[sawIndex];
				int32_t saw = bandLimitedSawQ27(phases[sawIndex], perSawIncrement[sawIndex]);
				weighted += (int64_t)saw * direWeightsQ15[k];
			}
			int32_t mixed = satToQ31((weighted >> 15) << 4);

			if (applyAmplitude) {
				amplitudeNow += amplitudeIncrement;
				bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], mixed, amplitudeNow);
			}
			else {
				bufferStart[i] = mixed;
			}
		}

		for (int32_t i = 0; i < kNumHypersawSaws; ++i) {
			if (i != kDireIndices[0] && i != kDireIndices[1] && i != kDireIndices[2]) {
				phases[i] += perSawIncrement[i] * (uint32_t)numSamples;
			}
		}
		return;
	}

	int32_t weightsQ15[kNumHypersawSaws];
	computeWeights(spreadNorm, mixNorm, weightsQ15);

	for (int32_t i = 0; i < numSamples; ++i) {
		int64_t weighted = 0;
		for (int32_t k = 0; k < kNumHypersawSaws; ++k) {
			phases[k] += perSawIncrement[k];
			int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
			weighted += (int64_t)saw * weightsQ15[k];
		}
		int32_t mixed = satToQ31((weighted >> 15) << 4);

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], mixed, amplitudeNow);
		}
		else {
			bufferStart[i] = mixed;
		}
	}
}

} // namespace deluge::dsp
