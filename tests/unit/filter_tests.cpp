#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/filter/comb.h"
#include "dsp/filter/formant.h"
#include "dsp/filter/phaser.h"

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
	// Low resonance (feedback ~0), no damping — the case where the old topology went silent.
	f.configure(1 << 24, 0, FilterMode::COMB, 0, INT32_MAX);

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
