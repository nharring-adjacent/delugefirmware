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

#include "dsp/filter/phaser.h"

// Forward-declared so the unit test build doesn't have to pull in audio_engine.h.
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp::filter {

[[gnu::always_inline]] inline q31_t PhaserFilter::doPhaser(q31_t input, State& state) {
	// Feedback path: mix in the last wet output, scaled by the feedback coefficient.
	q31_t v = input + (multiply_32x32_rshift32_rounded(state.lastOut, feedback) << 1);

	// 4 stages of 1st-order allpass: y[n] = a*(y[n-1] - x[n]) + x[n-1]
	for (int32_t s = 0; s < kStages; ++s) {
		q31_t diff = state.yp[s] - v;
		q31_t y = (multiply_32x32_rshift32_rounded(a, diff) << 1) + state.xp[s];
		state.xp[s] = v;
		state.yp[s] = y;
		v = y;
	}

	state.lastOut = v;

	// Dry+wet mix: at equal magnitudes this produces the characteristic comb of notches.
	q31_t out = multiply_32x32_rshift32_rounded(input, dryMix) + multiply_32x32_rshift32_rounded(v, wetMix);
	return out << 1;
}

[[gnu::hot]] void PhaserFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:Phaser-mono");
	q31_t* s = startSample;
	do {
		*s = doPhaser(*s, l);
		s += sampleIncrement;
	} while (s < endSample);
}

[[gnu::hot]] void PhaserFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:Phaser-stereo");
	q31_t* s = startSample;
	do {
		*s = doPhaser(*s, l);
		*(s + 1) = doPhaser(*(s + 1), r);
		s += 2;
	} while (s < endSample);
}

q31_t PhaserFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode /*mode*/, q31_t morph, q31_t filterGain,
                              uint32_t pitch, int32_t modulatorBusIndex, int32_t release, int32_t audioModBusIndex,
                              int32_t audioModAmount) {
	// Map the frequency knob (0..Q31) to an allpass coefficient 'a'.
	// A phaser needs its notches to sweep through the audible range.
	// We map the knob to a target frequency in Hz and then to 'a'.
	float fNorm = (float)frequency / (float)ONE_Q31;
	fNorm = std::clamp(fNorm, 0.f, 1.f);

	// Logarithmic frequency mapping from ~100Hz to ~16kHz
	float freqHz = 100.0f * std::pow(160.0f, fNorm);
	float w0 = 2.0f * (float)M_PI * freqHz / (float)kSampleRate;
	float tanned = std::tan(w0 * 0.5f);
	float aF = (1.0f - tanned) / (1.0f + tanned);

	// Clamp to safe Q31 range.
	if (aF > 0.999f) {
		aF = 0.999f;
	}
	else if (aF < -0.999f) {
		aF = -0.999f;
	}
	a = (q31_t)(aF * (float)ONE_Q31);

	// Resonance → wet/dry balance. At res=0 we get pure dry (unity bypass, no phasing); at max res
	// we get full wet (deepest notches). The two coefficients sum to ONE_Q31, so the crossfade is
	// unity-gain — the `out << 1` in doPhaser only compensates the multiply's inherent halving, so
	// halving the coefficients here (as this used to) left the whole filter a permanent 6 dB down.
	// Removed lshiftAndSaturate<2> bug.
	q31_t resNorm = resonance < 0 ? -resonance : resonance;
	wetMix = resNorm;
	dryMix = ONE_Q31 - resNorm;

	// Morph → feedback. Sign of morph picks self-resonant character: positive = bright/peaky,
	// negative = darker. Clamp magnitude to <1 so the loop doesn't blow up.
	q31_t fb = morph;
	if (fb > (ONE_Q31 - (1 << 24))) {
		fb = ONE_Q31 - (1 << 24);
	}
	else if (fb < -(ONE_Q31 - (1 << 24))) {
		fb = -(ONE_Q31 - (1 << 24));
	}
	feedback = fb;

	return filterGain;
}

} // namespace deluge::dsp::filter
