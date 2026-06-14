#include "walsh.h"
#include "util/fixedpoint.h"

namespace deluge::dsp {

static inline int32_t getWalsh(uint32_t paleyMask, uint32_t phase) {
	// Sequency-ordered Walsh function using bit manipulation
	// The parity of the number of set bits in (paleyMask & phase) determines the value
	int res = __builtin_popcount(paleyMask & phase) & 1;
	return res ? -2147483647 : 2147483647;
}

void renderWalsh(uint32_t& phase, uint32_t phaseIncrement, int32_t index, int32_t amplitude, int32_t amplitudeIncrement,
                 bool applyAmplitude, int32_t* outputBuffer, int32_t numSamples) {
	uint32_t phaseNow = phase;
	int32_t amplitudeNow = amplitude;
	int n = index & 0xFF;

	// Anti-aliasing: Cap n based on frequency to keep the highest sequency component below Nyquist.
	// phaseIncrement is (2^32 * f / fs). Nyquist is fs/2.
	// We want n * f < fs/2  =>  n * (phaseIncrement / 2^32) < 1/2
	// => n < 2^31 / phaseIncrement
	if (phaseIncrement > 0) {
		int maxN = 2147483647u / phaseIncrement;
		if (n > maxN) {
			n = maxN;
		}
	}
	if (n < 1)
		n = 1; // Always allow fundamental

	// Convert n to Gray code to get Paley index, then reverse bits to align with phase bits
	uint32_t paleyIndex = n ^ (n >> 1);
	uint32_t paleyMask;
#ifdef __arm__
	asm("rbit %0, %1" : "=r"(paleyMask) : "r"(paleyIndex));
#else
	// Fallback for unit tests on host
	paleyMask = 0;
	for (int i = 0; i < 32; i++) {
		if (paleyIndex & (1u << i)) {
			paleyMask |= (1u << (31 - i));
		}
	}
#endif

	for (int i = 0; i < numSamples; ++i) {
		phaseNow += phaseIncrement;
		int32_t sample = getWalsh(paleyMask, phaseNow);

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
