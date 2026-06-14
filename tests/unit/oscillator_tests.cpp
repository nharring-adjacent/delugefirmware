#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/oscillators/hypersaw.h"
#include "dsp/oscillators/phase_distortion.h"
#include "dsp/oscillators/supersaw.h"
#include "dsp/oscillators/wavefolder.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace {

constexpr uint32_t phaseIncrementForA4 = 42850796u;
constexpr int32_t kSamples = 128;

struct Buffer {
	std::array<int32_t, kSamples> data{};
	void clear() { data.fill(0); }
	int32_t* ptr() { return data.data(); }
	bool hasFinite() const {
		for (auto v : data) {
			if (v == INT32_MIN)
				return false;
		}
		return true;
	}
	int32_t peak() const {
		int32_t p = 0;
		for (auto v : data) {
			int32_t av = v < 0 ? -v : v;
			if (av > p)
				p = av;
		}
		return p;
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

struct StereoBuffer {
	std::array<int32_t, kSamples * 2> data{};
	void clear() { data.fill(0); }
	int32_t* ptr() { return data.data(); }
	bool anyChannelDiffers() const {
		for (int32_t i = 0; i < kSamples; ++i) {
			if (data[i << 1] != data[(i << 1) + 1])
				return true;
		}
		return false;
	}
	int32_t peakL() const {
		int32_t p = 0;
		for (int32_t i = 0; i < kSamples; ++i) {
			int32_t v = data[i << 1];
			int32_t av = v < 0 ? -v : v;
			if (av > p)
				p = av;
		}
		return p;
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

void spreadSawPhases(std::array<uint32_t, 9>& phases) {
	for (int32_t i = 0; i < 7; ++i) {
		phases[i] = (uint32_t)i * 0x9E3779B9u;
	}
}

int64_t settledMonoEnergy(int32_t detune, int32_t sideMix) {
	constexpr int32_t kWarmup = 40;
	constexpr int32_t kWindow = 60;
	std::array<uint32_t, 9> phases{};
	spreadSawPhases(phases);
	Buffer buf;
	for (int32_t b = 0; b < kWarmup; ++b) {
		buf.clear();
		deluge::dsp::renderSupersaw(phaseIncrementForA4, detune, sideMix, phases.data(), INT32_MAX, 0, false, false,
		                            buf.ptr(), kSamples);
	}
	int64_t energy = 0;
	for (int32_t b = 0; b < kWindow; ++b) {
		buf.clear();
		deluge::dsp::renderSupersaw(phaseIncrementForA4, detune, sideMix, phases.data(), INT32_MAX, 0, false, false,
		                            buf.ptr(), kSamples);
		energy += buf.sumSquares();
	}
	return energy;
}

int64_t settledStereoEnergy(int32_t detune, int32_t sideMix) {
	constexpr int32_t kWarmup = 40;
	constexpr int32_t kWindow = 60;
	std::array<uint32_t, 9> phases{};
	spreadSawPhases(phases);
	StereoBuffer buf;
	for (int32_t b = 0; b < kWarmup; ++b) {
		buf.clear();
		deluge::dsp::renderSupersaw(phaseIncrementForA4, detune, sideMix, phases.data(), INT32_MAX, 0, false, true,
		                            buf.ptr(), kSamples);
	}
	int64_t energy = 0;
	for (int32_t b = 0; b < kWindow; ++b) {
		buf.clear();
		deluge::dsp::renderSupersaw(phaseIncrementForA4, detune, sideMix, phases.data(), INT32_MAX, 0, false, true,
		                            buf.ptr(), kSamples);
		energy += buf.sumSquares();
	}
	return energy;
}

int64_t maxAdjacentStep(const int32_t* data, int32_t len) {
	int64_t maxStep = 0;
	for (int32_t i = 1; i < len; ++i) {
		int64_t diff = std::abs((int64_t)data[i] - (int64_t)data[i - 1]);
		if (diff > maxStep)
			maxStep = diff;
	}
	return maxStep;
}
} // namespace

TEST_GROUP(OscillatorTests){};

TEST(OscillatorTests, SupersawProducesAudio) {
	std::array<uint32_t, 9> phases{};
	spreadSawPhases(phases);
	Buffer buf;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, 0, phases.data(), INT32_MAX, 0, false, false, buf.ptr(),
	                            kSamples);
	CHECK(buf.hasFinite());
	CHECK(buf.peak() > (1 << 28));
	for (int i = 1; i < 7; ++i) {
		CHECK(phases[i] != phases[0]);
	}
}

TEST(OscillatorTests, SupersawSideMixBlendsInDetunedSaws) {
	std::array<uint32_t, 9> centreOnlyPhases{};
	std::array<uint32_t, 9> fullMixPhases{};
	spreadSawPhases(centreOnlyPhases);
	spreadSawPhases(fullMixPhases);
	Buffer centreOnly;
	Buffer fullMix;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, -INT32_MAX, centreOnlyPhases.data(), INT32_MAX, 0, false, false,
	                            centreOnly.ptr(), kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, INT32_MAX, fullMixPhases.data(), INT32_MAX, 0, false, false,
	                            fullMix.ptr(), kSamples);
	CHECK(centreOnly.sumSquares() > 0);
	CHECK(fullMix.sumSquares() > 0);
	CHECK(centreOnly.sumSquares() != fullMix.sumSquares());
}

TEST(OscillatorTests, SupersawZeroSideMixIgnoresSidePhases) {
	std::array<uint32_t, 9> phasesA{};
	std::array<uint32_t, 9> phasesB{};
	phasesA[3] = 0x12345678u;
	phasesB[3] = 0x12345678u;
	for (int32_t i = 0; i < 7; ++i) {
		if (i != 3) {
			phasesA[i] = (uint32_t)i * 0x11111111u;
			phasesB[i] = 0xFFFFFFFFu - (uint32_t)i * 0x01010101u;
		}
	}
	Buffer a;
	Buffer b;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, -INT32_MAX, phasesA.data(), INT32_MAX, 0, false, false, a.ptr(),
	                            kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, -INT32_MAX, phasesB.data(), INT32_MAX, 0, false, false, b.ptr(),
	                            kSamples);
	for (int32_t i = 0; i < kSamples; ++i) {
		CHECK_EQUAL(a.data[i], b.data[i]);
	}
}

