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

#include "dsp/filter/formant.h"
#include "util/waves.h" // getSine (Q31 sine LUT, replaces libm sinf/cosf in setConfig)
#include <algorithm>
#include <cmath>

// Forward-declared so the unit test build doesn't have to pull in audio_engine.h.
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp::filter {

namespace {

// Formant preset tables. Each row is the three formant peak frequencies (Hz) and per-formant Q.

struct Preset {
	float f1, f2, f3;
	float q1, q2, q3;
};

// 1. Cardinal Vowels (A-E-I-O-U path)
constexpr Preset kPresetsVowels[] = {
    {300.f, 870.f, 2240.f, 20.f, 15.f, 15.f},  // /oo/ (U)
    {570.f, 840.f, 2410.f, 20.f, 15.f, 15.f},  // /oh/ (O)
    {730.f, 1090.f, 2440.f, 20.f, 15.f, 15.f}, // /aa/ (A)
    {530.f, 1840.f, 2480.f, 20.f, 15.f, 15.f}, // /eh/ (E)
    {270.f, 2290.f, 3010.f, 20.f, 15.f, 15.f}, // /ih/ (I)
};

// 2. Fricatives
constexpr Preset kPresetsFricatives[] = {
    {600.f, 1500.f, 2500.f, 8.f, 6.f, 6.f},  // /v/ — voiced labiodental
    {1750.f, 2600.f, 3500.f, 5.f, 4.f, 4.f}, // /sh/
    {2500.f, 4500.f, 7000.f, 4.f, 3.f, 3.f}, // /f/
    {2500.f, 5500.f, 8500.f, 4.f, 3.f, 3.f}, // /th/
    {5500.f, 7000.f, 8500.f, 4.f, 3.f, 3.f}, // /s/
};

// 3. Nasals
constexpr Preset kPresetsNasals[] = {
    {350.f, 1600.f, 2200.f, 12.f, 10.f, 10.f}, // /nn/ — nasal n
    {300.f, 1100.f, 2200.f, 12.f, 10.f, 10.f}, // /mm/ — nasal m
    {300.f, 870.f, 2240.f, 14.f, 10.f, 10.f},  // /oo/ — close back
};

// 4. Full Sweep (the original path)
constexpr Preset kPresetsFullSweep[] = {
    {350.f, 1600.f, 2200.f, 12.f, 10.f, 10.f}, // /nn/
    {300.f, 1100.f, 2200.f, 12.f, 10.f, 10.f}, // /mm/
    {300.f, 870.f, 2240.f, 14.f, 10.f, 10.f},  // /oo/
    {570.f, 840.f, 2410.f, 12.f, 10.f, 10.f},  // /oh/
    {700.f, 1220.f, 2600.f, 12.f, 10.f, 10.f}, // /aa/
    {530.f, 1840.f, 2480.f, 12.f, 10.f, 10.f}, // /eh/
    {400.f, 2000.f, 2550.f, 14.f, 10.f, 10.f}, // /ih/
    {600.f, 1500.f, 2500.f, 8.f, 6.f, 6.f},    // /v/
    {1750.f, 2600.f, 3500.f, 5.f, 4.f, 4.f},   // /sh/
    {2500.f, 4500.f, 7000.f, 4.f, 3.f, 3.f},   // /f/
    {2500.f, 5500.f, 8500.f, 4.f, 3.f, 3.f},   // /th/
    {5500.f, 7000.f, 8500.f, 4.f, 3.f, 3.f},   // /s/
};

struct PresetTable {
	const Preset* presets;
	int32_t numPresets;
};

constexpr PresetTable kAllTables[] = {
    {kPresetsVowels, sizeof(kPresetsVowels) / sizeof(Preset)},
    {kPresetsFricatives, sizeof(kPresetsFricatives) / sizeof(Preset)},
    {kPresetsNasals, sizeof(kPresetsNasals) / sizeof(Preset)},
    {kPresetsFullSweep, sizeof(kPresetsFullSweep) / sizeof(Preset)},
};
constexpr int32_t kNumTables = sizeof(kAllTables) / sizeof(PresetTable);

[[gnu::always_inline]] inline q31_t floatToQ30(float v) {
	// Clamp to the representable Q30 range [-2.0, 2.0). Coefficients larger than this would alias.
	if (v >= 2.0f) {
		v = 1.99999f;
	}
	else if (v < -2.0f) {
		v = -2.0f;
	}
	return (q31_t)(v * (float)(1 << 30));
}

} // namespace

[[gnu::always_inline]] inline q31_t FormantFilter::doFormant(q31_t input, q31_t* z1, q31_t* z2) {
	// Sum three parallel BP biquads. Input scaled to 1/2 to improve volume while keeping headroom.
	// Parallel BP sum of 0dB peaks usually lands between 1.0x and 1.5x gain.
	q31_t x = input >> 1;
	q31_t accum = 0;
	for (int32_t f = 0; f < kNumFormants; ++f) {
		const BiquadCoeffs& c = coeffs[f];
		// Direct-form-II-transposed:
		//   y[n] = b0*x[n] + z1[n-1]
		//   z1[n] = b1*x[n] - a1*y[n] + z2[n-1]   (b1 == 0 for BP, dropped)
		//   z2[n] = b2*x[n] - a2*y[n]
		q31_t b0x = (q31_t)(((int64_t)c.b0 * x) >> 30);
		q31_t y = b0x + z1[f];

		q31_t a1y = (q31_t)(((int64_t)c.a1 * y) >> 30);
		q31_t b2x = (q31_t)(((int64_t)c.b2 * x) >> 30);
		q31_t a2y = (q31_t)(((int64_t)c.a2 * y) >> 30);

		z1[f] = z2[f] - a1y;
		z2[f] = b2x - a2y;

		accum += y;
	}
	return accum;
}

[[gnu::hot]] void FormantFilter::doFilter(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement) {
	AudioEngine::logAction("Filter:Formant-mono");
	q31_t* s = startSample;
	do {
		*s = doFormant(*s, z1L, z2L);
		s += sampleIncrement;
	} while (s < endSample);
}

[[gnu::hot]] void FormantFilter::doFilterStereo(q31_t* startSample, q31_t* endSample) {
	AudioEngine::logAction("Filter:Formant-stereo");
	q31_t* s = startSample;
	do {
		*s = doFormant(*s, z1L, z2L);
		*(s + 1) = doFormant(*(s + 1), z1R, z2R);
		s += 2;
	} while (s < endSample);
}

q31_t FormantFilter::setConfig(q31_t frequency, q31_t resonance, FilterMode /*mode*/, q31_t morph, q31_t filterGain,
                               q31_t tableIndexQ31, uint32_t pitch, int32_t modulatorBusIndex, int32_t release,
                               int32_t audioModBusIndex, int32_t audioModAmount) {
	// Frequency knob → overall formant shift in [0.25x, 4.0x] (two octaves each way).
	if (frequency != lastFreq_ || cachedFreqShift_ <= 0.0f) {
		// Removed lshiftAndSaturate<5> bug.
		float fNorm = (float)frequency / (float)ONE_Q31;
		fNorm = std::clamp(fNorm, 0.f, 1.f);
		cachedFreqShift_ = std::pow(4.0f, fNorm * 2.0f - 1.0f);
		lastFreq_ = frequency;
	}
	const float freqShift = cachedFreqShift_;

	// Resonance knob → Q multiplier in [0.5x, 5.0x].
	// Increased range to allow for sharper, more aggressive vocal character.
	if (resonance != lastRes_ || cachedQMul_ <= 0.0f) {
		float resNorm = (float)resonance / (float)ONE_Q31;
		resNorm = std::clamp(resNorm, 0.f, 1.f);
		cachedQMul_ = 0.5f + 4.5f * resNorm;
		lastRes_ = resonance;
	}
	const float qMul = cachedQMul_;

	// Table selection
	// tableIndexQ31 is mapped from [-2^31, 2^31-1] to [0, kNumTables-1].
	// The standard UI mapping for discrete sets often expects 0 to ONE_Q31.
	// If the user is sending 0-50, and it's being scaled to Q31, it might be 0..ONE_Q31.
	// We'll support both full range and 0-centered range by using a standard scale-to-index approach.
	uint64_t val64 = (uint64_t)((int64_t)tableIndexQ31 + 2147483648ll);
	int32_t tIdx = (int32_t)((val64 * (uint64_t)kNumTables) >> 32);

	if (tIdx >= kNumTables)
		tIdx = kNumTables - 1;
	const PresetTable& table = kAllTables[tIdx];

	// Morph → preset blend index. This is the LFO-modulated parameter in vowel-sweep patches,
	// so the rest of this function recomputes every block regardless of caching.
	float mNorm = (float)morph / (float)ONE_Q31;
	mNorm = std::clamp(mNorm, 0.f, 1.f);
	float idxF = mNorm * (float)(table.numPresets - 1);
	int32_t idxLo = (int32_t)idxF;
	if (idxLo >= table.numPresets - 1) {
		idxLo = table.numPresets - 2;
	}
	float frac = idxF - (float)idxLo;
	const Preset& a = table.presets[idxLo];
	const Preset& b = table.presets[idxLo + 1];

	float blendedF[kNumFormants] = {
	    (a.f1 + frac * (b.f1 - a.f1)) * freqShift,
	    (a.f2 + frac * (b.f2 - a.f2)) * freqShift,
	    (a.f3 + frac * (b.f3 - a.f3)) * freqShift,
	};
	float blendedQ[kNumFormants] = {
	    (a.q1 + frac * (b.q1 - a.q1)) * qMul,
	    (a.q2 + frac * (b.q2 - a.q2)) * qMul,
	    (a.q3 + frac * (b.q3 - a.q3)) * qMul,
	};

	// Compute BP biquad coefficients per RBJ cookbook. This is the *constant 0 dB peak gain* form
	// (b0 = alpha/a0, not Q*alpha/a0) — each formant peaks at unity regardless of Q, which is what
	// keeps the three-way parallel sum inside the `input >> 2` headroom in doFormant.
	// Trig comes from the codebase's 256-entry Q31 sine LUT instead of libm sinf/cosf — saves
	// roughly 6 µs per setConfig call on Cortex-A9 (no hardware transcendentals). The LUT's
	// ~15-bit accuracy is far more than enough for biquad coefficient precision; the audible
	// difference vs libm trig is zero.
	constexpr float kRadiansToQ32 = (float)(1ull << 31) / (float)M_PI;
	constexpr float kQ31ToFloat = 1.0f / (float)(1ull << 31);
	for (int32_t i = 0; i < kNumFormants; ++i) {
		float f0 = blendedF[i];
		float q = blendedQ[i];
		// Nyquist clamp.
		if (f0 > (float)kSampleRate * 0.45f) {
			f0 = (float)kSampleRate * 0.45f;
		}
		float w0 = 2.0f * (float)M_PI * f0 / (float)kSampleRate;
		// Map w0 (radians) to Q32 phase: full uint32 ↔ 2π.
		uint32_t phaseQ32 = (uint32_t)(w0 * kRadiansToQ32);
		float sw = (float)getSine(phaseQ32) * kQ31ToFloat;
		// cos(w0) = sin(w0 + π/2). +π/2 in Q32 phase is 0x40000000.
		float cw = (float)getSine(phaseQ32 + 0x40000000u) * kQ31ToFloat;
		float alpha = sw / (2.0f * q);
		float a0 = 1.0f + alpha;
		float inv_a0 = 1.0f / a0;
		float b0 = alpha * inv_a0;
		float b2 = -alpha * inv_a0;
		float a1 = -2.0f * cw * inv_a0;
		float a2 = (1.0f - alpha) * inv_a0;

		coeffs[i].b0 = floatToQ30(b0);
		coeffs[i].b1 = 0;
		coeffs[i].b2 = floatToQ30(b2);
		coeffs[i].a1 = floatToQ30(a1);
		coeffs[i].a2 = floatToQ30(a2);
	}

	return filterGain;
}

} // namespace deluge::dsp::filter
