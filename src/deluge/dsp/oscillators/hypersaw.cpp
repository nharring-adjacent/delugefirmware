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
#include "util/waves.h"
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

[[gnu::always_inline]] inline int32_t paramToQ31Norm(int32_t value) {
	// Unidirectional mapping: map bipolar Deluge param [-2^31, 2^31-1] to [0, 2^31-1].
	uint32_t u = (uint32_t)value + 0x80000000u;
	return (int32_t)(u >> 1);
}

[[gnu::always_inline]] inline int32_t q31ToQ15(int32_t value) {
	return (int32_t)(((int64_t)value + 32767) >> 16);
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

// Linear mix scaling for predictable resolution.
void computeWeights(int32_t spreadNorm, int32_t mixNorm, int32_t (&weightsQ15)[kNumHypersawSaws]) {
	float raw[kNumHypersawSaws] = {};
	raw[kCentreSaw] = 1.0f;

	// Distribute side saw density linearly across the mix knob range.
	float mixF = (float)mixNorm * (1.0f / 2147483647.0f);
	raw[3] = raw[5] = std::clamp(mixF * 4.0f, 0.0f, 1.0f);
	raw[2] = raw[6] = std::clamp(mixF * 4.0f - 1.0f, 0.0f, 1.0f);
	raw[1] = raw[7] = std::clamp(mixF * 4.0f - 2.0f, 0.0f, 1.0f);
	raw[0] = raw[8] = std::clamp(mixF * 4.0f - 3.0f, 0.0f, 1.0f);

	float sum = 0.0f;
	float sumSquares = 0.0f;
	for (float weight : raw) {
		sum += weight;
		sumSquares += weight * weight;
	}

	const float coherentNorm = 1.0f / sum;
	const float rmsNorm = 1.0f / std::sqrt(sumSquares);
	const float spreadF = (float)spreadNorm * (1.0f / 2147483647.0f);
	// Virus TI "Spread Makeup": favor RMS normalization more strongly as spread increases,
	// but with an extra gain boost to keep the "wall of sound" thick.
	const float norm = (coherentNorm + (rmsNorm - coherentNorm) * spreadF) * (1.0f + 0.5f * spreadF);

	for (int32_t i = 0; i < kNumHypersawSaws; ++i) {
		weightsQ15[i] = (int32_t)std::lround(raw[i] * norm * (float)kQ15One);
	}
}

void computeDireWeights(int32_t spreadNorm, int32_t mixNorm, int32_t (&weightsQ15)[3]) {
	float mixF = (float)mixNorm * (1.0f / 2147483647.0f);
	const float side = mixF;
	const float raw[3] = {side, 1.0f, side};
	const float sum = raw[0] + raw[1] + raw[2];
	const float sumSquares = raw[0] * raw[0] + raw[1] * raw[1] + raw[2] * raw[2];
	const float coherentNorm = 1.0f / sum;
	const float rmsNorm = 1.0f / std::sqrt(sumSquares);
	const float spreadF = (float)spreadNorm * (1.0f / 2147483647.0f);
	const float norm = (coherentNorm + (rmsNorm - coherentNorm) * spreadF) * (1.0f + 0.3f * spreadF);

	for (int32_t i = 0; i < 3; ++i) {
		weightsQ15[i] = (int32_t)std::lround(raw[i] * norm * (float)kQ15One);
	}
}

} // namespace

void renderHypersaw(uint32_t phaseIncrement, int32_t spread, int32_t mix, int32_t drift, uint32_t* phases,
                    uint32_t* driftPhases, int32_t amplitude, int32_t amplitudeIncrement, bool applyAmplitude,
                    int32_t* bufferStart, int32_t numSamples) {
	AudioEngine::logAction("Osc:Hypersaw");

	const int32_t spreadNorm = paramToQ31Norm(spread);
	const int32_t mixNorm = paramToQ31Norm(mix);
	const int32_t driftNorm = paramToQ31Norm(drift);
	const bool direMode = AudioEngine::cpuDireness >= 4;

	// Drift speeds for each of the 9 saws. Slow, non-harmonic primes/irrationals.
	static constexpr uint32_t kDriftSpeeds[kNumHypersawSaws] = {
	    123456, 234567, 345678, 456789, 567890, 678901, 789012, 890123, 901234,
	};

	uint32_t perSawIncrement[kNumHypersawSaws];
	for (int32_t i = 0; i < kNumHypersawSaws; ++i) {
		int32_t detune = scaleDetune(kDetuneAtFullSpread[i], spreadNorm);

		// Apply drift: slow sinusoidal deviation of the per-saw frequency.
		if (driftNorm > 0) {
			driftPhases[i] += kDriftSpeeds[i] * (uint32_t)numSamples;
			int32_t driftSine = getSine(driftPhases[i]);
			// 0.2% max drift at full knob.
			int32_t driftAmount = (int32_t)(((int64_t)driftSine * driftNorm) >> 32);
			detune += driftAmount >> 4;
		}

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
			int32_t mixed = satToQ31((weighted >> 15) << 3);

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
		int32_t mixed = satToQ31((weighted >> 15) << 3);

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
