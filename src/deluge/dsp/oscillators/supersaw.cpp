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

#include "supersaw.h"
#include "band_limited_saw.h"
#include "util/fixedpoint.h"
#include <algorithm>
#include <cmath>

// See the note in hypersaw.cpp: forward-declare just the logging hook rather than pulling in the
// full audio_engine.h, so this oscillator stays cheap to unit-test in isolation.
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

// Per-saw frequency-ratio offset (Q31) at the *maximum* per-step detune of ~20 cents, indexed by
// saw 0..6 (steps -3..+3). At runtime these are scaled down by `detuneScale` so the param sweeps
// the step from 3 cents up to this 20-cent maximum. Because cents are logarithmic the table is
// slightly asymmetric; scaling it linearly introduces well under a cent of error across the range.
constexpr int32_t kRatioAtMaxStep[7] = {
    -73151177, // -3 → -60 cents
    -49048594, // -2 → -40 cents
    -24665953, // -1 → -20 cents
    0,         //  0 → 0
    24952558,  // +1 → +20 cents
    50195051,  // +2 → +40 cents
    75730847,  // +3 → +60 cents
};

// Per-saw pan position (Q31 signed, -1..+1) at full Stereo Spread. The centre saw stays centred;
// each trio of side saws is placed equidistant across its half of the field, outermost-detune
// saw at the hard edge.
constexpr int32_t kPanAtFullSpread[7] = {
    -2147483647, // -3 → hard left
    -1431655765, // -2 → 2/3 left
    -715827882,  // -1 → 1/3 left
    0,           //  0 → centre
    715827882,   // +1 → 1/3 right
    1431655765,  // +2 → 2/3 right
    2147483647,  // +3 → hard right
};

// Detune param maps to a step scale of 3/20 (min) .. 1.0 (max) of kRatioAtMaxStep.
constexpr int32_t kDetuneScaleBase = 322122547;   // 0.15 in Q31 (= 3-cent step / 20-cent step)
constexpr int32_t kDetuneScaleRange = 1825361101; // 0.85 in Q31

// The seven saws are always detuned, so they sum *decorrelated*, not in phase. Decorrelated
// summation grows as √N, not N — so each saw's gain is normalised by √7, not 7. (Dividing by 7
// is only correct for a phase-locked stack, and made the level sag ~8 dB as the detune pulled
// the saws apart.) kPerSawGain is that √7-normalised per-saw gain — the level a centred saw
// contributes to one channel. Saws come from bandLimitedSawQ27, so the accumulator is Q27 × gain;
// kAccumulatorShift converts back to a sample. A shift of 27 RMS-matches the decorrelated stack
// to a single full-scale saw — the operating point renderHypersaw also sits at (its makeup gain
// ramps to √7). A decorrelated stack is peakier than one saw, so beating peaks momentarily exceed
// full scale; supersawSatI32 clamps them, exactly as the hypersaw leans on satToQ31.
constexpr int32_t kPerSawGain = 811675283; // 2^31 / √7
constexpr int32_t kAccumulatorShift = 27;

// Scale a Q31 ratio by a Q31 amount. Widened to int64 so the product can't wrap.
// Named distinctly from hypersaw.cpp's helpers: both files land in the same unity build.
[[gnu::always_inline]] inline int32_t supersawScaleQ31(int32_t a, int32_t b) {
	return (int32_t)(((int64_t)a * b) >> 31);
}

// Apply a fractional (Q31) detune to a phase increment.
[[gnu::always_inline]] inline uint32_t supersawApplyDetune(uint32_t phaseIncrement, int32_t detuneQ31) {
	int32_t delta = (int32_t)(((int64_t)(int32_t)phaseIncrement * detuneQ31) >> 31);
	return phaseIncrement + (uint32_t)delta;
}

// Clamp a wide accumulator result back into the int32 sample range. Beating peaks of the
// √7-normalised stack can momentarily exceed full scale; saturating here is cheaper and cleaner
// than carrying extra headroom through the whole signal path.
[[gnu::always_inline]] inline int32_t supersawSatI32(int64_t v) {
	if (v > 2147483647) {
		return 2147483647;
	}
	if (v < -2147483647) {
		return -2147483647; // symmetric clamp — avoid emitting INT32_MIN
	}
	return (int32_t)v;
}

} // namespace

