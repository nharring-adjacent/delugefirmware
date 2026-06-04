#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "model/output.h"
#include "processing/engines/audio_engine.h"

TEST_GROUP(BusRoutingTests){void setup(){AudioEngine::audioBlockSequence = 0;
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

// Mock implementation of Output to test destination logic
class MockOutput : public Output {
public:
	MockOutput() : Output(OutputType::AUDIO) {}
	void renderOutput(ModelStack* modelStack, std::span<StereoSample> targetBuffer, int32_t* reverbBuffer,
	                  int32_t reverbAmountAdjust, int32_t sideChainHitPending, bool shouldLimitDelayFeedback,
	                  bool isClipActive) override {
		// Fill with dummy data
		for (auto& sample : targetBuffer) {
			sample = {1000, 2000};
		}
	}
	char const* getXMLTag() override { return "mock"; }
	void setupWithoutActiveClip(ModelStack* modelStack) override {}
	bool setActiveClip(ModelStackWithTimelineCounter* modelStack,
	                   PgmChangeSend maySendMIDIPGMs = PgmChangeSend::ONCE) override {
		return true;
	}
	bool matchesPreset(OutputType otherType, int32_t channel, int32_t channelSuffix, char const* otherName,
	                   char const* dirPath) override {
		return false;
	}
	ModelStackWithAutoParam* getModelStackWithParam(ModelStackWithTimelineCounter* modelStack, Clip* clip,
	                                                int32_t paramID, deluge::modulation::params::Kind paramKind,
	                                                bool affectEntire, bool useMenuStack) override {
		return nullptr;
	}
	Clip* createNewClipForArrangementRecording(ModelStack* modelStack) override { return nullptr; }
};

TEST(BusRoutingTests, output_destination_bitmask) {
	MockOutput output;

	// Default should be MASTER
	CHECK_EQUAL(Output::MASTER, output.destinations);

	// Set to BUS_A
	output.destinations = Output::BUS_A;
	CHECK(output.destinations & Output::BUS_A);
	CHECK(!(output.destinations & Output::MASTER));

	// Multi-routing
	output.destinations = Output::MASTER | Output::BUS_B;
	CHECK(output.destinations & Output::MASTER);
	CHECK(output.destinations & Output::BUS_B);
	CHECK(!(output.destinations & Output::BUS_A));
}

TEST(BusRoutingTests, sequence_indexing) {
	// Start at 0
	AudioEngine::audioBlockSequence = 0;

	// First block increment (like at start of renderAudio)
	AudioEngine::audioBlockSequence++;
	uint32_t currentSlot = AudioEngine::audioBlockSequence & 3;
	uint32_t previousSlot = (AudioEngine::audioBlockSequence - 1) & 3;

	CHECK_EQUAL(1, currentSlot);
	CHECK_EQUAL(0, previousSlot);

	// After 4 blocks, it should wrap correctly
	AudioEngine::audioBlockSequence = 3;
	AudioEngine::audioBlockSequence++;
	currentSlot = AudioEngine::audioBlockSequence & 3;
	previousSlot = (AudioEngine::audioBlockSequence - 1) & 3;

	CHECK_EQUAL(0, currentSlot);
	CHECK_EQUAL(3, previousSlot);
}

TEST(BusRoutingTests, bus_oscillator_reading) {
	// Setup a bus with some data in the "previous" slot
	uint32_t currentSequence = 5;
	AudioEngine::audioBlockSequence = currentSequence;
	uint32_t previousSlot = (currentSequence - 1) & 3;

	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		AudioEngine::internalBusses[0].slots[previousSlot][i] = {(int32_t)i, (int32_t)-i};
	}

	// Simulate the logic in Voice::renderBasicSource
	int32_t busIndex = 0; // BUS_A
	uint32_t readSlot = (AudioEngine::audioBlockSequence - 1) & 3;
	const auto& busBuffer = AudioEngine::internalBusses[busIndex].slots[readSlot];

	std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> targetBuffer{};

	// Simplified copy logic from voice.cpp
	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		const StereoSample& sample = busBuffer[i];
		targetBuffer[i] = sample;
	}

	CHECK_EQUAL(10, targetBuffer[10].l);
	CHECK_EQUAL(-10, targetBuffer[10].r);
}
