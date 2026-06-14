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
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cmath>

// Forward-declared so the unit test build doesn't have to pull in audio_engine.h.
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp::filter {

[[gnu::always_inline]] inline q31_t CombFilter::doComb(q31_t input, q31_t* buffer, int32_t& idx, q31_t& filterstore,
                                                       q31_t modulator) {
	// 1. Exciter Gating
	// If modulator bus is active, use its energy to gate the input to the comb.
	if (modulatorBusIndex_ >= 0) {
		q31_t modEnv = (modulator < 0) ? -modulator : modulator;
		// threshold (release_) is Q31, 0 to 1.0.
		if (modEnv < release_) {
			input = 0; // Gate closed - allow resonator to ring without new excitation
		}
	}

	// 2. Interpolated read from delay line.
	// delaySamplesFixed is Q15.16
	uint32_t readIdxFixed = ((uint32_t)idx << 16) - delaySamplesFixed;
	if ((int32_t)readIdxFixed < 0) {
		readIdxFixed += ((uint32_t)kMaxDelay << 16);
	}
	int32_t i1 = readIdxFixed >> 16;
	int32_t i2 = (i1 + 1 == kMaxDelay) ? 0 : i1 + 1;
	uint32_t fracFixed = (readIdxFixed & 0xFFFF); // Q16 fractional part

	q31_t s1 = buffer[i1];
	q31_t s2 = buffer[i2];
	// Interpolate using fixed-point: s1 + (s2 - s1) * fracFixed / 65536
	q31_t tapped = s1 + (q31_t)(((int64_t)(s2 - s1) * (int32_t)fracFixed) >> 16);

	// 3. Damping (1-pole LP) on the tapped signal.
	filterstore = (multiply_32x32_rshift32_rounded(tapped, damp2) //<
	               + multiply_32x32_rshift32_rounded(filterstore, damp1))
	              << 1;

	// 4. Write feedback into the delay line.
	buffer[idx] = input + (multiply_32x32_rshift32_rounded(filterstore, feedback) << 1);

	if (++idx >= kMaxDelay) {
		idx = 0;
	}

	// 5. Return dry/wet mix (feedforward comb behavior at feedback=0).
	return add_saturate(input, tapped);
}

[[gnu::hot]] void CombFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:Comb-mono");
	const StereoSample* modBuf = nullptr;
	if (modulatorBusIndex_ >= 0 && modulatorBusIndex_ < AudioEngine::kNumInternalBusses) {
		uint32_t prevSlot = (AudioEngine::audioBlockSequence - 1) & 3;
		modBuf = AudioEngine::internalBusses[modulatorBusIndex_].slots[prevSlot].data();
	}

	q31_t* s = startSample;
	int32_t i = 0;
	do {
		q31_t mod = modBuf ? (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].l >> 1)
		                         + (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].r >> 1)
		                   : 0;
		*s = doComb(*s, bufferL, idxL, filterstoreL, mod);
		s += sampleIncrement;
		i++;
	} while (s < endSample);
}

[[gnu::hot]] void CombFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:Comb-stereo");
	const StereoSample* modBuf = nullptr;
	if (modulatorBusIndex_ >= 0 && modulatorBusIndex_ < AudioEngine::kNumInternalBusses) {
		uint32_t prevSlot = (AudioEngine::audioBlockSequence - 1) & 3;
		modBuf = AudioEngine::internalBusses[modulatorBusIndex_].slots[prevSlot].data();
	}

	q31_t* s = startSample;
	int32_t i = 0;
	do {
		q31_t mod = modBuf ? (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].l >> 1)
		                         + (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].r >> 1)
		                   : 0;
		*s = doComb(*s, bufferL, idxL, filterstoreL, mod);
		*(s + 1) = doComb(*(s + 1), bufferR, idxR, filterstoreR, mod);
		s += 2;
		i++;
	} while (s < endSample);
}

q31_t CombFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode mode, q31_t morph, q31_t filterGain,
                            uint32_t pitch, int32_t modulatorBusIndex, int32_t release, int32_t audioModBusIndex,
                            int32_t audioModAmount) {
	modulatorBusIndex_ = modulatorBusIndex;
	audioModBusIndex_ = audioModBusIndex;
	audioModAmount_ = audioModAmount;
	release_ = release + 2147483648u; // Convert Q31 bipolar to 0..max unipolar threshold

	// frequency is the standard log-cutoff from the Deluge engine.
	// It already includes: FREQ knob + Key Tracking (Note) + Env/LFO modulation.
	// Map to delay length [2.0, 511.0] samples.
	float fNorm = (float)frequency / (float)ONE_Q31;
	fNorm = std::clamp(fNorm, 0.f, 1.f);

	// Logarithmic frequency mapping matching standard filter feel (~20Hz to ~20kHz)
	constexpr float kMinHz = 20.f;
	constexpr float kMaxHz = 20000.f;
	constexpr float kRatio = kMaxHz / kMinHz;
	float freqHz = kMinHz * std::pow(kRatio, fNorm);
	float delaySamplesFloat = (float)kSampleRate / freqHz;

	if (delaySamplesFloat > (float)kMaxDelay - 1.0f) {
		delaySamplesFloat = (float)kMaxDelay - 1.0f;
	}
	else if (delaySamplesFloat < 2.0f) {
		delaySamplesFloat = 2.0f;
	}

	delaySamplesFixed = (uint32_t)(delaySamplesFloat * 65536.0f);

	// Resonance knob → feedback.
	// For RESONATOR mode, we force high resonance for Karplus-Strong style ringing.
	if (mode == FilterMode::RESONATOR) {
		feedback = ONE_Q31 - (1 << 20); // Near-infinite ringing
	}
	else {
		constexpr q31_t kMaxFeedback = ONE_Q31 - (1 << 24);
		feedback = std::clamp<q31_t>(resonance, -kMaxFeedback, kMaxFeedback);
	}

	// Morph → damping coefficient.
	q31_t morphAbs = morph < 0 ? -morph : morph;
	damp1 = morphAbs;
	damp2 = ONE_Q31 - morphAbs;

	return filterGain;
}

} // namespace deluge::dsp::filter
