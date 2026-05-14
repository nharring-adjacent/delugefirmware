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

// 7-saw Access-Virus / JP-8000-style "hypersaw" detune stack.
//
// phases[]:        in/out array of 7 Q32 phase accumulators (one per detuned saw).
//                  Index 3 is the centre saw; 0..2 are -3..-1 detunes; 4..6 are +1..+3.
// phaseIncrement:  Q32 centre-pitch phase delta per sample.
// spread:          Q31 unsigned [0, 2^31] detune amount. 0 = all saws unison, max ~2.5% spread.
// mix:             Q31 unsigned [0, 2^31] crossfade. 0 = only centre saw, max = equal mix of all 7.
// amplitude/amplitudeIncrement: standard Q31 envelope ramp.
// applyAmplitude:  true = scale and accumulate into *bufferStart; false = overwrite at unit gain.
//
// Uses a degraded 3-saw "core" mode (saws -3, 0, +3 at compensated gain) when
// AudioEngine::cpuDireness is high, avoiding pop-inducing per-block saw-count changes.
void renderHypersaw(uint32_t phaseIncrement, int32_t spread, int32_t mix, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples);

} // namespace deluge::dsp
