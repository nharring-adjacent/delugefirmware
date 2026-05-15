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

#pragma once

#include <cstdint>

namespace deluge::dsp {

// Single-sided PolyBLEP / PolyBLAMP residuals for use in phase-accumulator oscillator loops.
//
// Convention:
//   `phaseAfterDisc`  Q32 distance past the discontinuity to the *current* sample. For a master
//                     wrap at phase=0, this is simply the wrapped `ph` itself; for an internal
//                     boundary at `b`, it is `ph - b`.
//   `phaseIncrement`  Q32 phase advance per sample.
//   `invPhaseIncrement` precomputed `1.0f / (float)phaseIncrement`. Hoisted by the caller so the
//                     hot loop stays free of float division (slow on Cortex-A).
//
// Only the *post-disc* sample is corrected. The standard 2-point form would also fix up the
// sample *before* the discontinuity, but that requires reaching back into the output buffer (and
// undoing the amplitude scaling already applied) — substantial inner-loop overhead for an
// asymmetric improvement. Single-sided cuts ~half the aliasing energy at a fraction of the cost.

// PolyBLEP — corrects a *value* step (size = post − pre, in output-value units).
// Returns the residual to ADD to the naive sample.
[[gnu::always_inline]] inline float polyBlepPost(uint32_t phaseAfterDisc, uint32_t phaseIncrement,
                                                 float invPhaseIncrement, float valueStep) {
	if (phaseAfterDisc >= phaseIncrement) {
		return 0.0f;
	}
	const float tau = (float)phaseAfterDisc * invPhaseIncrement;
	const float oneMinusTau = 1.0f - tau;
	// −valueStep · (1 − τ)²  — pulls a positive step DOWN toward the bandlimited midpoint, and
	// lifts a negative step UP, matching the asymmetric saw-wrap form in band_limited_saw.h.
	return -valueStep * oneMinusTau * oneMinusTau;
}

// PolyBLAMP — corrects a *slope* step (size = post − pre, in output-value per sample).
// Returns the residual to ADD to the naive sample.
//
// The linear-slope kink model assumes the two slopes meeting at the disc are themselves locally
// linear. For curved waves (sine warps, etc.) that's only approximately true; when the implied
// slope step exceeds what the wave's value range can actually accommodate in one sample, the
// formula overshoots. We cap the *effective* slope step at ±2·Q31 — the largest delta any
// Q31-bounded wave can produce sample-to-sample — to prevent the correction from blowing the
// signal past full scale at extreme DCW + high pitch (where the warp tries to traverse most of
// a sine cycle in a single sample and the slope-kink model breaks down regardless).
[[gnu::always_inline]] inline float polyBlampPost(uint32_t phaseAfterDisc, uint32_t phaseIncrement,
                                                  float invPhaseIncrement, float slopeStepPerSample) {
	if (phaseAfterDisc >= phaseIncrement) {
		return 0.0f;
	}
	constexpr float kSlopeCap = 4.0f * 2147483648.0f; // 4·Q31; residual after /6 stays under Q31
	if (slopeStepPerSample > kSlopeCap) {
		slopeStepPerSample = kSlopeCap;
	}
	else if (slopeStepPerSample < -kSlopeCap) {
		slopeStepPerSample = -kSlopeCap;
	}
	const float tau = (float)phaseAfterDisc * invPhaseIncrement;
	const float oneMinusTau = 1.0f - tau;
	// slopeStep · (1 − τ)³ / 6  — rounds the corner by lifting (or dropping) the sample
	// nearest the kink. Derived by integrating the unit-step PolyBLEP kernel.
	return slopeStepPerSample * oneMinusTau * oneMinusTau * oneMinusTau * (1.0f / 6.0f);
}

// Saturate after adding a PolyBLEP/BLAMP residual to a Q31-range value. The capped-residual
// helpers above keep the magnitude < Q31, so the sum can still exceed int32 by up to one Q31
// on either side — saturate symmetrically (matches the convention in band_limited_saw.h's
// satToQ31, which avoids emitting INT32_MIN downstream).
[[gnu::always_inline]] inline int32_t satQ31AfterAdd(int32_t base, float residual) {
	const int64_t sum = (int64_t)base + (int64_t)residual;
	if (sum > 2147483647) {
		return 2147483647;
	}
	if (sum < -2147483647) {
		return -2147483647;
	}
	return (int32_t)sum;
}

// |d getSine(phase) / d phase| evaluated at sine zero crossings (phase = 0, 2^31, 2^32).
// = Q31_scale · 2π / 2^32 ≈ π. Used by oscillators that compose a phase warp with getSine to
// translate a Δ(d warped / d phase) into a Δ(output slope per phase unit).
constexpr float kGetSineSlopeAtZero = 3.14159265358979f;

} // namespace deluge::dsp
