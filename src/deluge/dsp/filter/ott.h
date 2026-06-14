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

#include "definitions_cxx.hpp"
#include "dsp/filter/filter.h"
#include "dsp/filter/ladder_components.h"
#include "util/fixedpoint.h"

namespace deluge::dsp::filter {

class OTTFilter : public Filter<OTTFilter> {
public:
	OTTFilter() { resetFilter(); }

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode lpfMode, q31_t lpfMorph, q31_t filterGain,
	                uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);

	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrememt);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter();

	float getBandEnv(int bandIdx) const {
		if (bandIdx >= 0 && bandIdx < 3)
			return bands[bandIdx].env;
		return 0.0f;
	}

	float getBandOutLevel(int bandIdx) const {
		if (bandIdx >= 0 && bandIdx < 3)
			return bands[bandIdx].outLevel;
		return 0.0f;
	}

private:
	struct BandState {
		float env;
		float outLevel;
		BasicFilterComponent lpL, lpR;
		BasicFilterComponent hpL, hpR;
	};

	BandState bands[3];

	BasicFilterComponent xLowL, xLowR;
	BasicFilterComponent xHighL, xHighR;

	q31_t freqLow;
	q31_t freqHigh;

	q31_t depth;
	q31_t makeupGain;

	float attackDown;
	float releaseDown;
	float attackUp;
	float releaseUp;

	int32_t sidechainBus;

	[[gnu::always_inline]] inline void processSample(q31_t& left, q31_t& right);
};

} // namespace deluge::dsp::filter
