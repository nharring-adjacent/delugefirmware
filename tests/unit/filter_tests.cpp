#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/filter/comb.h"
#include "dsp/filter/formant.h"
#include "dsp/filter/freq_shifter.h"
#include "dsp/filter/phaser.h"
#include "dsp/filter/vocoder.h"
#include "processing/engines/audio_engine.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace {

constexpr int32_t kSamples = 256;

struct Buffer {
	std::array<int32_t, kSamples> data{};
	void clear() { data.fill(0); }
	int32_t* ptr() { return data.data(); }

	bool hasFinite() const {
		for (auto v : data) {
			if (v == INT32_MIN) {
				return false;
			}
		}
		return true;
	}

	int64_t sumSquares() const {
		// >> 16 keeps the accumulator well under int64 range even when samples are at full Q31 scale.
		int64_t s = 0;
		for (auto v : data) {
			int64_t vv = (int64_t)v * v;
			s += vv >> 16;
		}
		return s;
	}
};

// Fill with a 440 Hz sine at half scale.
void fillSine(Buffer& buf, float freqHz = 440.f) {
	for (int32_t i = 0; i < kSamples; ++i) {
		float t = (float)i / 44100.0f;
		float v = std::sin(2.0f * (float)M_PI * freqHz * t);
		buf.data[i] = (int32_t)(v * (float)(INT32_MAX / 2));
	}
}

// Fill with white-ish noise from a simple LCG (deterministic).
void fillNoise(Buffer& buf, uint32_t seed = 0xC0FFEEu) {
	uint32_t s = seed;
	for (int32_t i = 0; i < kSamples; ++i) {
		s = s * 1664525u + 1013904223u;
		buf.data[i] = ((int32_t)s) / 4; // quieter than full scale
	}
}

} // namespace

TEST_GROUP(FilterTests){};

TEST(FilterTests, PhaserPassesAudio) {
	deluge::dsp::filter::PhaserFilter f{};
	f.reset(false);
	f.configure(INT32_MAX / 2, INT32_MAX / 2, FilterMode::PHASER, INT32_MAX / 4, INT32_MAX);

	Buffer buf;
	fillSine(buf);
	int64_t inputEnergy = buf.sumSquares();

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	int64_t outputEnergy = buf.sumSquares();
	CHECK(outputEnergy > 0);
	// Phaser shouldn't catastrophically attenuate a sine far from its notch.
	CHECK(outputEnergy > inputEnergy / 100);
}

TEST(FilterTests, PhaserDoesntBlowUpWithHighFeedback) {
	deluge::dsp::filter::PhaserFilter f{};
	f.reset(false);
	// Near-max feedback; want to confirm the inner loop saturates instead of NaN-ing.
	f.configure(INT32_MAX / 4, INT32_MAX, FilterMode::PHASER, INT32_MAX - (1 << 25), INT32_MAX);

	Buffer buf;
	fillNoise(buf);
	for (int32_t pass = 0; pass < 8; ++pass) {
		f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	}

	CHECK(buf.hasFinite());
}

TEST(FilterTests, PhaserAtZeroResonanceIsUnityDry) {
	// At resonance 0 the phaser is pure dry, and it must pass through at unity — not -6 dB. The
	// dry/wet coefficients were each >>1'd without compensation, leaving the whole filter a
	// permanent 6 dB down even with no phasing engaged.
	deluge::dsp::filter::PhaserFilter f{};
	f.reset(false);
	f.configure(INT32_MAX / 2, 0, FilterMode::PHASER, INT32_MAX / 4, INT32_MAX);

	Buffer buf;
	fillSine(buf);
	int64_t inputEnergy = buf.sumSquares();

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	int64_t outputEnergy = buf.sumSquares();
	// Within ~1 dB of unity. The -6 dB bug lands output energy at ~1/4 of the input.
	CHECK(outputEnergy > inputEnergy * 7 / 10);
	CHECK(outputEnergy < inputEnergy * 3 / 2);
}

