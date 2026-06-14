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
#include <cstdint>

// Forward-declare the audio logging hook without pulling in audio_engine.h (which would
// drag in FatFs / Sound / scheduler transitively, making unit-test isolation harder).
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

// Map fold amount magnitude to a Q15 gain multiplier in roughly [1.0, 5.0).
// At fold=0, gain=1.0 (pure sine). At full fold, gain~=5.0 (multiple folds).
[[gnu::always_inline]] inline int32_t foldGainQ15(int32_t fold) {
	// `fold` is the bipolar PHASE_WIDTH param — only its magnitude is a meaningful fold depth, so
	// take the absolute value (negation in unsigned so fold==INT32_MIN is well-defined).
	uint32_t mag = (fold < 0) ? -(uint32_t)fold : (uint32_t)fold;
	// (1.0 + mag * 4.0) in Q15. Clamp the scaled term rather than masking it: for large `mag`,
	// `mag >> 14` exceeds 0x1FFFF and a bitwise mask would wrap the gain back down toward 1.0.
	uint32_t scaled = mag >> 14;
	if (scaled > 0x1FFFFu) {
		scaled = 0x1FFFFu;
	}
	return (int32_t)((1u << 15) + scaled);
}

// Triangular fold: takes a signed value (well outside [-1, +1] once the fold gain is applied —
// up to ~5x Q31, which is why the argument is int64) and folds it back into [-1, +1] via a
// period-4 triangle wave. Edge-case-safe across the whole input range.
//
// Integer implementation, period = 4 · 2^31 = 2^33. The previous float version called std::fmod
// per sample, which on ARM (Cortex-A/M) is microcoded — tens of cycles, can't vectorize, and
// stalls the FP pipeline. The integer modulo via two's-complement bit-mask handles negative `x`
// correctly without a sign-fixup branch, and the whole function reduces to a handful of
// integer ops + one conditional negate.
[[gnu::always_inline]] inline int32_t triangleFoldQ31(int64_t x) {
	constexpr int64_t kUnit = 1LL << 31;       // power-of-2 "unit" (1.0); ~Q31 to within 1 lsb
	constexpr int64_t kPeriod = 1LL << 33;     // 4 · unit
	constexpr int64_t kHalfPeriod = 1LL << 32; // 2 · unit — triangle's positive-peak distance
	// Shift so the triangle's negative peak (xf=−1) lands at p=0; bit-mask is the true modulo
	// for any int64 by two's-complement semantics.
	const int64_t p = (x + kUnit) & (kPeriod - 1);
	int64_t dist = p - kHalfPeriod;
	if (dist < 0) {
		dist = -dist;
	}
	// dist ∈ [0, 2·unit] ⇒ result ∈ [-unit, +unit]. Clamp symmetric to ±ONE_Q31 (= 2^31 − 1) so
	// the +unit endpoint doesn't emit INT32_MAX+1 and the −unit endpoint doesn't emit INT32_MIN,
	// matching the float version's clamp.
	const int64_t result = kUnit - dist;
	if (result > (int64_t)ONE_Q31) {
		return ONE_Q31;
	}
	if (result < -(int64_t)ONE_Q31) {
		return -ONE_Q31;
	}
	return (int32_t)result;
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
		// Q31 sine * Q15 gain >> 15 — the fold gain (up to ~5x) pushes this well past Q31, so it
		// must stay int64; casting to int32 here would wrap before triangleFoldQ31 could fold it.
		int64_t scaled = ((int64_t)sineQ31 * gainQ15) >> 15;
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
