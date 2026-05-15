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
#include <initializer_list>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

// Forward-declare only the cpuDireness global and the logging hook we actually use. Including
// the full audio_engine.h header would drag in Song / Output / scheduler_api / FatFs etc.,
// which makes unit-testing the oscillator in isolation much harder. The mock provides
// cpuDireness; logAudioAction is a thin no-op when DO_AUDIO_LOG is off, so the unit tests don't
// need to link a definition (any call gets inlined away under LTO; under -Og the unresolved
// reference would only matter if the test build set DO_AUDIO_LOG=1, which it does not).
namespace AudioEngine {
extern int32_t cpuDireness;
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
// Match the macro form in audio_engine.h exactly so qualified callsites
// (`AudioEngine::logAction("…")`) expand cleanly to `AudioEngine::logAudioAction(...)`.
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

// Detune ratios at the param's maximum Spread, indexed by saw 0..6 (= -3, -2, -1, 0, +1, +2, +3).
// The PHASE_WIDTH param tops out near Q31≈0.5, so these are pre-doubled relative to an honest
// "at full Q31" table: the outermost pair reaches ±~25% when Spread is fully swept. Geometric
// spacing keeps the comb evenly audible across the stack (vs. linear, which clusters the inner pair).
constexpr int32_t kDetuneAtFullSpread[7] = {
    -1073741820, // -3 → -25.0%
    -780151200,  // -2 → -18.2%
    -497682000,  // -1 → -11.6%
    0,           //  0 → 0
    497682000,   // +1 → +11.6%
    780151200,   // +2 → +18.2%
    1073741820,  // +3 → +25.0%
};

// Scale a detune ratio by the spread param. Both inputs are Q31; output is Q31.
[[gnu::always_inline]] inline int32_t scaleDetune(int32_t ratioQ31, int32_t spreadQ31) {
	return (int32_t)(((int64_t)ratioQ31 * spreadQ31) >> 31);
}

// Apply a fractional detune to a phase increment.
[[gnu::always_inline]] inline uint32_t applyDetune(uint32_t phaseIncrement, int32_t detuneQ31) {
	int32_t delta = (int32_t)(((int64_t)(int32_t)phaseIncrement * detuneQ31) >> 31);
	return phaseIncrement + (uint32_t)delta;
}

// Clamp the makeup-boosted mix back into the int32 sample range. Symmetric on purpose: a plain
// signed_saturate to Q27 followed by <<4 would emit exactly INT32_MIN at the negative extreme,
// which some downstream code (and the test harness's hasFinite check) treats as pathological.
[[gnu::always_inline]] inline int32_t satToQ31(int64_t v) {
	if (v > 2147483647) {
		return 2147483647;
	}
	if (v < -2147483647) {
		return -2147483647;
	}
	return (int32_t)v;
}

} // namespace

