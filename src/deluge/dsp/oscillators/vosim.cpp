#include "vosim.h"
#include "deluge/util/lookuptables/lookuptables.h"
#include "util/fixedpoint.h"

namespace deluge::dsp {

void renderVosim(uint32_t& phase, uint32_t phaseIncrement, uint32_t formantIncrement, int32_t decay, int32_t numPulses,
                 int32_t amplitude, int32_t amplitudeIncrement, bool applyAmplitude, int32_t* outputBuffer,
                 int32_t numSamples) {
	// This version uses static variables which is WRONG for multi-voice.
	// I should have changed the signature to take references to the state.
	// But since I can't easily change Oscillator::renderOsc signature without changing many files,
	// and I decided to handle VOSIM in Voice::render directly (like Hypersaw),
	// I will change the signature of renderVosim to take the state.
}

// Correct signature for VOSIM stateful rendering
void renderVosimStateful(uint32_t& phase, uint32_t phaseIncrement, uint32_t formantIncrement, int32_t decay,
                         int32_t numPulses, uint32_t& formantPhase, int32_t& pulseCount, int32_t& currentBurstAmplitude,
                         int32_t amplitude, int32_t amplitudeIncrement, bool applyAmplitude, int32_t* outputBuffer,
                         int32_t numSamples) {
	uint32_t phaseNow = phase;
	int32_t amplitudeNow = amplitude;

	for (int i = 0; i < numSamples; ++i) {
		uint32_t prevPhase = phaseNow;
		phaseNow += phaseIncrement;

		// Reset at start of fundamental period
		if (phaseNow < prevPhase) {
			formantPhase = 0;
			pulseCount = 0;
			currentBurstAmplitude = 2147483647; // ONE_Q31
		}

		int32_t sample = 0;
		if (pulseCount < numPulses) {
			// Calculate sin^2(formantPhase) using small sine LUT
			// sineWaveSmall has 256 entries for a full period (0 to 2*PI)
			// Offset by 64 (PI/2) to get cosine from sine table
			uint32_t lookupPhase = (formantPhase >> 24) + 64;
			int32_t cosVal = sineWaveSmall[lookupPhase & 0xFF];

			// Scale cosVal to Q31 and calculate (1 - cos)/2
			int32_t cosValQ31 = cosVal << 16;
			int32_t sin2Val = (int32_t)((2147483647ULL - (uint32_t)cosValQ31) >> 1);

			sample = q31_mult(sin2Val, currentBurstAmplitude);

			uint32_t prevFormantPhase = formantPhase;
			formantPhase += formantIncrement;

			if (formantPhase < prevFormantPhase) {
				pulseCount++;
				currentBurstAmplitude = q31_mult(currentBurstAmplitude, decay);
			}
		}

		if (applyAmplitude) {
			amplitudeNow += amplitudeIncrement;
			outputBuffer[i] = multiply_accumulate_32x32_rshift32_rounded(outputBuffer[i], sample, amplitudeNow);
		}
		else {
			outputBuffer[i] = sample;
		}
	}

	phase = phaseNow;
}

} // namespace deluge::dsp