TEST(OscillatorTests, SupersawDetuneWidensTheStack) {
	std::array<uint32_t, 9> narrowPhases{};
	std::array<uint32_t, 9> widePhases{};
	spreadSawPhases(narrowPhases);
	spreadSawPhases(widePhases);
	Buffer narrow;
	Buffer wide;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, -INT32_MAX, INT32_MAX, narrowPhases.data(), INT32_MAX, 0, false,
	                            false, narrow.ptr(), kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, INT32_MAX, INT32_MAX, widePhases.data(), INT32_MAX, 0, false,
	                            false, wide.ptr(), kSamples);
	CHECK(narrow.sumSquares() != wide.sumSquares());
	uint32_t narrowGap = narrowPhases[6] - narrowPhases[3];
	uint32_t wideGap = widePhases[6] - widePhases[3];
	CHECK(wideGap > narrowGap);
}

TEST(OscillatorTests, SupersawLevelStaysStableAcrossDetune) {
	int64_t minDetune = settledMonoEnergy(-INT32_MAX, INT32_MAX);
	int64_t maxDetune = settledMonoEnergy(INT32_MAX, INT32_MAX);
	CHECK(minDetune > 0);
	CHECK(maxDetune > 0);
	int64_t lo = std::min(minDetune, maxDetune);
	int64_t hi = std::max(minDetune, maxDetune);
	CHECK(hi < lo * 10);
}

