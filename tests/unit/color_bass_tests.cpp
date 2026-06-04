#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/filter/lpladder.h"
#include "dsp/filter/prism.h"
#include "processing/engines/audio_engine.h"

TEST_GROUP(ColorBassTests){void setup(){AudioEngine::audioBlockSequence = 1;
for (int i = 0; i < AudioEngine::kNumInternalBusses; i++) {
	for (int s = 0; s < 4; s++) {
		for (int j = 0; j < SSI_TX_BUFFER_NUM_SAMPLES; j++) {
			AudioEngine::internalBusses[i].slots[s][j] = {0, 0};
		}
	}
}
}
}
;

TEST(ColorBassTests, AudioRateFilterModulation) {
	deluge::dsp::filter::LpLadderFilter f{};
	f.reset(false);

	// Setup modulator bus with a large amplitude sine
	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		// ~0.5 amplitude
		int32_t val = (i % 2 == 0) ? (1 << 28) : -(1 << 28);
		AudioEngine::internalBusses[0].slots[0][i] = {val, val};
	}

	// Configure with Bus 0 as audio-rate modulator
	// Base freq at 50% (~1kHz)
	f.configure(ONE_Q31 / 2, ONE_Q31 / 2, FilterMode::TRANSISTOR_24DB, 0, ONE_Q31, 0, -1, 0, 0, ONE_Q31 / 2);

	std::array<int32_t, 256> buf;
	for (auto& v : buf)
		v = 1000000;

	f.filterMono(buf.data(), buf.data() + 256, 1);

	// Verify that the output is not constant (meaning modulation is happening)
	bool allSame = true;
	for (int i = 1; i < 256; i++) {
		if (buf[i] != buf[0]) {
			allSame = false;
			break;
		}
	}
	CHECK(!allSame);
}

TEST(ColorBassTests, HarmonicPrismProducesOutput) {
	deluge::dsp::filter::PrismFilter f{};
	f.reset(false);
	// Tuning to A440 (~100 samples period)
	uint32_t pitch = 440ull * 4294967296ull / 44100;
	f.configure(ONE_Q31 / 2, ONE_Q31 / 2, FilterMode::PRISM, ONE_Q31 / 2, ONE_Q31, pitch);

	std::array<int32_t, 256> buf;
	for (auto& v : buf)
		v = 0;
	buf[0] = 1000000; // Impulse

	f.filterMono(buf.data(), buf.data() + 256, 1);

	CHECK(buf[0] != 0);
	int64_t tailEnergy = 0;
	for (int i = 1; i < 256; i++) {
		tailEnergy += (int64_t)buf[i] * buf[i];
	}
	// Prism should create a tail from the impulse
	CHECK(tailEnergy > 0);
}