void renderHypersaw(uint32_t phaseIncrement, int32_t spread, int32_t mix, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	AudioEngine::logAction("Osc:Hypersaw");

	// Spread / mix are passed as signed values from the param system but are semantically unsigned magnitudes here.
	const int32_t spreadAbs = spread < 0 ? -spread : spread;
	const int32_t mixAbs = mix < 0 ? -mix : mix;

	// CPU-dire fallback: collapse to a 3-saw core. Same phase array, just skip the inner detunes.
	const bool direMode = AudioEngine::cpuDireness >= 4;

	// Per-saw phase increments — computed once per render block.
	uint32_t perSawIncrement[7];
	for (int32_t i = 0; i < 7; ++i) {
		int32_t detune = scaleDetune(kDetuneAtFullSpread[i], spreadAbs);
		perSawIncrement[i] = applyDetune(phaseIncrement, detune);
	}

	// Mix weights in Q15: centre gets (1 - mix), sides share mix/6 each.
	// mixAbs tops out near 2^30, so >>15 lets mixQ15 reach the full Q15 == 1.0. (It used to be
	// >>16, capping mixQ15 at half — which pinned the centre saw at ≥50% and left the detuned
	// stack permanently half-drowned by one plain saw, i.e. a thin supersaw.) At full mix the
	// centre drops out and the six detuned saws carry the sound; equal-7 blend sits ~85% up.
	const int32_t mixQ15 = std::min<int32_t>(mixAbs >> 15, 32768); // 0..32768
	const int32_t centreWeightQ15 = 32768 - mixQ15;                // 0..32768
	const int32_t sideWeightQ15 = (mixQ15 + 3) / 6;                // each side saw, rounded
	const int32_t centreWeightDireQ15 = (32768 - mixQ15);          // centre, dire path
	const int32_t sideWeightDireQ15 = (mixQ15 + 1) / 2;            // 2 sides in dire path

	// Spread-dependent makeup gain. The mix weights sum to unity, which is only the right level
	// when the saws are phase-locked; once Spread detunes them they sum decorrelated (~1/√7 of the
	// in-phase amplitude) and the output sags. Ramp a makeup gain from 1.0 at spread=0 (saws still
	// coherent — leave it alone) up to √7 at full spread (fully decorrelated — restore the level).
	const int32_t spreadNorm = (int32_t)std::min((uint32_t)spreadAbs << 1, (uint32_t)0x7FFFFFFF);
	const int32_t makeupQ16 = 65536 + (int32_t)(((int64_t)spreadNorm * 107855) >> 31); // 1.0 → √7

	int32_t amplitudeNow = amplitude;

	if (direMode) {
		// Active saws: indices 0 (-3), 3 (centre), 6 (+3) — the dire-path weights spread the mix
		// across just those three. Shares the spread makeup gain with the full path.
		for (int32_t i = 0; i < numSamples; ++i) {
			phases[0] += perSawIncrement[0];
			phases[3] += perSawIncrement[3];
			phases[6] += perSawIncrement[6];

			// Band-limited Q27 saws for the 3-saw core.
			int32_t s0 = bandLimitedSawQ27(phases[0], perSawIncrement[0]);
			int32_t s3 = bandLimitedSawQ27(phases[3], perSawIncrement[3]);
			int32_t s6 = bandLimitedSawQ27(phases[6], perSawIncrement[6]);

			// Q27 saw × Q15 weight, widened to int64. >>15 back to Q27, apply the spread makeup,
			// <<4 to Q31, then saturate.
			int64_t weighted = (((int64_t)s0 * sideWeightDireQ15) + ((int64_t)s3 * centreWeightDireQ15)
			                    + ((int64_t)s6 * sideWeightDireQ15))
			                   >> 15;
			int32_t mixed = satToQ31(((weighted * makeupQ16) >> 16) << 4);

			if (applyAmplitude) {
				amplitudeNow += amplitudeIncrement;
				bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], mixed, amplitudeNow);
			}
			else {
				bufferStart[i] = mixed;
			}
		}
		// Keep the inactive phases coherent so a CPU-recovery switch back to 7-saw doesn't hard-jump.
		for (int32_t i : {1, 2, 4, 5}) {
			phases[i] += perSawIncrement[i] * (uint32_t)numSamples;
		}
		return;
	}

