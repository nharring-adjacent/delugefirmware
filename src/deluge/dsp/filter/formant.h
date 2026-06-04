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

// FS1R-style formant filter: three parallel constant-skirt-gain bandpass biquads,
// each tuned to one formant peak of a vowel preset. MORPH morphs through
// 5 cardinal vowels (U-O-A-E-I).
//
// FREQ → overall formant shift (multiplies all three formant frequencies by 0.5x..2x).
// RESONANCE → biquad Q multiplier (sharper formants vs softer).
// MORPH → vowel preset index, linearly interpolated between neighbours.
class FormantFilter : public Filter<FormantFilter> {
public:
	static constexpr int32_t kNumFormants = 3;

	FormantFilter() = default;

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
	                q31_t tableIndex = 0, uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);
	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter() {
		for (int32_t f = 0; f < kNumFormants; ++f) {
			z1L[f] = z2L[f] = 0;
			z1R[f] = z2R[f] = 0;
		}
	}

private:
	struct BiquadCoeffs {
		// Q30 storage of the normalized DF2T coefficients. Range of stored values: [-2.0, 2.0).
		q31_t b0;
		q31_t b1; // always 0 for BP — kept for clarity, will be optimised out
		q31_t b2;
		q31_t a1;
		q31_t a2;
	};

	[[gnu::always_inline]] inline q31_t doFormant(q31_t input, q31_t* z1, q31_t* z2);

	BiquadCoeffs coeffs[kNumFormants];
	q31_t z1L[kNumFormants];
	q31_t z2L[kNumFormants];
	q31_t z1R[kNumFormants];
	q31_t z2R[kNumFormants];

	// Cached derivations of frequency and resonance so setConfig can skip the std::pow and
	// scale work when those knobs aren't moving. Per-formant biquad coefficients still
	// recompute every block because they depend on morph (which the LFO modulates). Sentinel
	// INT32_MIN forces the first call after construction to populate the caches.
	q31_t lastFreq_ = INT32_MIN;
	q31_t lastRes_ = INT32_MIN;
	float cachedFreqShift_ = 1.0f;
	float cachedQMul_ = 1.0f;
};

} // namespace deluge::dsp::filter
