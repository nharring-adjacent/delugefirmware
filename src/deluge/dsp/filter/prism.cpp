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

#include "dsp/filter/prism.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cmath>

namespace deluge::dsp::filter {

q31_t PrismFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode /*mode*/, q31_t morph, q31_t filterGain,
                             uint32_t pitch, int32_t /*modulatorBusIndex*/, int32_t /*release*/,
                             int32_t /*audioModBusIndex*/, int32_t /*audioModAmount*/) {
	// FREQ → Base allpass delay offset
	float fNorm = (float)frequency / (float)ONE_Q31;
	float baseDelay = 1.0f + fNorm * 16.0f;

	// MORPH → Spread of delay times across stages
	float morphNorm = (float)morph / (float)ONE_Q31;
	float spread = morphNorm * 4.0f;

	// RESONANCE → global feedback
	feedback = std::clamp<q31_t>(resonance, 0, ONE_Q31 - (1 << 24));

	// Calculate fundamental period for note-tracking (if available)
	float notePeriod = (pitch > 0) ? 4294967296.0f / (float)pitch : 100.0f;

	for (int i = 0; i < kNumStages; i++) {
		// Each stage has a slightly different delay time tied to note period + spread
		float stageDelay = baseDelay + (float)i * spread;
		// Tie to note period for "harmonic" dispersion
		stageDelay += notePeriod * 0.01f * (float)i;

		stageDelay = std::clamp(stageDelay, 1.0f, (float)kMaxDelay - 1.0f);
		uint32_t delayFixed = (uint32_t)(stageDelay * 65536.0f);
		l[i].delaySamplesFixed = delayFixed;
		r[i].delaySamplesFixed = delayFixed;

		// Allpass coefficient (determines phase smear intensity)
		l[i].g = (q31_t)(0.7f * ONE_Q31);
		r[i].g = (q31_t)(0.7f * ONE_Q31);
	}

	return filterGain;
}

[[gnu::always_inline]] inline q31_t PrismFilter::doStage(q31_t input, StageState& state) {
	// Interpolated read (fixed-point Q15.16)
	uint32_t readIdxFixed = ((uint32_t)state.idx << 16) - state.delaySamplesFixed;
	if ((int32_t)readIdxFixed < 0) {
		readIdxFixed += ((uint32_t)kMaxDelay << 16);
	}
	int32_t i1 = readIdxFixed >> 16;
	int32_t i2 = (i1 + 1 >= kMaxDelay) ? 0 : i1 + 1;
	uint32_t fracFixed = readIdxFixed & 0xFFFF;

	q31_t s1 = state.buffer[i1];
	q31_t s2 = state.buffer[i2];
	q31_t delayed = s1 + (q31_t)(((int64_t)(s2 - s1) * (int32_t)fracFixed) >> 16);

	// Allpass: y[n] = g*x[n] + x[n-d] - g*y[n-d]
	q31_t output = (multiply_32x32_rshift32_rounded(state.g, input) << 1) + delayed;
	state.buffer[state.idx] = input - (multiply_32x32_rshift32_rounded(state.g, delayed) << 1);

	// Fast RMS-ish envelope for visualization
	float outFloat = (float)output / ONE_Q31f;
	float targetEnv = std::abs(outFloat);
	// Roughly 20ms attack/release at 44.1kHz
	state.env = 0.999f * state.env + 0.001f * targetEnv;

	if (++state.idx >= kMaxDelay)
		state.idx = 0;
	return output;
}

[[gnu::hot]] void PrismFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:Prism-mono");
	q31_t* s = startSample;
	do {
		q31_t input = *s;
		// Add global feedback
		input += multiply_32x32_rshift32_rounded(lastOutL, feedback) << 1;

		q31_t v = input;
		for (int i = 0; i < kNumStages; i++) {
			v = doStage(v, l[i]);
		}
		lastOutL = v;
		*s = v;
		s += sampleIncrement;
	} while (s < endSample);
}

[[gnu::hot]] void PrismFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:Prism-stereo");
	q31_t* s = startSample;
	do {
		q31_t inputL = *s;
		q31_t inputR = *(s + 1);

		inputL += multiply_32x32_rshift32_rounded(lastOutL, feedback) << 1;
		inputR += multiply_32x32_rshift32_rounded(lastOutR, feedback) << 1;

		for (int i = 0; i < kNumStages; i++) {
			inputL = doStage(inputL, l[i]);
			inputR = doStage(inputR, r[i]);
		}
		lastOutL = inputL;
		lastOutR = inputR;

		*s = inputL;
		*(s + 1) = inputR;
		s += 2;
	} while (s < endSample);
}

} // namespace deluge::dsp::filter
