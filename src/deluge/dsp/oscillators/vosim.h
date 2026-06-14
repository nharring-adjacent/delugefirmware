#pragma once
#include <cstdint>

namespace deluge::dsp {

void renderVosimStateful(uint32_t& phase, uint32_t phaseIncrement, uint32_t formantIncrement, int32_t decay,
                         int32_t numPulses, uint32_t& formantPhase, int32_t& pulseCount, int32_t& currentBurstAmplitude,
                         int32_t amplitude, int32_t amplitudeIncrement, bool applyAmplitude, int32_t* outputBuffer,
                         int32_t numSamples);

} // namespace deluge::dsp