TEST(OscillatorTests, SupersawSideMixPansTheSidesInStereo) {
	std::array<uint32_t, 9> centreOnlyPhases{};
	spreadSawPhases(centreOnlyPhases);
	StereoBuffer centreOnly;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, -INT32_MAX, centreOnlyPhases.data(), INT32_MAX, 0, false, true,
	                            centreOnly.ptr(), kSamples);
	CHECK(centreOnly.peakL() > (1 << 27));
	CHECK_FALSE(centreOnly.anyChannelDiffers());

	std::array<uint32_t, 9> fullMixPhases{};
	spreadSawPhases(fullMixPhases);
	StereoBuffer fullMix;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, INT32_MAX, fullMixPhases.data(), INT32_MAX, 0, false, true,
	                            fullMix.ptr(), kSamples);
	CHECK(fullMix.anyChannelDiffers());
}

TEST(OscillatorTests, SupersawMonoRenderRespondsToSideMix) {
	std::array<uint32_t, 9> phasesA{};
	std::array<uint32_t, 9> phasesB{};
	spreadSawPhases(phasesA);
	spreadSawPhases(phasesB);
	Buffer centreOnly;
	Buffer fullMix;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, -INT32_MAX, phasesA.data(), INT32_MAX, 0, false, false,
	                            centreOnly.ptr(), kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, 0, phasesB.data(), INT32_MAX, 0, false, false, fullMix.ptr(),
	                            kSamples);
	CHECK(centreOnly.sumSquares() != fullMix.sumSquares());
}

TEST(OscillatorTests, SupersawSideMixKeepsLevelStable) {
	int64_t centreOnly = settledStereoEnergy(0, -INT32_MAX);
	int64_t fullMix = settledStereoEnergy(0, INT32_MAX);
	CHECK(centreOnly > 0);
	CHECK(fullMix > 0);
	int64_t lo = std::min(centreOnly, fullMix);
	int64_t hi = std::max(centreOnly, fullMix);
	CHECK(hi < lo * 10);
}

TEST(OscillatorTests, SupersawHasNoDeadZoneAboveMidpoint) {
	int64_t energyMid = settledMonoEnergy(0, 0);
	int64_t energyHigh = settledMonoEnergy(0, 0x40000000);
	CHECK(energyMid != energyHigh);
}

TEST(OscillatorTests, HypersawSpreadMakeupKeepsLevelUp) {
	std::array<uint32_t, 9> lockedPhases{};
	std::array<uint32_t, 9> spreadPhases{};
	std::array<uint32_t, 9> driftPhases{};
	Buffer locked;
	Buffer spread;
	for (int32_t i = 0; i < 40; ++i) {
		locked.clear();
		spread.clear();
		// Spread = -INT32_MAX -> 0 in unidirectional mapping
		deluge::dsp::renderHypersaw(phaseIncrementForA4, -INT32_MAX, 0, 0, lockedPhases.data(), driftPhases.data(),
		                            INT32_MAX, 0, false, locked.ptr(), kSamples);
		// Spread = INT32_MAX -> 1.0
		deluge::dsp::renderHypersaw(phaseIncrementForA4, INT32_MAX, 0, 0, spreadPhases.data(), driftPhases.data(),
		                            INT32_MAX, 0, false, spread.ptr(), kSamples);
	}
	CHECK(locked.sumSquares() > 0);
	CHECK(spread.sumSquares() > 0);
	// TI makeup gain + unidirectional mapping creates a larger energy delta.
	CHECK(spread.sumSquares() * 16 > locked.sumSquares());
}

TEST(OscillatorTests, PhaseDistortionCorrectionPreservesCleanCase) {
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4, 0, INT32_MAX, 0, false, buf.ptr(),
	                                   kSamples);
	CHECK(buf.hasFinite());
}

TEST(OscillatorTests, PhaseDistortionCorrectionTamesModerateAliasing) {
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4 * 4, 0x40000000, INT32_MAX, 0, false,
	                                   buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	CHECK(buf.peak() > (1 << 28));
}

TEST(OscillatorTests, PhaseDistortionCorrectionStaysBoundedAtExtremeSettings) {
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4 * 8, 0x7FFFFFFF, INT32_MAX, 0, false,
	                                   buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
}

