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

#include "dsp/filter/vocoder.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cmath>

namespace deluge::dsp::filter {

q31_t VocoderFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode /*mode*/, q31_t morph, q31_t filterGain,
                               uint32_t /*pitch*/, int32_t modulatorBusIndex, int32_t release,
                               int32_t /*audioModBusIndex*/, int32_t /*audioModAmount*/) {
	modulatorBusIndex_ = modulatorBusIndex;

	// Use release parameter for envelope smoothing (Threshold knob)
	float releaseMs = 5.0f + ((float)(release + 2147483648u) / (float)4294967296.0f) * 500.0f;
	releaseCoeff = (q31_t)(ONE_Q31 * std::exp(-1.0f / (releaseMs * (float)kSampleRate / 1000.0f)));

	// FREQ knob → Anchor frequency (Center of warp)
	float fNorm = (float)frequency / (float)ONE_Q31;
	float anchorHz = 20.0f * std::pow(1000.0f, fNorm);

	// MORPH knob → Warp Ratio (Explosion)
	// 50% = 1.0 (linear), <50% = imploding, >50% = exploding
	float morphNorm = (float)morph / (float)ONE_Q31;
	float warpRatio = std::pow(4.0f, morphNorm * 2.0f - 1.0f); // 0.25x to 4.0x

	// Resonance knob → Q (bandwidth)
	q31_t qVal = std::max<q31_t>(resonance, 1 << 24);

	// Base frequencies for 8 bands (log-spaced from 100Hz to 10kHz)
	constexpr float kBaseFreqs[kNumBands] = {100.f, 250.f, 500.f, 1000.f, 2000.f, 4000.f, 7000.f, 11000.f};

	for (int i = 0; i < kNumBands; i++) {
		// Analysis bands cluster around anchor as warpRatio increases
		float analysisHz = anchorHz * std::pow(kBaseFreqs[i] / 1000.0f, 1.0f / warpRatio);
		// Synthesis bands spread away from anchor as warpRatio increases
		float synthesisHz = anchorHz * std::pow(kBaseFreqs[i] / 1000.0f, warpRatio);

		analysisHz = std::clamp(analysisHz, 20.0f, 20000.0f);
		synthesisHz = std::clamp(synthesisHz, 20.0f, 20000.0f);

		q31_t fAna = (q31_t)((analysisHz / 22050.0f) * ONE_Q31);
		q31_t fSyn = (q31_t)((synthesisHz / 22050.0f) * ONE_Q31);

		bands[i].modulator.configure(fAna, qVal, FilterMode::SVF_BAND, 0, ONE_Q31);
		bands[i].carrierL.configure(fSyn, qVal, FilterMode::SVF_BAND, 0, ONE_Q31);
		bands[i].carrierR.configure(fSyn, qVal, FilterMode::SVF_BAND, 0, ONE_Q31);
	}

	return filterGain;
}

[[gnu::hot]] void VocoderFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:Vocoder-mono");
	int32_t numSamples = (endSample - startSample) / sampleIncrement;

	// 1. Get modulator audio from bus
	const StereoSample* modBuf = nullptr;
	if (modulatorBusIndex_ >= 0 && modulatorBusIndex_ < AudioEngine::kNumInternalBusses) {
		uint32_t prevSlot = (AudioEngine::audioBlockSequence - 1) & 3;
		modBuf = AudioEngine::internalBusses[modulatorBusIndex_].slots[prevSlot].data();
	}

	// 2. Process samples
	q31_t* s = startSample;
	for (int i = 0; i < numSamples; i++) {
		q31_t carrier = *s;
		q31_t modulator = modBuf ? (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].l >> 1)
		                               + (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].r >> 1)
		                         : 0;

		q31_t output = 0;
		for (int b = 0; b < kNumBands; b++) {
			// Analysis
			q31_t mBand = modulator;
			bands[b].modulator.filterMono(&mBand, &mBand + 1);
			q31_t envNow = (mBand < 0) ? -mBand : mBand;

			// Envelope follower (fast attack, slow release from morph)
			if (envNow > bands[b].envelope) {
				bands[b].envelope = envNow;
			}
			else {
				bands[b].envelope = multiply_32x32_rshift32_rounded(bands[b].envelope, releaseCoeff) << 1;
			}

			// Synthesis
			q31_t cBand = carrier;
			bands[b].carrierL.filterMono(&cBand, &cBand + 1);

			// Modulate carrier band by modulator envelope
			q31_t res = multiply_32x32_rshift32_rounded(cBand, bands[b].envelope) << 1;
			output += res;

			// Tracking output level for visualization
			float oL = (float)res / ONE_Q31f;
			bands[b].outLevel = 0.99f * bands[b].outLevel + 0.01f * std::abs(oL);
		}

		*s = output;
		s += sampleIncrement;
	}
}

[[gnu::hot]] void VocoderFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:Vocoder-stereo");
	int32_t numSamples = (endSample - startSample) / 2;

	const StereoSample* modBuf = nullptr;
	if (modulatorBusIndex_ >= 0 && modulatorBusIndex_ < AudioEngine::kNumInternalBusses) {
		uint32_t prevSlot = (AudioEngine::audioBlockSequence - 1) & 3;
		modBuf = AudioEngine::internalBusses[modulatorBusIndex_].slots[prevSlot].data();
	}

	q31_t* s = startSample;
	for (int i = 0; i < numSamples; i++) {
		q31_t carrierL = *s;
		q31_t carrierR = *(s + 1);
		q31_t modulator = modBuf ? (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].l >> 1)
		                               + (modBuf[i & (SSI_TX_BUFFER_NUM_SAMPLES - 1)].r >> 1)
		                         : 0;

		q31_t outL = 0;
		q31_t outR = 0;
		for (int b = 0; b < kNumBands; b++) {
			// Analysis (Modulator is mono)
			q31_t mBand = modulator;
			bands[b].modulator.filterMono(&mBand, &mBand + 1);
			q31_t envNow = (mBand < 0) ? -mBand : mBand;

			if (envNow > bands[b].envelope) {
				bands[b].envelope = envNow;
			}
			else {
				bands[b].envelope = multiply_32x32_rshift32_rounded(bands[b].envelope, releaseCoeff) << 1;
			}

			// Synthesis
			q31_t cBandL = carrierL;
			q31_t cBandR = carrierR;
			bands[b].carrierL.filterMono(&cBandL, &cBandL + 1);
			bands[b].carrierR.filterMono(&cBandR, &cBandR + 1);

			q31_t resL = multiply_32x32_rshift32_rounded(cBandL, bands[b].envelope) << 1;
			q31_t resR = multiply_32x32_rshift32_rounded(cBandR, bands[b].envelope) << 1;
			outL += resL;
			outR += resR;

			// Tracking output level for visualization
			float oL = (float)resL / ONE_Q31f;
			float oR = (float)resR / ONE_Q31f;
			bands[b].outLevel = 0.99f * bands[b].outLevel + 0.01f * std::sqrt((oL * oL + oR * oR) * 0.5f + 1e-12f);
		}

		*s = outL;
		*(s + 1) = outR;
		s += 2;
	}
}

} // namespace deluge::dsp::filter