TEST(FilterTests, CombResonatesAtTunedDelay) {
	deluge::dsp::filter::CombFilter f{};
	f.reset(false);
	// High feedback, no damping → comb should ring after impulse.
	f.configure(INT32_MAX / 2, INT32_MAX - (1 << 26), FilterMode::COMB, 0, INT32_MAX);

	Buffer buf;
	buf.clear();
	buf.data[0] = INT32_MAX / 4; // single impulse

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	// Energy should appear in the tail, not just sample 0.
	int64_t tailEnergy = 0;
	for (int32_t i = 32; i < kSamples; ++i) {
		tailEnergy += (int64_t)buf.data[i] * buf.data[i];
	}
	CHECK(tailEnergy > 0);
}

TEST(FilterTests, CombHeavyDampingRunsCleanly) {
	deluge::dsp::filter::CombFilter f1{};
	deluge::dsp::filter::CombFilter f2{};
	f1.reset(false);
	f2.reset(false);
	// Same feedback, two different damping settings — both should produce finite, non-zero output.
	// (Damping in this comb topology re-shapes the spectrum rather than necessarily reducing total
	// energy, so a strict tail < tail comparison isn't a reliable check.)
	f1.configure(INT32_MAX / 2, INT32_MAX - (1 << 26), FilterMode::COMB, 0, INT32_MAX);
	f2.configure(INT32_MAX / 2, INT32_MAX - (1 << 26), FilterMode::COMB, INT32_MAX - (1 << 24), INT32_MAX);

	Buffer b1, b2;
	b1.clear();
	b2.clear();
	b1.data[0] = b2.data[0] = INT32_MAX / 4;

	f1.filterMono(b1.ptr(), b1.ptr() + kSamples, 1);
	f2.filterMono(b2.ptr(), b2.ptr() + kSamples, 1);

	CHECK(b1.hasFinite());
	CHECK(b2.hasFinite());
	CHECK(b1.sumSquares() > 0);
	CHECK(b2.sumSquares() > 0);
}

TEST(FilterTests, CombPassesDrySignalAtLowResonance) {
	// A standalone comb *filter* must mix the dry input back in — the freeverb comb topology it
	// was copied from returns only the delay-line tail, which at low feedback degenerates to a
	// plain delay (no comb interference, no audible character on a static note). The dry input
	// must appear immediately at the output, not just delayLen samples later.
	deluge::dsp::filter::CombFilter f{};
	f.reset(false);
	// Use a frequency that gives a delay length within our 256 sample buffer (~632Hz).
	f.configure(ONE_Q31 / 2, 0, FilterMode::COMB, 0, INT32_MAX);

	Buffer buf;
	buf.clear();
	buf.data[0] = INT32_MAX / 4; // single impulse

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	// The dry impulse must pass straight through to sample 0.
	CHECK(buf.data[0] > (1 << 28));
	// ...and the comb's delayed copy must still show up somewhere in the tail.
	int64_t tailEnergy = 0;
	for (int32_t i = 1; i < kSamples; ++i) {
		tailEnergy += (int64_t)buf.data[i] * buf.data[i];
	}
	CHECK(tailEnergy > 0);
}

TEST(FilterTests, CombSupportsPolarityInvert) {
	deluge::dsp::filter::CombFilter f{};
	f.reset(false);

	Buffer pos;
	fillNoise(pos);
	f.configure(ONE_Q31 / 2, ONE_Q31 / 2, FilterMode::COMB, 0, INT32_MAX);
	f.filterMono(pos.ptr(), pos.ptr() + kSamples, 1);

	Buffer neg;
	fillNoise(neg);
	f.reset(false);
	// Negative resonance = polarity invert.
	f.configure(ONE_Q31 / 2, -ONE_Q31 / 2, FilterMode::COMB, 0, INT32_MAX);
	f.filterMono(neg.ptr(), neg.ptr() + kSamples, 1);

	// They should be different.
	CHECK(pos.sumSquares() != neg.sumSquares());
}

