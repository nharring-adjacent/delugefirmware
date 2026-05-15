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

#ifdef __ARM_NEON
// Pull intrinsics directly: the arm_neon_shim.h header only declares NEON *types* under clang
// (a deliberate choice to keep clangd's lint pass fast); the function intrinsics live in the
// toolchain's own arm_neon.h on every target that defines __ARM_NEON.
#include <arm_neon.h>
#endif

namespace deluge::dsp {

// PolyBLEP band-limited sawtooth, shared by the 7-saw stack oscillators (hypersaw, supersaw).
//
// A naive saw (`(int32_t)phase`) aliases badly: every harmonic above Nyquist folds back into the
// band as inharmonic noise. With seven *detuned* saws each folding a different alias set, that
// noise decorrelates into a dense buzzy haze that worsens as detune widens. PolyBLEP fixes this by
// rounding the per-cycle step discontinuity with a 2-sample polynomial correction.
//
// phase / increment are Q32; returns the band-limited saw as a Q27 signed sample (~±2^27 — the
// scale both saw-stack oscillators sum at). float math (~a handful of ops, the division only near
// the discontinuity) — consistent with the other "character" oscillators.
//
// Header-inline on purpose: hypersaw.cpp and supersaw.cpp land in the same unity build, so a
// single inline definition avoids an ODR clash between two translation-unit-local copies.
//
[[gnu::always_inline]] inline int32_t bandLimitedSawQ27(uint32_t phase, uint32_t increment) {
	constexpr float kToUnit = 1.0f / 4294967296.0f; // 2^-32

	const float t = (float)phase * kToUnit; // [0, 1)
	const float dt = (float)increment * kToUnit;

	float saw = 2.0f * t - 1.0f; // naive ramp

	// PolyBLEP residual around the wrap: the step lives between t≈1 (end of cycle) and t≈0.
	if (t < dt) {
		const float x = t / dt;
		saw -= x + x - x * x - 1.0f;
	}
	else if (t > 1.0f - dt) {
		const float x = (t - 1.0f) / dt;
		saw -= x * x + x + x + 1.0f;
	}

	return (int32_t)(saw * (float)(1 << 27));
}

#ifdef __ARM_NEON

// 4-wide NEON form of `bandLimitedSawQ27`. Same math, four saws at a time.
//
// Compiles on AArch64 host (where the unit tests run on Apple Silicon) and on Cortex-A9
// (firmware target, -mfpu=neon). Cortex-A9 has no native f32 divide, so we use vrecpe + one
// Newton-Raphson refinement (~16 bits — well past audible precision for the saw kernel).
//
// `bslq` mask-selects fold the two PolyBLEP branches into a single straight-line path: at most
// one of the regions can be active per lane (their predicates are mutually exclusive for dt<0.5,
// which is true for any reasonable musical pitch).
[[gnu::always_inline]] inline int32x4_t bandLimitedSawQ27x4(uint32x4_t phase, uint32x4_t increment) {
	constexpr float kToUnit = 1.0f / 4294967296.0f;
	const float32x4_t kZero = vdupq_n_f32(0.0f);
	const float32x4_t kOne = vdupq_n_f32(1.0f);

	const float32x4_t t = vmulq_n_f32(vcvtq_f32_u32(phase), kToUnit);
	const float32x4_t dt = vmulq_n_f32(vcvtq_f32_u32(increment), kToUnit);

	// 1 / dt via one Newton-Raphson step. vrecpsq computes (2 − dt·x); multiplying the current
	// estimate by it doubles the precision per iteration.
	float32x4_t invDt = vrecpeq_f32(dt);
	invDt = vmulq_f32(vrecpsq_f32(dt, invDt), invDt);

	// Naive ramp: 2t − 1. Equivalent to t+t−1 and avoids loading a vector-broadcast scalar 2.
	float32x4_t saw = vsubq_f32(vaddq_f32(t, t), kOne);

	// Region A (just past wrap, t<dt): residual = 2x − x² − 1 where x = t·invDt
	const uint32x4_t maskA = vcltq_f32(t, dt);
	const float32x4_t xA = vmulq_f32(t, invDt);
	const float32x4_t residualA = vsubq_f32(vsubq_f32(vaddq_f32(xA, xA), vmulq_f32(xA, xA)), kOne);

	// Region B (just before wrap, t>1−dt): residual = x² + 2x + 1 where x = (t−1)·invDt
	const uint32x4_t maskB = vcgtq_f32(t, vsubq_f32(kOne, dt));
	const float32x4_t xB = vmulq_f32(vsubq_f32(t, kOne), invDt);
	const float32x4_t residualB = vaddq_f32(vaddq_f32(vmulq_f32(xB, xB), vaddq_f32(xB, xB)), kOne);

	// Select residual: A where maskA, B where maskB, 0 otherwise. (maskA & maskB ≡ 0 for dt < 0.5.)
	float32x4_t residual = vbslq_f32(maskA, residualA, kZero);
	residual = vbslq_f32(maskB, residualB, residual);
	saw = vsubq_f32(saw, residual);

	// Q27 scale + float→int truncation (matches the scalar form's `(int32_t)(saw * 2^27)`).
	return vcvtq_s32_f32(vmulq_n_f32(saw, (float)(1 << 27)));
}

#endif // __ARM_NEON

} // namespace deluge::dsp
