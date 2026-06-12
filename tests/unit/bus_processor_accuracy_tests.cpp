#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/filter/comb.h"
#include "dsp/filter/freq_shifter.h"
#include "dsp/filter/svf.h"
#include "dsp/filter/vocoder.h"
#include "processing/engines/audio_engine.h"
#include <cmath>
#include <vector>

namespace {

constexpr int kSamples = 4096; // More samples for better freq resolution
constexpr float kSampleRateVal = 44100.0f;

struct Buffer {
	std::array<int32_t, kSamples> data{};
	void clear() { data.fill(0); }
	int32_t* ptr() { return data.data(); }

	int64_t sumSquares() const {
		int64_t s = 0;
		for (auto v : data) {
			int64_t vv = (int64_t)v * v;
			s += vv >> 16;
		}
		return s;
	}
};

// Simple energy detector at a specific frequency using quadrature cross-correlation
float detectEnergyAt(const int32_t* signal, int numSamples, float freqHz) {
	double sumI = 0;
	double sumQ = 0;
	for (int i = 0; i < numSamples; i++) {
		double phase = 2.0 * M_PI * freqHz * i / kSampleRateVal;
		double s = (double)signal[i] / (double)INT32_MAX;
		sumI += s * std::cos(phase);
		sumQ += s * std::sin(phase);
	}
	return (float)(sumI * sumI + sumQ * sumQ);
}

} // namespace

TEST_GROUP(BusProcessorAccuracyTests){};

TEST(BusProcessorAccuracyTests, FreqShifterIsFrequencyAccurateSweep) {
	deluge::dsp::filter::FreqShifterFilter f{};
	Buffer buf;

	// Pairs of {InputFreq, ShiftFreq}
	struct Case {
		float in;
		float shift;
	};
	std::vector<Case> cases = {
	    {100.0f, 50.0f},    // Low freq, low shift
	    {1000.0f, 500.0f},  // Mid freq, mid shift
	    {2000.0f, 1000.0f}, // Mid-high freq, high shift
	};

	for (auto c : cases) {
		f.reset(false);
		f.dryFade = 0;
		f.wetLevel = ONE_Q31;
		for (int i = 0; i < kSamples; i++) {
			buf.data[i] = (int32_t)(std::sin(2.0f * M_PI * c.in * i / kSampleRateVal) * (INT32_MAX / 8));
		}

		// shiftHz = 5000 * (fNorm)^2
		q31_t freqParam = (q31_t)(std::sqrt(c.shift / 5000.0f) * (float)ONE_Q31);
		f.configure(freqParam, 0, FilterMode::FREQ_SHIFTER, ONE_Q31, ONE_Q31); // UP

		f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

		float expectedFreq = c.in + c.shift;
		float energyExpected = detectEnergyAt(buf.data.data(), kSamples, expectedFreq);
		float energyIn = detectEnergyAt(buf.data.data(), kSamples, c.in);

		CHECK(energyExpected > energyIn * 5.0f);
	}
}

TEST(BusProcessorAccuracyTests, CombFilterResonatorTuningSweep) {
	deluge::dsp::filter::CombFilter f{};
	Buffer buf;

	// Target frequencies: 100Hz, 440Hz, 2000Hz
	std::vector<float> targets = {100.0f, 440.0f, 2000.0f};

	for (float target : targets) {
		f.reset(false);
		f.dryFade = 0;
		f.wetLevel = ONE_Q31;
		float fNorm = std::log10(target / 20.0f) / 3.0f;
		q31_t freqParam = (q31_t)(fNorm * (float)ONE_Q31);

		f.configure(freqParam, ONE_Q31, FilterMode::RESONATOR, 0, ONE_Q31);

		buf.clear();
		buf.data[0] = INT32_MAX / 16;
		f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

		float energyTarget = detectEnergyAt(buf.data.data(), kSamples, target);
		float energyOff = detectEnergyAt(buf.data.data(), kSamples, target * 0.75f);

		CHECK(energyTarget > energyOff * 1.5f);
	}
}

TEST(BusProcessorAccuracyTests, VocoderBandAlignment) {
	deluge::dsp::filter::VocoderFilter f{};
	f.reset(false);
	f.dryFade = 0;
	f.wetLevel = ONE_Q31;

	// Mock modulator bus: 1000Hz sine in Bus 0
	AudioEngine::audioBlockSequence = 1;
	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		int32_t val = (int32_t)(std::sin(2.0f * M_PI * 1000.0f * i / kSampleRateVal) * (INT32_MAX / 2));
		// Bus slots are stereo
		for (int s = 0; s < 4; s++) {
			AudioEngine::internalBusses[0].slots[s][i] = {val, val};
		}
	}

	// Configure vocoder with linear warp (0.5 morph) and 1000Hz anchor
	float fNorm = std::log10(1000.0f / 20.0f) / 3.0f;
	f.configure((q31_t)(fNorm * (float)ONE_Q31), 536870911, FilterMode::VOCODER, ONE_Q31 / 2, ONE_Q31, 0, 0);

	// Carrier: White-ish noise
	Buffer buf;
	uint32_t seed = 0xDEADBEEFu;
	for (auto& v : buf.data) {
		seed = seed * 1664525u + 1013904223u;
		v = (int32_t)seed / 8;
	}

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	// Output should have a peak around 1000Hz because of the modulator
	float energy1000 = detectEnergyAt(buf.data.data(), kSamples, 1000.0f);
	float energy4000 = detectEnergyAt(buf.data.data(), kSamples, 4000.0f);

	CHECK(energy1000 > energy4000 * 2.0f);
}
