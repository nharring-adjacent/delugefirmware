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
#include "util/fixedpoint.h"
#include <initializer_list>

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

// Detune ratios at full spread, indexed by saw 0..6 (= -3, -2, -1, 0, +1, +2, +3 semitones-fractional).
// Outermost saws sit at ±~2.5% from the centre pitch. Geometric spacing keeps the comb evenly
// audible across the stack (vs. linear spacing which clusters the inner pair).
constexpr int32_t kDetuneAtFullSpread[7] = {
    -53687091, // -3 → -2.50%
    -39007560, // -2 → -1.82%
    -24884100, // -1 → -1.16%
    0,         //  0 → 0
    24884100,  // +1 → +1.16%
    39007560,  // +2 → +1.82%
    53687091,  // +3 → +2.50%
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
	// Saturated at Q15 = 32768 == 1.0 for stability under accumulation.
	const int32_t mixQ15 = mixAbs >> 16;                  // 0..32767
	const int32_t centreWeightQ15 = 32768 - mixQ15;       // 0..32768
	const int32_t sideWeightQ15 = (mixQ15 + 3) / 6;       // each side saw, rounded
	const int32_t centreWeightDireQ15 = (32768 - mixQ15); // centre, dire path
	const int32_t sideWeightDireQ15 = (mixQ15 + 1) / 2;   // 2 sides in dire path

	int32_t amplitudeNow = amplitude;

	if (direMode) {
		// Active saws: indices 0 (-3), 3 (centre), 6 (+3). Boosted to ~match full-stack RMS.
		for (int32_t i = 0; i < numSamples; ++i) {
			phases[0] += perSawIncrement[0];
			phases[3] += perSawIncrement[3];
			phases[6] += perSawIncrement[6];

			// Q28 saw values — sum of 3 stays inside int32, with a final shift to recover scale.
			int32_t s0 = (int32_t)phases[0] >> 3;
			int32_t s3 = (int32_t)phases[3] >> 3;
			int32_t s6 = (int32_t)phases[6] >> 3;

			int32_t mixed = (((s0 * sideWeightDireQ15) >> 15)     //<
			                 + ((s3 * centreWeightDireQ15) >> 15) //<
			                 + ((s6 * sideWeightDireQ15) >> 15))
			                << 3;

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

	for (int32_t i = 0; i < numSamples; ++i) {
		phases[0] += perSawIncrement[0];
		phases[1] += perSawIncrement[1];
		phases[2] += perSawIncrement[2];
		phases[3] += perSawIncrement[3];
		phases[4] += perSawIncrement[4];
		phases[5] += perSawIncrement[5];
		phases[6] += perSawIncrement[6];

		// Shift each saw down to Q27 (>>4) before summing so the sum of 6 sides stays inside int32.
		// We recover the lost magnitude after weighting via the final << 4.
		int32_t s0 = (int32_t)phases[0] >> 4;
		int32_t s1 = (int32_t)phases[1] >> 4;
		int32_t s2 = (int32_t)phases[2] >> 4;
		int32_t s3 = (int32_t)phases[3] >> 4;
		int32_t s4 = (int32_t)phases[4] >> 4;
		int32_t s5 = (int32_t)phases[5] >> 4;
		int32_t s6 = (int32_t)phases[6] >> 4;

		int32_t sides = s0 + s1 + s2 + s4 + s5 + s6; // 6 × Q27, max magnitude ~6 × 2^27 = 1.5 × 2^30, safe
		int32_t mixed = (((s3 * centreWeightQ15) + (sides * sideWeightQ15)) >> 15) << 4;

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
