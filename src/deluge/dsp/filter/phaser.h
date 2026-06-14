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

// 4-stage 1st-order allpass cascade with global feedback. Classic phaser topology.
// FREQ → centre notch frequency (shared by all 4 stages).
// RESONANCE → wet/dry mix (drives notch depth).
// MORPH → feedback amount (0 = clean phasing, max = self-resonant).
class PhaserFilter : public Filter<PhaserFilter> {
public:
	PhaserFilter() = default;

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
	                uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);
	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter() {
		l = {};
		r = {};
	}

private:
	static constexpr int32_t kStages = 4;

	struct State {
		q31_t xp[kStages]; // x[n-1] per stage
		q31_t yp[kStages]; // y[n-1] per stage
		q31_t lastOut;     // wet output of last sample, feedback into next
	};

	[[gnu::always_inline]] inline q31_t doPhaser(q31_t input, State& state);

	State l{};
	State r{};

	q31_t a;        // shared 1st-order allpass coefficient, Q31
	q31_t feedback; // Q31, scaled so |feedback| < 1
	q31_t wetMix;   // Q31 contribution of wet (allpassed) signal to output
	q31_t dryMix;   // Q31 contribution of dry input — together with wetMix gives the classic comb of notches
};

} // namespace deluge::dsp::filter
