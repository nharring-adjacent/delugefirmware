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

// 9-saw Virus-inspired "hypersaw" detune stack.
//
// phases[]:        in/out array of 9 Q32 phase accumulators (one per detuned saw).
//                  Index 4 is the centre saw; 0..3 are -4..-1 detunes; 5..8 are +1..+4.
// phaseIncrement:  Q32 centre-pitch phase delta per sample.
// spread:          Q31 unsigned detune amount. 0 = all saws unison, max opens the 4 side pairs.
// mix:             Q31 unsigned side density. 0 = only centre saw; max = all 9 saws with centre retained.
// amplitude/amplitudeIncrement: standard Q31 envelope ramp.
// applyAmplitude:  true = scale and accumulate into *bufferStart; false = overwrite at unit gain.
//
// Uses a degraded 3-saw "core" mode (one side pair plus centre at compensated gain) when
// AudioEngine::cpuDireness is high, avoiding pop-inducing per-block saw-count changes.
void renderHypersaw(uint32_t phaseIncrement, int32_t spread, int32_t mix, int32_t drift, uint32_t* phases,
                    uint32_t* driftPhases, int32_t amplitude, int32_t amplitudeIncrement, bool applyAmplitude,
                    int32_t* bufferStart, int32_t numSamples);

} // namespace deluge::dsp
