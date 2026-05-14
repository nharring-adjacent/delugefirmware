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

// "Normal" 7-saw supersaw: a fixed, always-on detune stack with a separate stereo-spread control.
// Contrast with renderHypersaw, whose two knobs are detune-amount and a centre/sides crossfade.
//
// All 7 saws always sound at equal level. The two params instead shape *where* the saws sit:
//
// phases[]:        in/out array of 7 Q32 phase accumulators. Index 3 is the centre saw;
//                  0..2 are the -3..-1 steps, 4..6 are the +1..+3 steps.
// phaseIncrement:  Q32 centre-pitch phase delta per sample.
// detune:          unsigned [0, ~2^30] param. Scales the per-step detune from 3 cents (min) to
//                  ~20 cents (max) — at max the whole stack spans ~1.2 semitones (±60 cents).
// stereoSpread:    unsigned [0, ~2^30] param. 0 = all saws mono/centred; max = the three side
//                  saws on each channel placed equidistant across that side of the field.
//                  Ignored when stereo == false (no field to spread into).
// amplitude/amplitudeIncrement: standard Q31 envelope ramp.
// applyAmplitude:  true = scale by the ramp and accumulate into *bufferStart; false = overwrite
//                  at unit gain (for tests / fixed-amplitude callers).
// stereo:          true = bufferStart is interleaved L/R, 2*numSamples long; false = mono,
//                  numSamples long.
void renderSupersaw(uint32_t phaseIncrement, int32_t detune, int32_t stereoSpread, uint32_t* phases, int32_t amplitude,
                    int32_t amplitudeIncrement, bool applyAmplitude, bool stereo, int32_t* bufferStart,
                    int32_t numSamples);

} // namespace deluge::dsp
