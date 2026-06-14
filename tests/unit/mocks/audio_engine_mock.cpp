// Minimal stand-ins for AudioEngine globals that DSP code references at link time.
// The unit tests don't exercise CPU-degradation paths, so a constant zero suffices.

#include "processing/engines/audio_engine.h"
#include <cmath>
#include <cstdint>

namespace AudioEngine {
int32_t cpuDireness = 0;
uint32_t audioBlockSequence = 0;
std::array<InternalBus, kNumInternalBusses> internalBusses;
std::array<q31_t, 2 * SSI_TX_BUFFER_NUM_SAMPLES> soundVoiceMixMemory;
std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> trackRenderMemory;

// DSP files instrument hot paths with AudioEngine::logAction("..."), which expands to
// a call to this function. In firmware audio_engine.cpp owns the real implementation;
// here we provide an empty stub so the test binary links.
void logAudioAction(char const* /*string*/, char const* /*file*/, int /*line*/) {
}
} // namespace AudioEngine

// instantTan is normally backed by a 25-bit-indexed lookup table generated from tan(x).
// Tests don't need the table's exact accuracy — they just need a monotonic, smooth, non-NaN
// approximation. Compute via std::tan with a domain match (input is Q31 representing radians
// scaled so that 2^31 ≈ π/2 plus some headroom) — close enough for our filter coefficient sanity tests.
int32_t instantTan(int32_t input) {
	// Map the Q31 input to radians in roughly [0, π/2). On target the table covers about [0, 8] in
	// internal units; we mimic the magnitude here, clamping below π/2 to avoid blow-up.
	double rad = (double)input / (double)(1 << 28); // matches the "1 represented by 268435456" comment in filter.h
	if (rad < 0.0) {
		rad = 0.0;
	}
	if (rad > 1.55) { // just under π/2 ≈ 1.5708
		rad = 1.55;
	}
	double t = std::tan(rad);
	// Return in Q17, matching the on-target convention.
	double scaled = t * (double)(1 << 17);
	if (scaled > (double)INT32_MAX) {
		scaled = (double)INT32_MAX;
	}
	return (int32_t)scaled;
}
int32_t quickLog(uint32_t x) {
	return (int32_t)x;
}
