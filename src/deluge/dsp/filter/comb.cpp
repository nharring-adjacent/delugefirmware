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
	q31_t output = buffer[idx];

	// 1-pole LP in the feedback loop: filterstore = output * damp2 + filterstore * damp1.
	filterstore = (multiply_32x32_rshift32_rounded(output, damp2) //<
	               + multiply_32x32_rshift32_rounded(filterstore, damp1))
	              << 1;

	buffer[idx] = input + (multiply_32x32_rshift32_rounded(filterstore, feedback) << 1);

	if (++idx >= delayLen) {
		idx = 0;
	}

	// Mix the dry input back in. freeverb's comb returns *only* the delay-line output because the
	// reverb sums eight of them and mixes dry at the top level — but as a standalone comb *filter*
	// there is no dry path anywhere downstream, so returning only the wet tail degenerates to a
	// plain delay at low feedback (no comb interference, no audible character on a static note).
	// input + output gives the actual comb: a feedforward comb at feedback=0, resonant above it.
	return add_saturate(input, output);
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
	// `frequency` arrives pre-curve in the same scale curveFrequency() expects (~0..2^26): shift
	// <<5 to reach the Q31 0..1 range, matching curveFrequency()'s lshiftAndSaturate<5>.
	q31_t freqScaled = lshiftAndSaturate<5>(frequency < 0 ? 0 : frequency);

	// Map the Q31 frequency knob to a delay length via a logarithmic frequency curve.
	// At freq=0 → ~86 Hz (longest comb, 512 samples). At freq=Q31 → ~22 kHz (shortest, 2 samples).
	// Cheap float math — runs once per render block.
	float fNorm = (float)freqScaled / (float)ONE_Q31;
	if (fNorm < 0.f) {
		fNorm = 0.f;
	}
	else if (fNorm > 1.f) {
		fNorm = 1.f;
	}
	constexpr float kMinHz = 86.f;
	constexpr float kMaxHz = 22050.f;
	constexpr float kRatio = kMaxHz / kMinHz;
	float freqHz = kMinHz * std::pow(kRatio, fNorm);
	int32_t newDelayLen = (int32_t)((float)kSampleRate / freqHz + 0.5f);
	delayLen = std::clamp<int32_t>(newDelayLen, 2, kMaxDelay - 1);

	// Resonance drives the feedback magnitude. It arrives in the raw 0..~2^29 range (see svf.cpp:
	// "raw resonance is 0 - 536870896"); shift <<2 to bring it to Q31 0..1, then clamp just below
	// 1.0 so we don't run away.
	q31_t resAbs = lshiftAndSaturate<2>(resonance < 0 ? -resonance : resonance);
	constexpr q31_t kMaxFeedback = ONE_Q31 - (1 << 24);
	feedback = std::min<q31_t>(resAbs, kMaxFeedback);

	// Morph → damping. At morph=0 the LP is bypassed (bright ringing comb). At morph=Q31 the LP is
	// fully closed (signal in the loop decays toward DC quickly).
	q31_t morphAbs = morph < 0 ? -morph : morph;
	damp1 = morphAbs;
	damp2 = ONE_Q31 - morphAbs;

	return filterGain;
}

} // namespace deluge::dsp::filter
