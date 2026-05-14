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

} // namespace deluge::dsp
