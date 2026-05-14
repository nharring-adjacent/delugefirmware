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

#include "wavefolder.h"
#include "util/fixedpoint.h"
#include "util/waves.h"
#include <cmath>

// Forward-declare the audio logging hook without pulling in audio_engine.h (which would
// drag in FatFs / Sound / scheduler transitively, making unit-test isolation harder).
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

// Map Q31 fold amount [0, 2^31] to a Q15 gain multiplier in roughly [1.0, 5.0).
// At fold=0, gain=1.0 (pure sine). At fold=2^31, gain~=5.0 (multiple folds).
[[gnu::always_inline]] inline int32_t foldGainQ15(int32_t fold) {
	// (1.0 + fold * 4.0) in Q15: 1<<15 + ((fold >> 16) << 2) clamped to int32 range.
	uint32_t mag = (uint32_t)fold;
	return (int32_t)((1u << 15) + ((mag >> 14) & 0x1FFFFu));
}

// Triangular fold: takes a signed Q31 value (possibly outside [-1, +1] due to gain) and folds
// it back into [-1, +1] via a period-4 triangle wave. Edge-case-safe across the whole int32 range.
// Implemented in float — ~5 float ops per sample, acceptable for an explicitly "character" osc.
[[gnu::always_inline]] inline int32_t triangleFoldQ31(int32_t x) {
	float xf = (float)x / (float)ONE_Q31;
	// Triangle wave with period 4, peaks at ±1, zero crossings at 0 and 2.
	// out = 1 - |((xf + 1) mod 4) - 2|
	float g = std::fmod(xf + 1.0f, 4.0f);
	if (g < 0.0f) {
		g += 4.0f;
	}
	float result = 1.0f - std::fabs(g - 2.0f);
	float scaled = result * (float)ONE_Q31;
	if (scaled >= (float)ONE_Q31) {
		return ONE_Q31;
	}
	if (scaled <= -(float)ONE_Q31) {
		return -ONE_Q31;
	}
	return (int32_t)scaled;
}

} // namespace

void renderWavefolder(uint32_t phase, uint32_t phaseIncrement, int32_t fold, int32_t dcOffset, int32_t amplitude,
                      int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	AudioEngine::logAction("Osc:Wavefolder");

	const int32_t gainQ15 = foldGainQ15(fold);
	// Pre-bias scaled to Q29 to align with the post-multiply value range.
	const int32_t bias = dcOffset >> 2;

	int32_t amplitudeNow = amplitude;
	uint32_t phaseNow = phase;
	int32_t* sample = bufferStart;
	int32_t* const end = bufferStart + numSamples;

	while (sample != end) {
		phaseNow += phaseIncrement;
		// Bandlimited sine via the 256-entry LUT (returns Q31).
		int32_t sineQ31 = getSine(phaseNow);
		// Scale: Q31 * Q15 >> 15 keeps the value Q31-ish but headroom for folds is in the saturation of the fold.
		int32_t scaled = (int32_t)(((int64_t)sineQ31 * gainQ15) >> 15);
		scaled += bias;
		int32_t folded = triangleFoldQ31(scaled);

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			*sample = multiply_accumulate_32x32_rshift32_rounded(*sample, folded, amplitudeNow);
		}
		else {
			*sample = folded;
		}
		++sample;
	}
}

} // namespace deluge::dsp
