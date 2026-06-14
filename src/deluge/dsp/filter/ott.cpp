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

#include "dsp/filter/ott.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cmath>

namespace deluge::dsp::filter {

void OTTFilter::resetFilter() {
	for (auto& b : bands) {
		b.env = 0;
		b.lpL.reset();
		b.lpR.reset();
		b.hpL.reset();
		b.hpR.reset();
	}
	xLowL.reset();
	xLowR.reset();
	xHighL.reset();
	xHighR.reset();
}

q31_t OTTFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode lpfMode, q31_t lpfMorph, q31_t filterGain,
                           uint32_t pitch, int32_t modulatorBusIndex, int32_t release, int32_t audioModBusIndex,
                           int32_t audioModAmount) {
	// Map OTT parameters from standard Filter knobs
	// Frequency -> Time scale (base envelope speed)
	// Resonance -> Depth (wet/dry)
	// Morph -> Makeup Gain

	depth = std::clamp<q31_t>(resonance, 0, ONE_Q31);
	makeupGain = ONE_Q31 + (lpfMorph >> 1); // Up to +6dB makeup gain

	sidechainBus = modulatorBusIndex; // Optional sidechain bus for envelope

	// Scale time constants based on frequency knob
	float ts = float(frequency) / ONE_Q31f;
	if (ts < 0.01f)
		ts = 0.01f;

	attackDown = std::exp(-1000.0f / (kSampleRate * 0.1f * ts));
	releaseDown = std::exp(-1000.0f / (kSampleRate * 100.0f * ts));
	attackUp = std::exp(-1000.0f / (kSampleRate * 10.0f * ts));
	releaseUp = std::exp(-1000.0f / (kSampleRate * 5.0f * ts));

	// Crossovers: ~88Hz and ~2.5kHz
	freqLow = 4200000;
	freqHigh = 120000000;

	return filterGain;
}

[[gnu::always_inline]] inline void OTTFilter::processSample(q31_t& left, q31_t& right) {
	q31_t inL = left;
	q31_t inR = right;

	// Split Low / Rest
	q31_t lowL = xLowL.doFilter(inL, freqLow);
	q31_t lowR = xLowR.doFilter(inR, freqLow);

	q31_t restL = inL - lowL;
	q31_t restR = inR - lowR;

	// Split Mid / High
	q31_t midL = xHighL.doFilter(restL, freqHigh);
	q31_t midR = xHighR.doFilter(restR, freqHigh);

	q31_t highL = restL - midL;
	q31_t highR = restR - midR;

	q31_t bandL[3] = {lowL, midL, highL};
	q31_t bandR[3] = {lowR, midR, highR};

	q31_t outL = 0;
	q31_t outR = 0;

	// Hardcoded OTT params to match typical upward/downward behavior
	const float downThresh = 0.25f; // -12dB
	const float upThresh = 0.06f;   // -24dB
	const float ratioDown = 4.0f;
	const float ratioUp = 2.0f;

	for (int b = 0; b < 3; ++b) {
		auto& s = bands[b];

		// Env follower (RMS approx)
		float l = float(bandL[b]) / ONE_Q31f;
		float r = float(bandR[b]) / ONE_Q31f;
		float targetEnv = std::sqrt((l * l + r * r) * 0.5f + 1e-12f);

		if (targetEnv > s.env)
			s.env = attackDown * s.env + (1.0f - attackDown) * targetEnv;
		else
			s.env = releaseDown * s.env + (1.0f - releaseDown) * targetEnv;

		float dbEnv = 20.0f * std::log10(s.env + 1e-12f);
		float dbDown = 20.0f * std::log10(downThresh);
		float dbUp = 20.0f * std::log10(upThresh);

		float gainDB = 0;
		if (dbEnv > dbDown) {
			gainDB -= (dbEnv - dbDown) * (1.0f - 1.0f / ratioDown);
		}
		else if (dbEnv < dbUp) {
			gainDB += (dbUp - dbEnv) * (1.0f - 1.0f / ratioUp);
		}

		float targetGain = std::pow(10.0f, gainDB / 20.0f);
		q31_t gainFixed = (q31_t)(targetGain * ONE_Q31f);

		// Apply makeup gain to High band
		if (b == 2)
			gainFixed = multiply_32x32_rshift32(gainFixed, makeupGain) << 1;

		outL += multiply_32x32_rshift32(bandL[b], gainFixed) << 2;
		outR += multiply_32x32_rshift32(bandR[b], gainFixed) << 2;

		// Track output level for visualization
		float oL = float(multiply_32x32_rshift32(bandL[b], gainFixed)) / ONE_Q31f;
		float oR = float(multiply_32x32_rshift32(bandR[b], gainFixed)) / ONE_Q31f;
		float targetOut = std::sqrt((oL * oL + oR * oR) * 0.5f + 1e-12f);
		s.outLevel = 0.99f * s.outLevel + 0.01f * targetOut;
	}

	// Mix
	left = inL + (q31_t)(((int64_t)(outL - inL) * depth) >> 31);
	right = inR + (q31_t)(((int64_t)(outR - inR) * depth) >> 31);
}

[[gnu::hot]] void OTTFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrememt) {
	AudioEngine::logAction("Filter:OTT-mono");
	q31_t* currentSample = startSample;
	do {
		q31_t s = *currentSample;
		processSample(s, s);
		*currentSample = s;
		currentSample += sampleIncrememt;
	} while (currentSample < endSample);
}

[[gnu::hot]] void OTTFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:OTT-stereo");
	q31_t* currentSample = startSample;
	do {
		q31_t l = *currentSample;
		q31_t r = *(currentSample + 1);
		processSample(l, r);
		*currentSample = l;
		*(currentSample + 1) = r;
		currentSample += 2;
	} while (currentSample < endSample);
}

} // namespace deluge::dsp::filter
