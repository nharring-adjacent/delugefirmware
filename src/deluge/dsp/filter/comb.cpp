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

#include "dsp/filter/comb.h"
#include <algorithm>
#include <cmath>

// Forward-declared so the unit test build doesn't have to pull in audio_engine.h.
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp::filter {

[[gnu::always_inline]] inline q31_t CombFilter::doComb(q31_t input, q31_t* buffer, int32_t& idx, q31_t& filterstore) {
	// 1. Interpolated read from delay line using fixed point (Q16.16).
	q31_t idxQ16 = idx << 16;
	q31_t readIdxQ16 = idxQ16 - delaySamplesQ16;
	if (readIdxQ16 < 0) {
		readIdxQ16 += (kMaxDelay << 16);
	}

	int32_t i1 = readIdxQ16 >> 16;
	int32_t i2 = (i1 + 1 == kMaxDelay) ? 0 : i1 + 1;

	// Extract the fractional part (lower 16 bits), scale it to Q31 for our standard multiply routine
	q31_t fracQ31 = (readIdxQ16 & 0xFFFF) << 15;

	q31_t s1 = buffer[i1];
	q31_t s2 = buffer[i2];
	q31_t tapped = s1 + (multiply_32x32_rshift32_rounded(s2 - s1, fracQ31) << 1);

	// 2. Damping (1-pole LP) on the tapped signal.
	filterstore = (multiply_32x32_rshift32_rounded(tapped, damp2) //<
	               + multiply_32x32_rshift32_rounded(filterstore, damp1))
	              << 1;

	// 3. Write feedback into the delay line.
	buffer[idx] = input + (multiply_32x32_rshift32_rounded(filterstore, feedback) << 1);

	if (++idx >= kMaxDelay) {
		idx = 0;
	}

	// 4. Return dry/wet mix (feedforward comb behavior at feedback=0).
	return add_saturate(input, tapped);
}

[[gnu::hot]] void CombFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:Comb-mono");
	q31_t* s = startSample;
	do {
		*s = doComb(*s, bufferL, idxL, filterstoreL);
		s += sampleIncrement;
	} while (s < endSample);
}

[[gnu::hot]] void CombFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:Comb-stereo");
	q31_t* s = startSample;
	do {
		*s = doComb(*s, bufferL, idxL, filterstoreL);
		*(s + 1) = doComb(*(s + 1), bufferR, idxR, filterstoreR);
		s += 2;
	} while (s < endSample);
}

q31_t CombFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode /*mode*/, q31_t morph, q31_t filterGain) {
	// Frequency knob → delay length. Removed lshiftAndSaturate<5> bug.
	float fNorm = (float)frequency / (float)ONE_Q31;
	fNorm = std::clamp(fNorm, 0.f, 1.f);

	// Map to delay length [2.0, 511.0] samples.
	constexpr float kMinHz = 86.f;
	constexpr float kMaxHz = 22050.f;
	constexpr float kRatio = kMaxHz / kMinHz;
	float freqHz = kMinHz * std::pow(kRatio, fNorm);
	float delaySamples = (float)kSampleRate / freqHz;
	if (delaySamples > (float)kMaxDelay - 1.0f) {
		delaySamples = (float)kMaxDelay - 1.0f;
	}
	else if (delaySamples < 2.0f) {
		delaySamples = 2.0f;
	}
	delaySamplesQ16 = (q31_t)(delaySamples * 65536.0f);

	// Resonance knob → feedback (bipolar). Removed lshiftAndSaturate<2> bug.
	constexpr q31_t kMaxFeedback = ONE_Q31 - (1 << 24);
	feedback = std::clamp<q31_t>(resonance, -kMaxFeedback, kMaxFeedback);

	// Morph → damping coefficient.
	q31_t morphAbs = morph < 0 ? -morph : morph;
	damp1 = morphAbs;
	damp2 = ONE_Q31 - morphAbs;

	return filterGain;
}

} // namespace deluge::dsp::filter
