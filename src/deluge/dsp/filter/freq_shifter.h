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

#pragma once

#include "dsp/filter/filter.h"
#include "util/fixedpoint.h"

namespace deluge::dsp::filter {

// Bode Frequency Shifter: shifts every frequency by a constant number of Hz.
// Uses a Hilbert Transform (2x 6th-order allpass networks) to get quadrature components,
// then modulates them with a quadrature oscillator.
//
// FREQ → shift amount (0Hz to 5kHz).
// RESONANCE → feedback (Frequency Shifter Delay style).
// MORPH → sideband mix (-max = Down, 0 = both (Ringmod), +max = Up).
class FreqShifterFilter : public Filter<FreqShifterFilter> {
public:
	FreqShifterFilter() = default;

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
	                uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);
	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter() {
		l = {};
		r = {};
		oscPhase = 0;
	}

	uint32_t getOscPhase() const { return oscPhase; }
	q31_t getMorphMix() const { return morphMix; }

private:
	struct Allpass {
		q31_t z1;
		q31_t a;
		[[gnu::always_inline]] inline q31_t process(q31_t input) {
			q31_t v = input - (multiply_32x32_rshift32_rounded(a, z1) << 1);
			q31_t output = z1 + (multiply_32x32_rshift32_rounded(a, v) << 1);
			z1 = v;
			return output;
		}
	};

	struct HilbertState {
		// Two parallel paths (A and B) with 90-deg phase difference
		Allpass pathA[3];
		Allpass pathB[3];
		q31_t lastFeedback;
	};

	HilbertState l;
	HilbertState r;
	uint32_t oscPhase;
	uint32_t oscPhaseInc;
	q31_t feedback;
	q31_t morphMix;

	[[gnu::always_inline]] inline q31_t doShift(q31_t input, HilbertState& state, q31_t sinVal, q31_t cosVal);
};

} // namespace deluge::dsp::filter
