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

// Schroeder-style positive-feedback comb filter with a 1-pole lowpass in the feedback loop.
// Algorithm is identical to freeverb's comb (see src/deluge/dsp/reverb/freeverb/comb.hpp),
// but with user-controllable delay length, feedback and damping.
//
// FREQ → delay length in samples (~kMaxCombDelay at FREQ=0, ~2 at FREQ=Q31).
// RESONANCE → feedback gain. Approaching Q31 = near-pure ringing (Karplus-style).
// MORPH → damp1 coefficient of the in-loop LP. 0 = no damping (bright comb), max = heavy damping (flange).
class CombFilter : public Filter<CombFilter> {
public:
	// 512 samples covers ~86 Hz at 44.1 kHz, which we accept as the lowest tunable pitch.
	// Buffer lives inline in this class so memset zeroing (from FilterSet::reset) does the right thing.
	static constexpr int32_t kMaxDelay = 512;

	CombFilter() = default;

	q31_t setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
	                uint32_t pitch = 0, int32_t modulatorBusIndex = -1, int32_t release = 0,
	                int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);
	void doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement);
	void doFilterStereo(q31_t* startSample, q31_t* endSample);
	void resetFilter() {
		// FilterSet::reset already memsets the whole union, but be explicit in case we're
		// called via the CRTP path with fade.
		for (int32_t i = 0; i < kMaxDelay; ++i) {
			bufferL[i] = 0;
			bufferR[i] = 0;
		}
		filterstoreL = 0;
		filterstoreR = 0;
		idxL = 0;
		idxR = 0;
	}

	const q31_t* getBufferChunkMaxPtr() const { return bufferL; }

	// For visualization: returns the absolute maximum amplitude in a specific chunk of the delay line.
	// kMaxDelay (512) divided by 16 chunks = 32 samples per chunk.
	float getBufferChunkMax(int chunkIdx) const {
		if (chunkIdx < 0 || chunkIdx >= 16)
			return 0.0f;

		int startIdx = chunkIdx * 32;
		int endIdx = startIdx + 32;
		q31_t maxVal = 0;
		for (int i = startIdx; i < endIdx; ++i) {
			q31_t vL = std::abs(bufferL[i]);
			q31_t vR = std::abs(bufferR[i]);
			q31_t v = vL > vR ? vL : vR;
			if (v > maxVal)
				maxVal = v;
		}
		return (float)maxVal / ONE_Q31f;
	}

private:
	[[gnu::always_inline]] inline q31_t doComb(q31_t input, q31_t* buffer, int32_t& idx, q31_t& filterstore,
	                                           q31_t modulator = 0);

	q31_t bufferL[kMaxDelay];
	q31_t bufferR[kMaxDelay];
	q31_t filterstoreL;
	q31_t filterstoreR;
	int32_t idxL;
	int32_t idxR;

	uint32_t delaySamplesFixed; // active delay length, in samples, shared L/R, Q15.16
	q31_t feedback;             // Q31
	q31_t damp1;                // Q31
	q31_t damp2;                // Q31, = ONE_Q31 - damp1
	int32_t modulatorBusIndex_ = -1;
	uint32_t release_ = 0;
	int32_t audioModBusIndex_ = -1;
	int32_t audioModAmount_ = 0;
};

} // namespace deluge::dsp::filter