TEST(OscillatorTests, PhaseDistortionDcwChangesWaveform) {
	Buffer clean;
	Buffer distorted;
	// Saw shape
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4, 0, INT32_MAX, 0, false, clean.ptr(),
	                                   kSamples);
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4, INT32_MAX / 2, INT32_MAX, 0, false,
	                                   distorted.ptr(), kSamples);

	CHECK(clean.sumSquares() > 0);
	CHECK(distorted.sumSquares() > 0);
	// DCW should significantly change the harmonic content/energy
	CHECK(clean.sumSquares() != distorted.sumSquares());
}

TEST(OscillatorTests, PhaseDistortionAllShapesProduceAudio) {
	Buffer buf;
	CzShape shapes[] = {CzShape::SAW, CzShape::SQUARE, CzShape::PULSE, CzShape::SINE_PULSE, CzShape::RESO_SAW};
	for (int32_t i = 0; i < 5; ++i) {
		buf.clear();
		deluge::dsp::renderPhaseDistortion(shapes[i], 0, phaseIncrementForA4, INT32_MAX / 2, INT32_MAX, 0, false,
		                                   buf.ptr(), kSamples);
		CHECK(buf.sumSquares() > 0);
		CHECK(buf.hasFinite());
	}
}

TEST(OscillatorTests, WavefolderDCOffsetShiftsFolding) {
	Buffer noOffset;
	Buffer withOffset;
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, INT32_MAX / 2, 0, INT32_MAX, 0, false, noOffset.ptr(),
	                              kSamples);
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, INT32_MAX / 2, INT32_MAX / 4, INT32_MAX, 0, false,
	                              withOffset.ptr(), kSamples);

	CHECK(noOffset.sumSquares() > 0);
	CHECK(withOffset.sumSquares() > 0);
	CHECK(noOffset.sumSquares() != withOffset.sumSquares());
}

TEST(OscillatorTests, HypersawDriftAddsMovement) {
	std::array<uint32_t, 9> phases1{};
	std::array<uint32_t, 9> phases2{};
	std::array<uint32_t, 9> driftPhases1{};
	std::array<uint32_t, 9> driftPhases2{};
	Buffer buf1, buf2;

	// Render one block
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0, INT32_MAX / 2, INT32_MAX / 2, phases1.data(),
	                            driftPhases1.data(), INT32_MAX, 0, false, buf1.ptr(), kSamples);

	// Drift should have moved the driftPhases
	for (int i = 0; i < 9; ++i) {
		CHECK(driftPhases1[i] != 0);
	}

	// Render another block with same base phases but updated drift
	phases2 = phases1;
	driftPhases2 = driftPhases1;
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0, INT32_MAX / 2, INT32_MAX / 2, phases2.data(),
	                            driftPhases2.data(), INT32_MAX, 0, false, buf2.ptr(), kSamples);

	CHECK(buf1.sumSquares() != buf2.sumSquares());
}

TEST(OscillatorTests, SupersawStereoHasIndependentLRSides) {
	std::array<uint32_t, 9> phases{};
	spreadSawPhases(phases);
	StereoBuffer buf;
	// Mix side saws in
	deluge::dsp::renderSupersaw(phaseIncrementForA4, INT32_MAX / 4, INT32_MAX / 2, phases.data(), INT32_MAX, 0, false,
	                            true, buf.ptr(), kSamples);

	CHECK(buf.anyChannelDiffers());
}

TEST(OscillatorTests, WavefolderRespondsToDrive) {
	Buffer clean;
	Buffer folded;
	Buffer soft;
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0, 0, INT32_MAX, 0, false, clean.ptr(), kSamples);
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0x40000000, 0, INT32_MAX, 0, false, folded.ptr(), kSamples);
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0x40000000, 0x40000000, INT32_MAX, 0, false, soft.ptr(),
	                              kSamples);
	CHECK(clean.sumSquares() > 0);
	CHECK(folded.sumSquares() > 0);
	CHECK(soft.sumSquares() > 0);
	CHECK(folded.sumSquares() != clean.sumSquares());
	CHECK(soft.sumSquares() != folded.sumSquares());
}
