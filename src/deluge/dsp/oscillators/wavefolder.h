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

// West-Coast-style wavefolder oscillator.
// Reads a bandlimited sine for the input, scales by (1 + fold) and biases by dcOffset, then triangle-folds
// the result back into [-1, 1]. Asymmetric folding (nonzero dcOffset) introduces even harmonics.
//
// phase / phaseIncrement: Q32 phase accumulator and per-sample increment.
// fold:                   Q31 unsigned amount in [0, 2^31]. 0 = pure sine, max = many folds.
// dcOffset:               Q31 signed bias added to the sine before folding.
// amplitude / amplitudeIncrement: Q31 amplitude with per-sample linear interpolation.
// applyAmplitude:         true = scale by amplitude and add to *bufferStart; false = overwrite at unit gain.
void renderWavefolder(uint32_t phase, uint32_t phaseIncrement, int32_t fold, int32_t dcOffset, int32_t amplitude,
                      int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples);

} // namespace deluge::dsp
