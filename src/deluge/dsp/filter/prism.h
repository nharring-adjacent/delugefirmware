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

// Harmonic Prism: A cascade of 8 tuned allpass filters that track the track's notes.
// Creates spectral dispersion and shimmering crystalline "tails".
//
// FREQ → base dispersion amount (allpass delay offset).
// RESONANCE → global feedback across the chain (increases ringing).
// MORPH → spread / detune of the allpass stages.
class PrismFilter : public Filter<PrismFilter> {
public:
	static constexpr int32_t kNumStages = 8;
	static constexpr int32_t kMaxDelay = 64; // Sub-ms delays for dispersion

	PrismFilter() = default;

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
	                uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);
	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter() {
		for (int i = 0; i < kNumStages; i++) {
			l[i] = {};
			r[i] = {};
		}
		lastOutL = 0;
		lastOutR = 0;
	}

	float getStageEnv(int stageIdx) const {
		if (stageIdx >= 0 && stageIdx < kNumStages)
			return l[stageIdx].env;
		return 0.0f;
	}

private:
	struct StageState {
		q31_t buffer[kMaxDelay];
		int32_t idx;
		uint32_t delaySamplesFixed; // Q15.16
		q31_t g;                    // Allpass coefficient
		float env;                  // Envelope follower for visualization
	};

	StageState l[kNumStages];
	StageState r[kNumStages];
	q31_t feedback;
	q31_t lastOutL;
	q31_t lastOutR;

	[[gnu::always_inline]] inline q31_t doStage(q31_t input, StageState& state);
};

} // namespace deluge::dsp::filter
