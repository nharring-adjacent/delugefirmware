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

#include "definitions_cxx.hpp"
#include <cstdint>

namespace deluge::dsp {

// Casio CZ-101 / CZ-1 style linear phase-distortion oscillator. The master phase is run through
// a per-shape warp function (or, for the resonant shapes, used as a window over a faster slave
// oscillator) before being looked up in the bandlimited sine LUT.
//
// shape:           which CZ waveform variant (see CzShape).
// phase:           Q32 master phase accumulator value at the start of this render block.
// phaseIncrement:  Q32 phase delta per sample.
// dcw:             Digitally-Controlled-Waveform amount, taken from LOCAL_OSC_*_PHASE_WIDTH.
//                  Bipolar Q31; magnitude is used as the warp depth.
// amplitude / amplitudeIncrement: standard Q31 envelope ramp.
// applyAmplitude:  true = scale and accumulate into *bufferStart; false = overwrite at unit gain.
//
// Aliasing strategy (v1): the bandlimited sine LUT keeps moderate DCW values clean. Extreme DCW
// at very high pitch will produce some aliasing — accepted as character for now. PolyBLEP /
// PolyBLAMP correction for the wrap-point discontinuities is left as a follow-up; the inner
// loop is structured to make it a drop-in change.
void renderPhaseDistortion(CzShape shape, uint32_t phase, uint32_t phaseIncrement, int32_t dcw, int32_t amplitude,
                           int32_t amplitudeIncrement, bool applyAmplitude, int32_t* bufferStart, int32_t numSamples);

} // namespace deluge::dsp
