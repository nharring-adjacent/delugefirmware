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

#include "phase_distortion.h"
#include "util/fixedpoint.h"
#include "util/waves.h"
#include <cstdint>

// Forward-declare the audio logging hook without pulling in audio_engine.h (which would
// drag in FatFs / Sound / scheduler transitively, making unit-test isolation harder).
namespace AudioEngine {
void logAudioAction(char const* string, const char* file, int line);
} // namespace AudioEngine
#define logAction(string) logAudioAction(string, __FILE__, __LINE__)

namespace deluge::dsp {

namespace {

// Treat the DCW param magnitude as the warp depth. The PHASE_WIDTH knob is bipolar in the param
// system but CZ DCW only has one direction — sign doesn't matter musically here.
[[gnu::always_inline]] inline uint32_t dcwMagnitude(int32_t dcw) {
	uint32_t mag = (uint32_t)(dcw < 0 ? -dcw : dcw);
	// Clamp to Q31 max so the warp params stay in their precomputed ranges.
	return mag > 0x7FFFFFFFu ? 0x7FFFFFFFu : mag;
}

// Output one sample into the buffer with the standard apply/overwrite semantics.
[[gnu::always_inline]] inline void writeSample(int32_t* sample, int32_t value, int32_t amplitudeNow,
                                               bool applyAmplitude) {
	if (applyAmplitude) {
		*sample = multiply_accumulate_32x32_rshift32_rounded(*sample, value, amplitudeNow);
	}
	else {
		*sample = value;
	}
}

// ─── Two-segment piecewise-linear phase warp ───
//
// Used for CZ-Saw and as a building block for the more complex shapes. Maps phase ∈ [0, 2^32)
// to a warped phase ∈ [0, 2^32) such that the first segment [0, t) compresses into the first
// half [0, 2^31), and the second segment [t, 2^32) stretches into the second half [2^31, 2^32).
// At dcw=0, t = 2^31 and the warp is the identity. As dcw → 2^31, t → 0 and almost the entire
// cycle is squashed into the second half.
struct TwoSegmentWarp {
	uint32_t t;  // segment boundary in Q32 phase units
	uint32_t k1; // 2^32 / t          (scaled multiplier for first segment)
	uint32_t k2; // 2^32 / (2^32 - t) (scaled multiplier for second segment)

	static TwoSegmentWarp make(uint32_t dcw) {
		// dcw ∈ [0, 2^31]; produce t with a floor to keep k1 in uint32.
		uint32_t t = 0x80000000u - dcw;
		if (t < 0x10000u) {
			t = 0x10000u;
		}
		uint64_t k1Wide = (1ull << 32) / t;
		uint64_t k2Wide = (1ull << 32) / ((1ull << 32) - t);
		return {t, (uint32_t)(k1Wide > 0xFFFFFFFFu ? 0xFFFFFFFFu : k1Wide),
		        (uint32_t)(k2Wide > 0xFFFFFFFFu ? 0xFFFFFFFFu : k2Wide)};
	}