#ifdef __ARM_NEON
	// Vectorised saw-stack: process saws 0–3 in one 4-wide pass and saws 3–6 in a second,
	// overlapping at index 3. Computing s3 twice (once in each pass) is cheaper than the lane
	// shuffles that would be needed to pack {0..6, dontcare} into two non-overlapping vectors,
	// and it keeps the per-voice sawStackPhases[7] layout intact (so supersaw's scalar path
	// shares the same state with no migration).
	uint32x4_t phLo = vld1q_u32(phases);                     // [ph0, ph1, ph2, ph3]
	uint32x4_t phHi = vld1q_u32(phases + 3);                 // [ph3, ph4, ph5, ph6]
	const uint32x4_t incLo = vld1q_u32(perSawIncrement);     // [inc0..inc3]
	const uint32x4_t incHi = vld1q_u32(perSawIncrement + 3); // [inc3..inc6]

	for (int32_t i = 0; i < numSamples; ++i) {
		phLo = vaddq_u32(phLo, incLo);
		phHi = vaddq_u32(phHi, incHi);

		const int32x4_t sLo = bandLimitedSawQ27x4(phLo, incLo); // [s0, s1, s2, s3]
		const int32x4_t sHi = bandLimitedSawQ27x4(phHi, incHi); // [s3, s4, s5, s6]

		// Pull lanes out for the mix. vget*_lane is a NEON→ARM transfer (~3 cycles each on A9);
		// 7 transfers per sample is well under the 70+ scalar-saw ops we just replaced. Keeping
		// the mix in scalar int avoids the awkward int32×int32→int64 cross-lane math NEON wants
		// for a Q15-weighted sum (no widening 4×4 multiply on ARMv7-A).
		const int32_t s0 = vgetq_lane_s32(sLo, 0);
		const int32_t s1 = vgetq_lane_s32(sLo, 1);
		const int32_t s2 = vgetq_lane_s32(sLo, 2);
		const int32_t s3 = vgetq_lane_s32(sLo, 3); // same as vgetq_lane_s32(sHi, 0)
		const int32_t s4 = vgetq_lane_s32(sHi, 1);
		const int32_t s5 = vgetq_lane_s32(sHi, 2);
		const int32_t s6 = vgetq_lane_s32(sHi, 3);

		const int32_t sides = s0 + s1 + s2 + s4 + s5 + s6;
		const int64_t weighted = (((int64_t)s3 * centreWeightQ15) + ((int64_t)sides * sideWeightQ15)) >> 15;
		const int32_t mixed = satToQ31(((weighted * makeupQ16) >> 16) << 4);

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], mixed, amplitudeNow);
		}
		else {
			bufferStart[i] = mixed;
		}
	}

	// Write the (now-advanced) phases back. phases[3] is touched by both stores but with the same
	// value (sLo lane 3 == sHi lane 0 by construction), so the redundancy is harmless.
	vst1q_u32(phases, phLo);
	vst1q_u32(phases + 3, phHi);
}
#else
	for (int32_t i = 0; i < numSamples; ++i) {
		phases[0] += perSawIncrement[0];
		phases[1] += perSawIncrement[1];
		phases[2] += perSawIncrement[2];
		phases[3] += perSawIncrement[3];
		phases[4] += perSawIncrement[4];
		phases[5] += perSawIncrement[5];
		phases[6] += perSawIncrement[6];

		// Band-limited Q27 saws — keeps the sum of 6 sides inside int32, magnitude recovered later.
		int32_t s0 = bandLimitedSawQ27(phases[0], perSawIncrement[0]);
		int32_t s1 = bandLimitedSawQ27(phases[1], perSawIncrement[1]);
		int32_t s2 = bandLimitedSawQ27(phases[2], perSawIncrement[2]);
		int32_t s3 = bandLimitedSawQ27(phases[3], perSawIncrement[3]);
		int32_t s4 = bandLimitedSawQ27(phases[4], perSawIncrement[4]);
		int32_t s5 = bandLimitedSawQ27(phases[5], perSawIncrement[5]);
		int32_t s6 = bandLimitedSawQ27(phases[6], perSawIncrement[6]);

		int32_t sides = s0 + s1 + s2 + s4 + s5 + s6; // 6 × Q27, max magnitude ~6 × 2^27 = 1.5 × 2^30
		// sides/s3 fit in int32, but × a Q15 weight reaches Q42 — widen to int64 before the >>15.
		// >>15 lands back at Q27, then apply the spread makeup, <<4 to Q31, and saturate.
		int64_t weighted = (((int64_t)s3 * centreWeightQ15) + ((int64_t)sides * sideWeightQ15)) >> 15;
		int32_t mixed = satToQ31(((weighted * makeupQ16) >> 16) << 4);

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], mixed, amplitudeNow);
		}
		else {
			bufferStart[i] = mixed;
		}
	}
}
#endif // __ARM_NEON

} // namespace deluge::dsp