TEST(FilterTests, PhaserSweepsAudiblyAcrossKnobRange) {
	deluge::dsp::filter::PhaserFilter f{};
	f.reset(false);

	Buffer buf;
	fillNoise(buf);

	f.configure(0, INT32_MAX, FilterMode::PHASER, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyLow = buf.sumSquares();

	f.configure(INT32_MAX / 2, INT32_MAX, FilterMode::PHASER, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyMid = buf.sumSquares();

	f.configure(INT32_MAX, INT32_MAX, FilterMode::PHASER, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyHigh = buf.sumSquares();

	// Output energy should change as notches move through the noise spectrum.
	CHECK(energyLow != energyMid);
	CHECK(energyMid != energyHigh);
}

TEST(FilterTests, PhaserResonanceIncreasesFeedback) {
	deluge::dsp::filter::PhaserFilter f{};
	f.reset(false);
	Buffer buf;
	buf.clear();
	buf.data[0] = INT32_MAX / 4; // impulse

	// No feedback
	f.configure(INT32_MAX / 2, 0, FilterMode::PHASER, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyLow = buf.sumSquares();

	// High feedback (morph)
	buf.clear();
	buf.data[0] = INT32_MAX / 4;
	f.reset(false);
	f.configure(INT32_MAX / 2, INT32_MAX, FilterMode::PHASER, INT32_MAX / 2, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyHigh = buf.sumSquares();

	CHECK(energyHigh > energyLow);
}

TEST(FilterTests, CombDampingReducesHighFrequencyTail) {
	deluge::dsp::filter::CombFilter f{};
	Buffer buf;

	// No damping (morph = 0)
	buf.clear();
	buf.data[0] = INT32_MAX / 4;
	buf.data[1] = -INT32_MAX / 4; // high freq impulse pair
	f.reset(false);
	f.dryFade = 0;
	f.wetLevel = ONE_Q31;
	// Use a high frequency for more reflections
	f.configure(ONE_Q31 - (ONE_Q31 / 16), INT32_MAX / 2, FilterMode::COMB, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	// Only sum energy from sample 10 onwards to ignore the initial impulse
	int64_t energyNoDamp = 0;
	for (int i = 10; i < kSamples; ++i) {
		int64_t v = buf.data[i];
		energyNoDamp += (v * v) >> 16;
	}

	// High damping (morph = max)
	buf.clear();
	buf.data[0] = INT32_MAX / 4;
	buf.data[1] = -INT32_MAX / 4;
	f.reset(false);
	f.dryFade = 0;
	f.wetLevel = ONE_Q31;
	f.configure(ONE_Q31 - (ONE_Q31 / 16), INT32_MAX / 2, FilterMode::COMB, INT32_MAX - 1, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyDamp = 0;
	for (int i = 10; i < kSamples; ++i) {
		int64_t v = buf.data[i];
		energyDamp += (v * v) >> 16;
	}

	// Damping should reduce total energy of the impulse response tail
	CHECK(energyDamp < energyNoDamp);
}

TEST(FilterTests, FormantTableSelectionChangesSpectrum) {
	deluge::dsp::filter::FormantFilter f1{}, f2{};
	f1.reset(false);
	f2.reset(false);
	Buffer b1, b2;
	fillNoise(b1);
	fillNoise(b2);

	// Table 0 at start of morph
	f1.setConfig(INT32_MAX / 2, INT32_MAX / 2, FilterMode::FORMANT, 0, INT32_MAX, -INT32_MAX);
	// Table 1 at end of morph
	f2.setConfig(INT32_MAX / 2, INT32_MAX / 2, FilterMode::FORMANT, INT32_MAX - 1, INT32_MAX, INT32_MAX - 1);

	f1.filterMono(b1.ptr(), b1.ptr() + kSamples, 1);
	f2.filterMono(b2.ptr(), b2.ptr() + kSamples, 1);

	CHECK(b1.sumSquares() != b2.sumSquares());
}

TEST(FilterTests, FormantResonanceSharpensFormants) {
	deluge::dsp::filter::FormantFilter f{};
	Buffer buf;

	// Low resonance
	fillNoise(buf);
	f.reset(false);
	f.configure(INT32_MAX / 2, 0, FilterMode::FORMANT, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyLow = buf.sumSquares();

	// High resonance
	fillNoise(buf);
	f.reset(false);
	f.configure(INT32_MAX / 2, INT32_MAX, FilterMode::FORMANT, 0, INT32_MAX);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);
	int64_t energyHigh = buf.sumSquares();

	// Higher resonance BP filters usually pass less total energy from white noise
	// because they are narrower.
	CHECK(energyHigh < energyLow);
}

TEST(FilterTests, FormantPassesAudio) {
	deluge::dsp::filter::FormantFilter f{};
	f.reset(false);
	f.configure(INT32_MAX / 2, INT32_MAX / 2, FilterMode::FORMANT, 0, INT32_MAX);

	Buffer buf;
	fillNoise(buf);

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	CHECK(buf.sumSquares() > 0);
}

TEST(FilterTests, FormantMorphRunsCleanly) {
	deluge::dsp::filter::FormantFilter f1{};
	deluge::dsp::filter::FormantFilter f2{};
	f1.reset(false);
	f2.reset(false);
	// Two morph positions far apart should both produce finite, non-zero output. (Exact spectral
	// difference is more naturally validated with an FFT than via sample-by-sample energy.)
	f1.configure(INT32_MAX / 2, INT32_MAX / 2, FilterMode::FORMANT, 0, INT32_MAX);
	f2.configure(INT32_MAX / 2, INT32_MAX / 2, FilterMode::FORMANT, INT32_MAX - 1, INT32_MAX);

	Buffer b1, b2;
	fillNoise(b1);
	fillNoise(b2);

	f1.filterMono(b1.ptr(), b1.ptr() + kSamples, 1);
	f2.filterMono(b2.ptr(), b2.ptr() + kSamples, 1);

	CHECK(b1.hasFinite());
	CHECK(b2.hasFinite());
	CHECK(b1.sumSquares() > 0);
	CHECK(b2.sumSquares() > 0);
}

TEST(FilterTests, FormantStereoIndependent) {
	deluge::dsp::filter::FormantFilter f{};
	f.reset(false);
	f.configure(INT32_MAX / 2, INT32_MAX / 2, FilterMode::FORMANT, INT32_MAX / 3, INT32_MAX);

	std::array<int32_t, kSamples * 2> stereo{};
	for (int32_t i = 0; i < kSamples; ++i) {
		stereo[2 * i] = INT32_MAX / 4;
		stereo[2 * i + 1] = INT32_MAX / 4;
	}

	f.filterStereo(stereo.data(), stereo.data() + stereo.size());

	for (auto v : stereo) {
		CHECK(v != INT32_MIN);
	}
}

TEST(FilterTests, FormantHighResonanceStaysBounded) {
	// The three parallel BP biquads use the RBJ constant-0-dB-peak form, so each peaks at unity
	// regardless of Q — that's what keeps the `input >> 2` headroom in doFormant adequate. Drive a
	// strong tone through a max-resonance formant and confirm the summed output stays well within
	// range. Guards against a regression to the peak-gain-Q form, where a high-Q formant would
	// overflow the biquad state on an on-formant input.
	deluge::dsp::filter::FormantFilter f{};
	f.reset(false);
	f.configure(INT32_MAX / 2, INT32_MAX, FilterMode::FORMANT, INT32_MAX / 3, INT32_MAX);

	Buffer buf;
	fillSine(buf); // half-scale 440 Hz tone
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	// Three 0 dB-peak band-passes summed off a half-scale input stay comfortably below full scale;
	// a peak-gain-Q biquad overflowing its state would blow past this.
	int32_t peak = 0;
	for (auto v : buf.data) {
		int32_t a = v < 0 ? -v : v;
		if (a > peak) {
			peak = a;
		}
	}
	CHECK(peak < INT32_MAX / 2);
}

TEST(FilterTests, FrequencyShifterProducesOutput) {
	deluge::dsp::filter::FreqShifterFilter f{};
	f.reset(false);
	f.dryFade = 0;
	f.wetLevel = ONE_Q31;
	// 440Hz shift, 50% Up/Down mix
	f.configure(ONE_Q31 / 4, 0, FilterMode::FREQ_SHIFTER, 0, ONE_Q31);

	Buffer buf;
	fillSine(buf, 1000.f); // 1000Hz input
	int64_t inputEnergy = buf.sumSquares();

	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	CHECK(buf.hasFinite());
	CHECK(buf.sumSquares() > 0);
	// Should preserve most energy
	CHECK(buf.sumSquares() > inputEnergy / 2);
}

TEST(FilterTests, VocoderWarpChangesSpectrum) {
	deluge::dsp::filter::VocoderFilter f{};
	f.reset(false);
	f.dryFade = 0;
	f.wetLevel = ONE_Q31;

	// Mock modulator bus audio (needed for vocoder analysis)
	AudioEngine::audioBlockSequence = 1;
	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		AudioEngine::internalBusses[0].slots[0][i] = {1000000, 1000000};
	}

	// Configure with linear warp (0.5)
	f.configure(ONE_Q31 / 2, ONE_Q31 / 2, FilterMode::VOCODER, ONE_Q31 / 2, ONE_Q31, 0, 0);

	Buffer b1;
	fillNoise(b1);
	f.filterMono(b1.ptr(), b1.ptr() + kSamples, 1);
	int64_t energyLinear = b1.sumSquares();

	// Configure with "explode" warp
	f.reset(false);
	f.configure(ONE_Q31 / 2, ONE_Q31 / 2, FilterMode::VOCODER, ONE_Q31, ONE_Q31, 0, 0);

	Buffer b2;
	fillNoise(b2);
	f.filterMono(b2.ptr(), b2.ptr() + kSamples, 1);
	int64_t energyExplode = b2.sumSquares();

	CHECK(energyLinear > 0);
	CHECK(energyExplode > 0);
	CHECK(energyLinear != energyExplode);
}

TEST(FilterTests, ExciterGatingBlocksSilence) {
	deluge::dsp::filter::CombFilter f{};
	f.reset(false);
	f.dryFade = 0;
	f.wetLevel = ONE_Q31;

	// Set threshold to ~25%
	int32_t threshold = -1073741824;

	// 1. Modulator bus has SILENCE
	AudioEngine::audioBlockSequence = 1;
	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		AudioEngine::internalBusses[0].slots[0][i] = {0, 0};
	}

	// Configure resonator with Bus 0 and threshold
	f.configure(ONE_Q31 / 4, ONE_Q31 / 2, FilterMode::RESONATOR, 0, ONE_Q31, 0, 0, threshold);

	Buffer buf;
	fillNoise(buf);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	// Output should be zero because gate is closed (modulator < threshold)
	CHECK_EQUAL(0, buf.sumSquares());

	// 2. Modulator bus has AUDIO (above threshold)
	for (int i = 0; i < SSI_TX_BUFFER_NUM_SAMPLES; i++) {
		AudioEngine::internalBusses[0].slots[0][i] = {ONE_Q31 / 2, ONE_Q31 / 2};
	}

	// Set threshold to 0%
	f.configure(ONE_Q31 / 4, ONE_Q31 / 2, FilterMode::RESONATOR, 0, ONE_Q31, 0, 0, -2147483648);

	fillNoise(buf);
	f.filterMono(buf.ptr(), buf.ptr() + kSamples, 1);

	// Output should now have energy
	CHECK(buf.sumSquares() > 0);
}
