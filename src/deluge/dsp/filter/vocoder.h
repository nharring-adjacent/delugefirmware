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
#include "dsp/filter/svf.h"
#include "util/fixedpoint.h"

namespace deluge::dsp::filter {

// Sidechained Vocoder: uses an internal bus as modulator to envelope-follow frequency bands,
// which then modulate the same bands on the voice's oscillators (carrier).
//
// FREQ → spectral shift (shifts all bands up or down).
// RESONANCE → bandwidth (Q) of the filter bands.
// MORPH → envelope release time (0 = fast/choppy, max = slow/smear).
class VocoderFilter : public Filter<VocoderFilter> {
public:
	static constexpr int32_t kNumBands = 8;

	VocoderFilter() = default;

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
	                uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);
	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter() {
		for (int i = 0; i < kNumBands; ++i) {
			bands[i].carrierL.reset();
			bands[i].carrierR.reset();
			bands[i].modulator.reset();
			bands[i].envelope = 0;
		}
	}

	q31_t getBandEnv(int bandIdx) const {
		if (bandIdx >= 0 && bandIdx < kNumBands)
			return bands[bandIdx].envelope;
		return 0;
	}

	float getBandOutLevel(int bandIdx) const {
		if (bandIdx >= 0 && bandIdx < kNumBands)
			return bands[bandIdx].outLevel;
		return 0.0f;
	}

private:
	struct Band {
		SVFilter carrierL;
		SVFilter carrierR;
		SVFilter modulator;
		q31_t envelope;
		float outLevel;
	};

	Band bands[kNumBands];
	int32_t modulatorBusIndex_ = -1;
	q31_t releaseCoeff;
};

} // namespace deluge::dsp::filter
