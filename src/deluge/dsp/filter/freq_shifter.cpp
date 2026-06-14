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

#include "dsp/filter/freq_shifter.h"
#include "processing/engines/audio_engine.h"
#include "util/waves.h"
#include <algorithm>
#include <cmath>

namespace deluge::dsp::filter {

// Allpass coefficients for Hilbert Transform (90-deg phase shift)
// Approximation using Weaver's method / 2x 3rd-order networks.
// Coefficients from Olli Niemitalo's "Hilbert transform by allpass filters".
constexpr q31_t kHilbertA[] = {(q31_t)(0.161758 * ONE_Q31), (q31_t)(0.733029 * ONE_Q31), (q31_t)(0.945349 * ONE_Q31)};
constexpr q31_t kHilbertB[] = {(q31_t)(0.479401 * ONE_Q31), (q31_t)(0.876218 * ONE_Q31), (q31_t)(0.976599 * ONE_Q31)};

q31_t FreqShifterFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode /*mode*/, q31_t morph, q31_t filterGain,
                                   uint32_t /*pitch*/, int32_t /*modulatorBusIndex*/, int32_t /*release*/,
                                   int32_t /*audioModBusIndex*/, int32_t /*audioModAmount*/) {
	// FREQ knob → shift amount (0Hz to 5kHz)
	float fNorm = (float)frequency / (float)ONE_Q31;
	float shiftHz = 5000.0f * std::pow(fNorm, 2.0f);
	oscPhaseInc = (uint32_t)((shiftHz / (float)kSampleRate) * 4294967296.0f);

	// RESONANCE knob → feedback
	feedback = std::clamp<q31_t>(resonance, 0, ONE_Q31 - (1 << 24));

	// MORPH knob → Mix (Up vs Down)
	morphMix = morph; // -max = Down, +max = Up

	// Initialize allpass coefficients
	for (int i = 0; i < 3; i++) {
		l.pathA[i].a = kHilbertA[i];
		l.pathB[i].a = kHilbertB[i];
		r.pathA[i].a = kHilbertA[i];
		r.pathB[i].a = kHilbertB[i];
	}

	return filterGain;
}

[[gnu::always_inline]] inline q31_t FreqShifterFilter::doShift(q31_t input, HilbertState& state, q31_t sinVal,
                                                               q31_t cosVal) {
	// Add feedback
	input += multiply_32x32_rshift32_rounded(state.lastFeedback, feedback) << 1;

	// Hilbert Transform
	q31_t i = input;
	for (int k = 0; k < 3; k++)
		i = state.pathA[k].process(i);

	q31_t q = input;
	for (int k = 0; k < 3; k++)
		q = state.pathB[k].process(q);

	// Single Sideband Modulation
	// Up = I*cos - Q*sin
	// Down = I*cos + Q*sin
	q31_t iCos = multiply_32x32_rshift32_rounded(i, cosVal) << 1;
	q31_t qSin = multiply_32x32_rshift32_rounded(q, sinVal) << 1;

	q31_t up = iCos - qSin;
	q31_t down = iCos + qSin;

	// Morph Mix
	q31_t output;
	if (morphMix >= 0) {
		// Linear interpolation between Down (at 0) and Up (at max)
		output = multiply_32x32_rshift32_rounded(down, ONE_Q31 - morphMix) << 1;
		output += multiply_32x32_rshift32_rounded(up, morphMix) << 1;
	}
	else {
		// Linear interpolation between Ringmod (at -max) and Down (at 0)
		// For ringmod, we just use I*cos (DSB-SC)
		output = multiply_32x32_rshift32_rounded(down, ONE_Q31 + morphMix) << 1;
		output += multiply_32x32_rshift32_rounded(iCos, -morphMix) << 1;
	}

	state.lastFeedback = output;
	return output;
}

[[gnu::hot]] void FreqShifterFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:FreqShift-mono");
	q31_t* s = startSample;
	do {
		oscPhase += oscPhaseInc;
		q31_t sinVal = getSine(oscPhase);
		q31_t cosVal = getSine(oscPhase + 0x40000000u); // 90 deg shift

		*s = doShift(*s, l, sinVal, cosVal);
		s += sampleIncrement;
	} while (s < endSample);
}

[[gnu::hot]] void FreqShifterFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:FreqShift-stereo");
	q31_t* s = startSample;
	do {
		oscPhase += oscPhaseInc;
		q31_t sinVal = getSine(oscPhase);
		q31_t cosVal = getSine(oscPhase + 0x40000000u);

		*s = doShift(*s, l, sinVal, cosVal);
		*(s + 1) = doShift(*(s + 1), r, sinVal, cosVal);
		s += 2;
	} while (s < endSample);
}

} // namespace deluge::dsp::filter