void renderSupersaw(uint32_t phaseIncrement, int32_t detune, int32_t stereoSpread, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, bool stereo, int32_t* bufferStart,
                    int32_t numSamples) {
	AudioEngine::logAction("Osc:Supersaw");

	// Params arrive signed from the mod matrix but are semantically unsigned magnitudes here, and
	// the hybrid-param final value tops out near 2^30 — widen to a full-scale Q31 [0, ~2^31).
	const uint32_t detuneAbs = detune < 0 ? (uint32_t)-detune : (uint32_t)detune;
	const uint32_t spreadAbs = stereoSpread < 0 ? (uint32_t)-stereoSpread : (uint32_t)stereoSpread;
	const int32_t detuneNorm = (int32_t)std::min(detuneAbs << 1, (uint32_t)0x7FFFFFFF);
	const int32_t spreadNorm = (int32_t)std::min(spreadAbs << 1, (uint32_t)0x7FFFFFFF);

	// 3-cent step at detuneNorm=0, 20-cent step at full.
	const int32_t detuneScale = kDetuneScaleBase + supersawScaleQ31(detuneNorm, kDetuneScaleRange);

	uint32_t perSawIncrement[7];
	for (int32_t i = 0; i < 7; ++i) {
		perSawIncrement[i] = supersawApplyDetune(phaseIncrement, supersawScaleQ31(kRatioAtMaxStep[i], detuneScale));
	}

	int32_t amplitudeNow = amplitude;

	if (stereo) {
		// Per-saw L/R gains with a constant-power pan: gainL = g·√(1−pan), gainR = g·√(1+pan).
		// A centred saw (pan 0) sits at full kPerSawGain in both channels; panning a saw boosts
		// its near channel and fades the far one with gainL² + gainR² held constant. Because
		// kPanAtFullSpread is symmetric (Σpan = 0), every channel's decorrelated sum-of-squares
		// stays at 7·kPerSawGain² for *any* Stereo Spread — widening the field re-places the saws
		// without ducking the level. (The old linear far-channel taper pinned the near channel and
		// let the far channel — and so the per-channel RMS — sag ~2 dB at full spread.)
		int32_t gainL[7];
		int32_t gainR[7];
		for (int32_t i = 0; i < 7; ++i) {
			int32_t pan = supersawScaleQ31(kPanAtFullSpread[i], spreadNorm); // Q31 signed, -1..+1
			float panF = (float)pan * (1.0f / 2147483648.0f);                // -1..+1
			gainL[i] = (int32_t)((float)kPerSawGain * std::sqrt(1.0f - panF));
			gainR[i] = (int32_t)((float)kPerSawGain * std::sqrt(1.0f + panF));
		}

		for (int32_t i = 0; i < numSamples; ++i) {
			int64_t accL = 0;
			int64_t accR = 0;
			for (int32_t k = 0; k < 7; ++k) {
				phases[k] += perSawIncrement[k];
				int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
				accL += (int64_t)saw * gainL[k];
				accR += (int64_t)saw * gainR[k];
			}
			int32_t outL = supersawSatI32(accL >> kAccumulatorShift);
			int32_t outR = supersawSatI32(accR >> kAccumulatorShift);

			if (applyAmplitude) {
				amplitudeNow += amplitudeIncrement;
				bufferStart[i << 1] =
				    multiply_accumulate_32x32_rshift32_rounded(bufferStart[i << 1], outL, amplitudeNow);
				bufferStart[(i << 1) + 1] =
				    multiply_accumulate_32x32_rshift32_rounded(bufferStart[(i << 1) + 1], outR, amplitudeNow);
			}
			else {
				bufferStart[i << 1] = outL;
				bufferStart[(i << 1) + 1] = outR;
			}
		}
		return;
	}

	// Mono: Stereo Spread has no field to act on, so all seven saws sum at equal level.
	for (int32_t i = 0; i < numSamples; ++i) {
		int64_t acc = 0;
		for (int32_t k = 0; k < 7; ++k) {
			phases[k] += perSawIncrement[k];
			int32_t saw = bandLimitedSawQ27(phases[k], perSawIncrement[k]);
			acc += (int64_t)saw * kPerSawGain;
		}
		int32_t out = supersawSatI32(acc >> kAccumulatorShift);

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			bufferStart[i] = multiply_accumulate_32x32_rshift32_rounded(bufferStart[i], out, amplitudeNow);
		}
		else {
			bufferStart[i] = out;
		}
	}
}

} // namespace deluge::dsp
