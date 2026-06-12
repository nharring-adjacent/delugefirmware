#pragma once
#include <cstdint>

namespace deluge::dsp {

void renderWalsh(uint32_t& phase, uint32_t phaseIncrement, int32_t index, int32_t amplitude, int32_t amplitudeIncrement,
                 bool applyAmplitude, int32_t* outputBuffer, int32_t numSamples);

} // namespace deluge::dsp