	[[gnu::always_inline]] inline uint32_t apply(uint32_t phase) const {
		if (phase < t) {
			return (uint32_t)(((uint64_t)phase * k1) >> 1);
		}
		return 0x80000000u + (uint32_t)(((uint64_t)(phase - t) * k2) >> 1);
	}
};

// ─── CZ-Saw ───
// Two-segment warp + sine lookup. As DCW rises, the warped phase ramps faster in the second
// half — producing a soft-attack / hard-decay shape with a strong fundamental and a comb-like
// spectrum sweeping with DCW.
void renderCzSaw(uint32_t phase, uint32_t phaseIncrement, uint32_t dcw, int32_t amplitude, int32_t amplitudeIncrement,
                 bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	const TwoSegmentWarp warp = TwoSegmentWarp::make(dcw);
	int32_t amp = amplitude;
	uint32_t ph = phase;
	for (int32_t i = 0; i < numSamples; ++i) {
		ph += phaseIncrement;
		uint32_t warped = warp.apply(ph);
		int32_t value = getSine(warped);
		amp += amplitudeIncrement;
		writeSample(bufferStart + i, value, amp, applyAmplitude);
	}
}

// ─── CZ-Square ───
// True square wave with sine-shaped edges. The master cycle is divided into 5 segments:
// rising edge (sine quarter), flat top (held at +Q31), falling edge (sine half from peak to
// trough through zero), flat bottom (held at -Q31), rising edge wrap (sine quarter from
// trough back to zero). `halfWidth` (controlled by DCW) determines the edge duration —
// shrinking it makes the edges steeper, producing a more pulse-like waveform.
//
// At DCW=0: halfWidth=2^30, so the entire cycle is edges (no flat top/bottom) — equivalent
// to a smooth cosine. As DCW rises toward 2^31, halfWidth shrinks toward 2^29, leaving
// substantial flat regions, producing an increasingly hard square.
void renderCzSquare(uint32_t phase, uint32_t phaseIncrement, uint32_t dcw, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	uint32_t halfWidth = 0x40000000u - (dcw >> 2);
	if (halfWidth < 0x10000u) {
		halfWidth = 0x10000u;
	}
	const uint32_t fastBoundary = halfWidth;                 // end of first rising edge
	const uint32_t fastStart2 = 0x80000000u - halfWidth;     // start of falling edge
	const uint32_t fastEnd2 = 0x80000000u + halfWidth;       // end of falling edge
	const uint32_t fastStart3 = 0xFFFFFFFFu - halfWidth + 1; // start of wrap rising edge

	// kFast: phase span `halfWidth` → sine-LUT span `2^30` (a quarter of the sine cycle).
	// Falling edge is special: its phase span is `2*halfWidth` and it traverses a full half
	// of the sine cycle (peak→trough), so we use the same kFast with a `>> 2` shift instead
	// of `>> 1`, which scales the output to `2^31`.
	const uint32_t kFast = (uint32_t)((1ull << 32) / (uint64_t)halfWidth);

	constexpr int32_t kFlatTop = 0x7FFFFFFF;
	constexpr int32_t kFlatBottom = -0x7FFFFFFF;

	int32_t amp = amplitude;
	uint32_t ph = phase;
	for (int32_t i = 0; i < numSamples; ++i) {
		ph += phaseIncrement;
		int32_t value;
		if (ph < fastBoundary) {
			// Rising edge: warped 0 → 2^30, sine goes 0 → +1.
			uint32_t warped = (uint32_t)(((uint64_t)ph * kFast) >> 2);
			value = getSine(warped);
		}
		else if (ph < fastStart2) {
			value = kFlatTop;
		}
		else if (ph < fastEnd2) {
			// Falling edge: warped 2^30 → 3*2^30, sine goes +1 → 0 → -1.
			uint32_t warped = 0x40000000u + (uint32_t)(((uint64_t)(ph - fastStart2) * kFast) >> 2);
			value = getSine(warped);
		}
		else if (ph < fastStart3) {
			value = kFlatBottom;
		}
		else {
			// Rising edge wrap: warped 3*2^30 → 2^32, sine goes -1 → 0.
			uint32_t warped = 0xC0000000u + (uint32_t)(((uint64_t)(ph - fastStart3) * kFast) >> 2);
			value = getSine(warped);
		}
		amp += amplitudeIncrement;
		writeSample(bufferStart + i, value, amp, applyAmplitude);
	}
}

// ─── CZ-Pulse ───
// Gated sine pulse: the first segment of the master cycle (length `warp.t`, controlled by DCW)
// is silent; the second segment outputs a sine whose phase is the warped phase. This gives
// the characteristic "pulse + sine ring" timbre and a duty cycle that sweeps with DCW. At
// DCW=0 the segment boundary is at master mid-cycle (50% duty); at high DCW the active
// region shrinks toward a brief sine burst.
void renderCzPulse(uint32_t phase, uint32_t phaseIncrement, uint32_t dcw, int32_t amplitude, int32_t amplitudeIncrement,
                   bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	const TwoSegmentWarp warp = TwoSegmentWarp::make(dcw);
	int32_t amp = amplitude;
	uint32_t ph = phase;
	for (int32_t i = 0; i < numSamples; ++i) {
		ph += phaseIncrement;
		uint32_t warped = warp.apply(ph);
		int32_t value = (ph < warp.t) ? 0 : getSine(warped);
		amp += amplitudeIncrement;
		writeSample(bufferStart + i, value, amp, applyAmplitude);
	}
}

// ─── CZ-Sine-Pulse ───
// Half a sine cycle stretched to fit the DCW-defined region; the remainder of the master cycle
// outputs zero. Gives a "pulsed sine" with adjustable duty.
void renderCzSinePulse(uint32_t phase, uint32_t phaseIncrement, uint32_t dcw, int32_t amplitude,
                       int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	// Active region length in Q32; shrinks as DCW rises.
	uint32_t activeLen = 0x80000000u - (dcw >> 1);
	if (activeLen < 0x10000u) {
		activeLen = 0x10000u;
	}
	// High-precision scaling factor in Q48/activeLen. Used with `>> 16` per sample so the
	// effective ratio is `2^32 / activeLen` with 16 extra bits of fractional precision —
	// otherwise the truncated 32/activeLen division produces audible "pitch step" jumps when
	// activeLen crosses 2^32/N boundaries (most noticeably the 2→3 step at activeLen≈0x55555555,
	// which lands right around PHASE_WIDTH=33 on the UI).
	const uint64_t kActive = ((uint64_t)1 << 48) / (uint64_t)activeLen;

	int32_t amp = amplitude;
	uint32_t ph = phase;
	for (int32_t i = 0; i < numSamples; ++i) {
		ph += phaseIncrement;
		int32_t value;
		if (ph < activeLen) {
			// Stretch ph ∈ [0, activeLen) → [0, 2^32) for a full sine cycle.
			uint32_t scaled = (uint32_t)(((uint64_t)ph * kActive) >> 16);
			// Take only the half that's positive (first half-cycle of sine).
			if (scaled < 0x80000000u) {
				value = getSine(scaled << 1);
			}
			else {
				value = 0;
			}
		}
		else {
			value = 0;
		}
		amp += amplitudeIncrement;
		writeSample(bufferStart + i, value, amp, applyAmplitude);
	}
}

// ─── Master/slave reso shapes ───
//
// The master phase advances at phaseIncrement (sample's pitch). The slave runs at
// phaseIncrement * resoRatio, where resoRatio scales from ~1 to ~16 with DCW. On each
// master wrap the slave's contribution is windowed by a per-shape envelope (falling ramp,
// triangle, or trapezoid) — that windowing is what makes the result sound like a
// resonant-filter sweep when DCW is modulated.
//
// V1 implementation: no PolyBLEP correction at the value discontinuity that happens when
// the slave snaps to 0 at master-wrap. Audible aliasing at high pitch + high reso is left
// as character for now. The slave phase is recomputed from the master phase each sample
// rather than independently accumulated, so a master cycle always begins with slave=0
// (preserves the per-master-cycle "ring" structure).

[[gnu::always_inline]] inline uint32_t resoRatioForDcw(uint32_t dcw) {
	// DCW ∈ [0, 2^31] → ratio in [1.0, 17.0) approximately.
	// Linear-ish mapping is fine; the CZ original used a non-linear taper but linear is
	// musically expressive enough for v1.
	return 1u + (uint32_t)((uint64_t)dcw * 16u >> 31);
}

[[gnu::always_inline]] inline int32_t windowSaw(uint32_t masterPhase) {
	// Falling-ramp window 1.0 → 0.0 over the master cycle, scaled to Q31.
	return (int32_t)(0x7FFFFFFFu - (masterPhase >> 1));
}

[[gnu::always_inline]] inline int32_t windowTri(uint32_t masterPhase) {
	// Triangle window: 0 at the edges (masterPhase=0 and 2^32), Q31_MAX at the midpoint (2^31).
	// Done in uint32 to avoid the -INT_MIN UB the previous implementation hit at masterPhase=0.
	uint32_t dist = (masterPhase < 0x80000000u) ? (0x80000000u - masterPhase) : (masterPhase - 0x80000000u);
	// dist ∈ [0, 2^31]. (1 << 31) - 1 - dist clamps to [-1, 2^31-1]; the single sample of -1 at
	// masterPhase=0 is acoustically inert.
	return (int32_t)((1u << 31) - 1u - dist);
}

[[gnu::always_inline]] inline int32_t windowTrap(uint32_t masterPhase) {
	// Trapezoidal window: flat top in the middle 50% of the cycle, ramps on edges.
	if (masterPhase < 0x40000000u) {
		// Rising ramp [0, 1/4) → [0, 1]
		return (int32_t)(masterPhase << 1);
	}
	if (masterPhase < 0xC0000000u) {
		// Flat top
		return 0x7FFFFFFF;
	}
	// Falling ramp [3/4, 1) → [1, 0]
	return (int32_t)((0xFFFFFFFFu - masterPhase) << 1);
}

template <int32_t (*Window)(uint32_t)>
void renderCzReso(uint32_t phase, uint32_t phaseIncrement, uint32_t dcw, int32_t amplitude, int32_t amplitudeIncrement,
                  bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	const uint32_t resoRatio = resoRatioForDcw(dcw);
	int32_t amp = amplitude;
	uint32_t ph = phase;
	for (int32_t i = 0; i < numSamples; ++i) {
		ph += phaseIncrement;
		// Slave phase derived from master so it resets exactly at master wrap.
		uint32_t slavePhase = ph * resoRatio;
		int32_t sineValue = getSine(slavePhase);
		int32_t windowValue = Window(ph);
		// Q31 * Q31 >> 31 = Q31
		int32_t value = (int32_t)(((int64_t)sineValue * windowValue) >> 31);
		amp += amplitudeIncrement;
		writeSample(bufferStart + i, value, amp, applyAmplitude);
	}
}

} // namespace

void renderPhaseDistortion(CzShape shape, uint32_t phase, uint32_t phaseIncrement, int32_t dcw, int32_t amplitude,
                           int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples) {
	AudioEngine::logAction("Osc:PD");

	const uint32_t dcwMag = dcwMagnitude(dcw);
	switch (shape) {
	case CzShape::SAW:
		renderCzSaw(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude, bufferStart,
		            numSamples);
		return;
	case CzShape::SQUARE:
		renderCzSquare(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude, bufferStart,
		               numSamples);
		return;
	case CzShape::PULSE:
		renderCzPulse(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude, bufferStart,
		              numSamples);
		return;
	case CzShape::SINE_PULSE:
		renderCzSinePulse(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude, bufferStart,
		                  numSamples);
		return;
	case CzShape::RESO_SAW:
		renderCzReso<windowSaw>(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude,
		                        bufferStart, numSamples);
		return;
	case CzShape::RESO_TRI:
		renderCzReso<windowTri>(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude,
		                        bufferStart, numSamples);
		return;
	case CzShape::RESO_TRAP:
		renderCzReso<windowTrap>(phase, phaseIncrement, dcwMag, amplitude, amplitudeIncrement, applyAmplitude,
		                         bufferStart, numSamples);
		return;
	}
}

} // namespace deluge::dsp
