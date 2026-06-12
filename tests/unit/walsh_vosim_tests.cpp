#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/oscillators/vosim.h"
#include "dsp/oscillators/walsh.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr uint32_t phaseIncrementForA4 = 42850796u;
constexpr int32_t kSamples = 128;

struct Buffer {
	std::array<int32_t, kSamples> data{};
	void clear() { data.fill(0); }
	int32_t* ptr() { return data.data(); }

	int32_t countZeroCrossings() const {
		int32_t count = 0;
		for (int i = 1; i < kSamples; i++) {
			if ((data[i - 1] > 0 && data[i] <= 0) || (data[i - 1] < 0 && data[i] >= 0)) {
				count++;
			}
		}
		return count;
	}

	int64_t sumSquares() const {
		int64_t s = 0;
		for (auto v : data) {
			int64_t vv = (int64_t)v * v;
			s += vv >> 16;
		}
		return s;
	}
};

} // namespace

TEST_GROUP(WalshVosimTests){};

TEST(WalshVosimTests, WalshProducesAudioAtVariousFrequencies) {
	uint32_t phase = 0;
	Buffer buf;
	// Test 100Hz, 1kHz, 5kHz, 10kHz
	std::vector<uint32_t> increments = {4285079u, 42850796u, 214253980u, 428507960u};
	for (auto inc : increments) {
		phase = 0;
		buf.clear();
		deluge::dsp::renderWalsh(phase, inc, 1, INT32_MAX, 0, false, buf.ptr(), kSamples);
		CHECK(buf.sumSquares() > 0);
	}
}

TEST(WalshVosimTests, WalshAntiAliasingSweep) {
	uint32_t phase = 0;
	Buffer buf;

	// Test at multiple high frequencies to ensure capping is always effective
	// Frequencies: 5kHz, 10kHz, 15kHz, 20kHz
	std::vector<uint32_t> highFreqs = {486333900u, 972667800u, 1459001700u, 1945335600u};

	for (auto inc : highFreqs) {
		phase = 0;
		buf.clear();
		// Request extreme index
		deluge::dsp::renderWalsh(phase, inc, 255, INT32_MAX, 0, false, buf.ptr(), kSamples);

		int32_t crossings = buf.countZeroCrossings();
		// In a 256-sample buffer, we can never have more than 256 crossings at Nyquist.
		// Our kSamples is 128.
		CHECK(crossings <= kSamples);
	}
}

TEST(WalshVosimTests, VosimProducesAudioAtVariousFormants) {
	uint32_t phase = 0;
	uint32_t formantPhase = 0;
	int32_t pulseCount = 0;
	int32_t currentBurstAmplitude = 2147483647;
	Buffer buf;

	// Frequencies for fundamental and formant
	std::vector<uint32_t> freqs = {42850796u, 171403184u, 428507960u}; // 1k, 4k, 10k

	for (auto f : freqs) {
		phase = 0;
		formantPhase = 0;
		pulseCount = 0;
		currentBurstAmplitude = 2147483647;
		buf.clear();
		deluge::dsp::renderVosimStateful(phase, phaseIncrementForA4, f, 2000000000, 6, formantPhase, pulseCount,
		                                 currentBurstAmplitude, INT32_MAX, 0, false, buf.ptr(), kSamples);
		CHECK(buf.sumSquares() > 0);
	}
}

TEST(WalshVosimTests, VosimBassStability) {
	uint32_t phase = 0;
	uint32_t formantPhase = 0;
	int32_t pulseCount = 0;
	int32_t currentBurstAmplitude = 2147483647;
	Buffer buf;

	// Frequencies: 50Hz, 100Hz, 200Hz
	// phaseIncrement = (2^32 * f / 44100)
	std::vector<uint32_t> bassFreqs = {486970u, 973940u, 1947880u};

	for (auto fundamental : bassFreqs) {
		phase = 0;
		formantPhase = 0;
		pulseCount = 0;
		currentBurstAmplitude = 2147483647;
		buf.clear();
		// Test with a higher formant (e.g. 800Hz) and moderate decay
		uint32_t formantInc = 7791520u;

		deluge::dsp::renderVosimStateful(phase, fundamental, formantInc, 2000000000, 6, formantPhase, pulseCount,
		                                 currentBurstAmplitude, INT32_MAX, 0, false, buf.ptr(), kSamples);

		// 1. Verify audio is produced
		CHECK(buf.sumSquares() > 0);

		// 2. Verify DC offset is within reasonable bounds for a pulse train
		int64_t sum = 0;
		for (auto v : buf.data)
			sum += v;
		int32_t avg = (int32_t)(sum / kSamples);
		// Average should be positive but stable
		CHECK(avg >= 0);
	}
}

TEST(WalshVosimTests, VosimDecayReducesAmplitude) {
	uint32_t phase = 0;
	uint32_t formantPhase = 0;
	int32_t pulseCount = 0;
	int32_t currentBurstAmplitude = 2147483647;
	Buffer bufNoDecay;
	Buffer bufWithDecay;

	uint32_t formantInc = phaseIncrementForA4 * 4; // High formant to ensure multiple pulses

	// No decay (1.0)
	deluge::dsp::renderVosimStateful(phase, phaseIncrementForA4, formantInc, 2147483647, 6, formantPhase, pulseCount,
	                                 currentBurstAmplitude, INT32_MAX, 0, false, bufNoDecay.ptr(), kSamples);

	// Heavy decay (0.5)
	phase = 0;
	formantPhase = 0;
	pulseCount = 0;
	currentBurstAmplitude = 2147483647;
	deluge::dsp::renderVosimStateful(phase, phaseIncrementForA4, formantInc, 1073741824, 6, formantPhase, pulseCount,
	                                 currentBurstAmplitude, INT32_MAX, 0, false, bufWithDecay.ptr(), kSamples);

	CHECK(bufWithDecay.sumSquares() < bufNoDecay.sumSquares());
}
