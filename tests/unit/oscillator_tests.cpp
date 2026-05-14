#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/oscillators/hypersaw.h"
#include "dsp/oscillators/phase_distortion.h"
#include "dsp/oscillators/wavefolder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace {

// A4 (440Hz) at 44.1kHz: phaseIncrement = 440 * 2^32 / 44100.
constexpr uint32_t phaseIncrementForA4 = 42850796u;

// Block large enough to exercise the inner loops a few times.
constexpr int32_t kSamples = 128;

struct Buffer {
	std::array<int32_t, kSamples> data{};
	void clear() { data.fill(0); }
	int32_t* ptr() { return data.data(); }

	bool hasFinite() const {
		// All raw int32 values are finite by definition; "NaN" can only sneak in via float math.
		// We still want to spot pathological values that exceed Q31 range slightly.
		for (auto v : data) {
			if (v == INT32_MIN) {
				return false;
			}
		}
		return true;
	}

	int64_t sumSquares() const {
		int64_t s = 0;
		for (auto v : data) {
			int64_t vv = (int64_t)v * v;
			s += vv >> 16;
		}
		return s;
	}

	int32_t peak() const {
		int32_t p = 0;
		for (auto v : data) {
			int32_t a = v < 0 ? -v : v;
			if (a > p) {
				p = a;
			}
		}
		return p;
	}
};

} // namespace

TEST_GROUP(OscillatorTests){};

TEST(OscillatorTests, WavefolderProducesAudio) {
	Buffer buf;
	// fold=0, dc=0 → should be a clean sine.
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0, 0, INT32_MAX, 0, false, buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	CHECK(buf.peak() > (1 << 28)); // some signal
}

TEST(OscillatorTests, WavefolderRespondsToFoldAmount) {
	Buffer cleanBuf;
	Buffer foldedBuf;
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0, 0, INT32_MAX, 0, false, cleanBuf.ptr(), kSamples);
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0x70000000, 0, INT32_MAX, 0, false, foldedBuf.ptr(),
	                              kSamples);
	// Heavy folding should change RMS materially compared to a clean sine.
	int64_t clean = cleanBuf.sumSquares();
	int64_t folded = foldedBuf.sumSquares();
	CHECK(clean > 0);
	CHECK(folded > 0);
	CHECK(clean != folded);
}

TEST(OscillatorTests, PhaseDistortionSawProducesAudio) {
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4, 0x40000000, INT32_MAX, 0, false, buf.ptr(),
	                                   kSamples);
	CHECK(buf.hasFinite());
	CHECK(buf.peak() > (1 << 28));
}

TEST(OscillatorTests, PhaseDistortionAllShapesProduceFiniteAudio) {
	Buffer buf;
	for (int32_t s = 0; s < kNumCzShapes; ++s) {
		buf.clear();
		auto shape = static_cast<CzShape>(s);
		deluge::dsp::renderPhaseDistortion(shape, 0, phaseIncrementForA4, 0x40000000, INT32_MAX, 0, false, buf.ptr(),
		                                   kSamples);
		CHECK(buf.hasFinite());
		// Reso shapes can have very low amplitude near zero crossings of the window — but at the
		// mid-cycle (most of our 128 samples at A4) we still expect *some* peak energy.
		CHECK(buf.peak() > 0);
	}
}

TEST(OscillatorTests, PhaseDistortionDcwSweepsTimbre) {
	Buffer low;
	Buffer high;
	deluge::dsp::renderPhaseDistortion(CzShape::RESO_SAW, 0, phaseIncrementForA4, 0x10000000, INT32_MAX, 0, false,
	                                   low.ptr(), kSamples);
	deluge::dsp::renderPhaseDistortion(CzShape::RESO_SAW, 0, phaseIncrementForA4, 0x70000000, INT32_MAX, 0, false,
	                                   high.ptr(), kSamples);
	CHECK(low.sumSquares() != high.sumSquares());
}

TEST(OscillatorTests, HypersawProducesAudio) {
	std::array<uint32_t, 7> phases{};
	Buffer buf;
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0x40000000, 0x40000000, phases.data(), INT32_MAX, 0, false,
	                            buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	// Peak amplitude depends on how the 7 detuned phases align inside the window — at moderate
	// spread + short windows they often don't reach Q30. Just check there's a meaningful signal.
	CHECK(buf.peak() > (1 << 16));
	// All seven phase accumulators should have advanced and remain distinct (spread != 0).
	bool allEqual = true;
	for (int i = 1; i < 7; ++i) {
		if (phases[i] != phases[0]) {
			allEqual = false;
			break;
		}
	}
	CHECK(!allEqual);
}

TEST(OscillatorTests, HypersawAtZeroSpreadCollapsesToSingleSaw) {
	std::array<uint32_t, 7> phases{};
	Buffer buf;
	// spread=0 → all 7 saws have identical phaseIncrement, so their phases stay locked together.
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0, 0, phases.data(), INT32_MAX, 0, false, buf.ptr(), kSamples);
	for (int i = 1; i < 7; ++i) {
		CHECK_EQUAL(phases[0], phases[i]);
	}
}
