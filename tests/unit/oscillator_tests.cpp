#include "CppUTest/TestHarness.h"
#include "definitions_cxx.hpp"
#include "dsp/oscillators/hypersaw.h"
#include "dsp/oscillators/phase_distortion.h"
#include "dsp/oscillators/supersaw.h"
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

TEST(OscillatorTests, WavefolderFoldSignIsSymmetric) {
	// `fold` is the bipolar PHASE_WIDTH param; only its magnitude is a meaningful fold depth, so
	// +fold and -fold of equal magnitude must produce identical output. The old foldGainQ15 cast
	// straight to unsigned and bit-masked, so a negative fold wrapped to a different gain.
	Buffer pos;
	Buffer neg;
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0x50000000, 0, INT32_MAX, 0, false, pos.ptr(), kSamples);
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, -0x50000000, 0, INT32_MAX, 0, false, neg.ptr(), kSamples);
	for (int32_t i = 0; i < kSamples; ++i) {
		CHECK_EQUAL(pos.data[i], neg.data[i]);
	}
}

TEST(OscillatorTests, WavefolderHighFoldStaysContinuous) {
	// triangleFold(gain * sine) is a continuous waveform — adjacent samples can't jump far. The
	// old code cast the gained sine (up to ~5x Q31) to int32, which wrapped near the sine's peaks
	// and dropped a full-scale discontinuity into the output. At full fold the largest legitimate
	// adjacent-sample step stays well under Q30; an int32 wrap blows past it.
	Buffer buf;
	deluge::dsp::renderWavefolder(0, phaseIncrementForA4, 0x7FFFFFFF, 0, INT32_MAX, 0, false, buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	int64_t maxDelta = 0;
	for (int32_t i = 1; i < kSamples; ++i) {
		int64_t d = (int64_t)buf.data[i] - buf.data[i - 1];
		if (d < 0) {
			d = -d;
		}
		if (d > maxDelta) {
			maxDelta = d;
		}
	}
	CHECK(maxDelta < (1 << 30));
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

namespace {
// A high pitch where the PolyBLAMP/PolyBLEP correction is most audibly distinct from the naive
// rendering: ~5kHz at 44.1kHz. One master cycle is ~9 samples, so the discontinuity samples are
// a substantial fraction of the buffer.
constexpr uint32_t phaseIncrementForC8 = (uint32_t)((4186.01 * 4294967296.0) / 44100.0);

// Render a block then locate the largest sample-to-sample value step. If the PolyBLAMP correction
// is active and effective, this peak step should shrink relative to the naive renderer.
int64_t maxAdjacentStep(int32_t const* data, int32_t count) {
	int64_t maxStep = 0;
	for (int32_t i = 1; i < count; ++i) {
		int64_t d = (int64_t)data[i] - (int64_t)data[i - 1];
		if (d < 0) {
			d = -d;
		}
		if (d > maxStep) {
			maxStep = d;
		}
	}
	return maxStep;
}
} // namespace

TEST(OscillatorTests, PhaseDistortionCorrectionPreservesCleanCase) {
	// At dcw=0 the warp collapses to the identity (k1=k2=2) and every shape's correction
	// coefficients evaluate to zero — output must be exactly a pure-sine cycle for the
	// non-reso shapes that use the warp. Regression guard: a non-zero slopeStep with k1==k2
	// would re-introduce noise into the clean case.
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4, 0, INT32_MAX, 0, false, buf.ptr(),
	                                   kSamples);
	CHECK(buf.hasFinite());
	// Pure sine: adjacent-sample step is bounded by 2π·phaseIncrement/2^32 · Q31 ≈ 6.28e8 at A4.
	int64_t step = maxAdjacentStep(buf.data.data(), kSamples);
	CHECK(step < (int64_t)1e9);
}

TEST(OscillatorTests, PhaseDistortionCorrectionTamesModerateAliasing) {
	// At moderate pitch + moderate DCW, the master-wrap slope kink in CZ-Saw is the dominant
	// aliasing source AND the linear-slope model PolyBLAMP assumes is a good fit (post-wrap
	// segment 1 is still wider than one sample). The corrected peak adjacent-sample step
	// should stay well under a full Q31 swing — comparing against the uncorrected reference
	// would need a separate render path, but checking an absolute ceiling catches the case
	// where the correction is *adding* aliasing rather than cancelling it (a sign error).
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForA4 * 4, 0x40000000, INT32_MAX, 0, false,
	                                   buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	int64_t step = maxAdjacentStep(buf.data.data(), kSamples);
	// 90% of Q31 — comfortable headroom over the analytical naive worst case (~1.0e9 for these
	// settings) while still flagging a residual whose sign error doubles the step. Regression
	// guard for both the slope-step PolyBLAMP and the higher-precision k1Hi/k2Hi warp that
	// keeps the master-wrap value step from re-introducing a multi-hundred-million step on its own.
	CHECK(step < (int64_t)1932735282 /* 0.9 * 0x7FFFFFFF */);
}

TEST(OscillatorTests, PhaseDistortionCorrectionStaysBoundedAtExtremeSettings) {
	// Regression guard: at very high pitch + heavy DCW the warp tries to traverse most of a
	// sine cycle in a single sample, the slope-step model overshoots, and an uncapped residual
	// would blow past Q31. The slope cap + saturating add must keep the output in-range.
	Buffer buf;
	deluge::dsp::renderPhaseDistortion(CzShape::SAW, 0, phaseIncrementForC8, 0x70000000, INT32_MAX, 0, false, buf.ptr(),
	                                   kSamples);
	CHECK(buf.hasFinite());
	// Output is symmetric saturated to ±(Q31_MAX); the buffer must not contain INT32_MIN.
	for (int32_t i = 0; i < kSamples; ++i) {
		CHECK(buf.data[i] >= -2147483647);
		CHECK(buf.data[i] <= 2147483647);
	}
}

TEST(OscillatorTests, HypersawProducesAudio) {
	std::array<uint32_t, 9> phases{};
	Buffer buf;
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0x40000000, 0x40000000, phases.data(), INT32_MAX, 0, false,
	                            buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	CHECK(buf.peak() > (1 << 28));

	bool allEqual = true;
	for (int i = 1; i < 9; ++i) {
		if (phases[i] != phases[0]) {
			allEqual = false;
			break;
		}
	}
	CHECK(!allEqual);
}

TEST(OscillatorTests, HypersawDensityBlendsInDetunedSaws) {
	std::array<uint32_t, 9> centreOnlyPhases{};
	std::array<uint32_t, 9> fullDensityPhases{};
	Buffer centreOnly;
	Buffer fullDensity;
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0x40000000, 0, centreOnlyPhases.data(), INT32_MAX, 0, false,
	                            centreOnly.ptr(), kSamples);
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0x40000000, 0x40000000, fullDensityPhases.data(), INT32_MAX, 0,
	                            false, fullDensity.ptr(), kSamples);
	CHECK(centreOnly.sumSquares() > 0);
	CHECK(fullDensity.sumSquares() > 0);
	CHECK(centreOnly.sumSquares() != fullDensity.sumSquares());
}

TEST(OscillatorTests, HypersawAtZeroSpreadCollapsesToSingleSaw) {
	std::array<uint32_t, 9> phases{};
	Buffer buf;
	deluge::dsp::renderHypersaw(phaseIncrementForA4, 0, 0x40000000, phases.data(), INT32_MAX, 0, false, buf.ptr(),
	                            kSamples);
	for (int i = 1; i < 9; ++i) {
		CHECK_EQUAL(phases[0], phases[i]);
	}
	CHECK(buf.sumSquares() > 0);
}

namespace {
// Interleaved L/R scratch buffer for the stereo supersaw path.
struct StereoBuffer {
	std::array<int32_t, kSamples * 2> data{};
	int32_t* ptr() { return data.data(); }
	void clear() { data.fill(0); }
	// Total energy across both interleaved channels (L² + R²).
	int64_t sumSquares() const {
		int64_t s = 0;
		for (auto v : data) {
			s += ((int64_t)v * v) >> 16;
		}
		return s;
	}
	int32_t peakL() const {
		int32_t p = 0;
		for (int32_t i = 0; i < kSamples; ++i) {
			int32_t a = data[i << 1] < 0 ? -data[i << 1] : data[i << 1];
			if (a > p) {
				p = a;
			}
		}
		return p;
	}
	bool anyChannelDiffers() const {
		for (int32_t i = 0; i < kSamples; ++i) {
			if (data[i << 1] != data[(i << 1) + 1]) {
				return true;
			}
		}
		return false;
	}
};

// Mirror what VoiceUnisonPartSource::noteOn does for a supersaw: decorrelate the 7 start phases
// with golden-ratio offsets (NOT even spacing — that would cancel every non-7th harmonic).
void spreadSawPhases(std::array<uint32_t, 7>& phases) {
	for (int32_t i = 0; i < 7; ++i) {
		phases[i] = (uint32_t)i * 0x9E3779B9u;
	}
}

int64_t settledMonoEnergy(int32_t detune, int32_t sideMix) {
	constexpr int32_t kWarmup = 40;
	constexpr int32_t kWindow = 60;
	std::array<uint32_t, 7> phases{};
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
	std::array<uint32_t, 7> phases{};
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
} // namespace

TEST(OscillatorTests, SupersawProducesAudio) {
	std::array<uint32_t, 7> phases{};
	spreadSawPhases(phases);
	Buffer buf;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0x40000000, phases.data(), INT32_MAX, 0, false, false,
	                            buf.ptr(), kSamples);
	CHECK(buf.hasFinite());
	CHECK(buf.peak() > (1 << 28));
	for (int i = 1; i < 7; ++i) {
		CHECK(phases[i] != phases[0]);
	}
}

TEST(OscillatorTests, SupersawSideMixBlendsInDetunedSaws) {
	std::array<uint32_t, 7> centreOnlyPhases{};
	std::array<uint32_t, 7> fullMixPhases{};
	spreadSawPhases(centreOnlyPhases);
	spreadSawPhases(fullMixPhases);
	Buffer centreOnly;
	Buffer fullMix;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0, centreOnlyPhases.data(), INT32_MAX, 0, false, false,
	                            centreOnly.ptr(), kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0x40000000, fullMixPhases.data(), INT32_MAX, 0, false,
	                            false, fullMix.ptr(), kSamples);
	CHECK(centreOnly.sumSquares() > 0);
	CHECK(fullMix.sumSquares() > 0);
	CHECK(centreOnly.sumSquares() != fullMix.sumSquares());
}

TEST(OscillatorTests, SupersawZeroSideMixIgnoresSidePhases) {
	std::array<uint32_t, 7> phasesA{};
	std::array<uint32_t, 7> phasesB{};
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
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0, phasesA.data(), INT32_MAX, 0, false, false, a.ptr(),
	                            kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0, phasesB.data(), INT32_MAX, 0, false, false, b.ptr(),
	                            kSamples);
	for (int32_t i = 0; i < kSamples; ++i) {
		CHECK_EQUAL(a.data[i], b.data[i]);
	}
}

TEST(OscillatorTests, SupersawDetuneWidensTheStack) {
	std::array<uint32_t, 7> narrowPhases{};
	std::array<uint32_t, 7> widePhases{};
	spreadSawPhases(narrowPhases);
	spreadSawPhases(widePhases);
	Buffer narrow;
	Buffer wide;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0, 0x40000000, narrowPhases.data(), INT32_MAX, 0, false, false,
	                            narrow.ptr(), kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0x40000000, widePhases.data(), INT32_MAX, 0, false,
	                            false, wide.ptr(), kSamples);
	CHECK(narrow.sumSquares() != wide.sumSquares());
	uint32_t narrowGap = narrowPhases[6] - narrowPhases[3];
	uint32_t wideGap = widePhases[6] - widePhases[3];
	CHECK(wideGap > narrowGap);
}

TEST(OscillatorTests, SupersawLevelStaysStableAcrossDetune) {
	int64_t minDetune = settledMonoEnergy(0, 0x40000000);
	int64_t maxDetune = settledMonoEnergy(0x40000000, 0x40000000);
	CHECK(minDetune > 0);
	CHECK(maxDetune > 0);
	int64_t lo = std::min(minDetune, maxDetune);
	int64_t hi = std::max(minDetune, maxDetune);
	CHECK(hi < lo * 4);
}

TEST(OscillatorTests, SupersawSideMixPansTheSidesInStereo) {
	std::array<uint32_t, 7> centreOnlyPhases{};
	spreadSawPhases(centreOnlyPhases);
	StereoBuffer centreOnly;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0, centreOnlyPhases.data(), INT32_MAX, 0, false, true,
	                            centreOnly.ptr(), kSamples);
	CHECK(centreOnly.peakL() > (1 << 27));
	CHECK_FALSE(centreOnly.anyChannelDiffers());

	std::array<uint32_t, 7> fullMixPhases{};
	spreadSawPhases(fullMixPhases);
	StereoBuffer fullMix;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x40000000, 0x40000000, fullMixPhases.data(), INT32_MAX, 0, false,
	                            true, fullMix.ptr(), kSamples);
	CHECK(fullMix.anyChannelDiffers());
}

TEST(OscillatorTests, SupersawMonoRenderRespondsToSideMix) {
	std::array<uint32_t, 7> phasesA{};
	std::array<uint32_t, 7> phasesB{};
	spreadSawPhases(phasesA);
	spreadSawPhases(phasesB);
	Buffer centreOnly;
	Buffer fullMix;
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x30000000, 0, phasesA.data(), INT32_MAX, 0, false, false,
	                            centreOnly.ptr(), kSamples);
	deluge::dsp::renderSupersaw(phaseIncrementForA4, 0x30000000, 0x40000000, phasesB.data(), INT32_MAX, 0, false, false,
	                            fullMix.ptr(), kSamples);
	CHECK(centreOnly.sumSquares() != fullMix.sumSquares());
}

TEST(OscillatorTests, SupersawSideMixKeepsLevelStable) {
	int64_t centreOnly = settledStereoEnergy(0x40000000, 0);
	int64_t fullMix = settledStereoEnergy(0x40000000, 0x40000000);
	CHECK(centreOnly > 0);
	CHECK(fullMix > 0);
	int64_t lo = std::min(centreOnly, fullMix);
	int64_t hi = std::max(centreOnly, fullMix);
	CHECK(hi < lo * 4);
}

TEST(OscillatorTests, HypersawSpreadMakeupKeepsLevelUp) {
	std::array<uint32_t, 9> lockedPhases{};
	std::array<uint32_t, 9> spreadPhases{};
	Buffer locked;
	Buffer spread;
	for (int32_t b = 0; b < 60; ++b) {
		locked.clear();
		deluge::dsp::renderHypersaw(phaseIncrementForA4, 0, 0x40000000, lockedPhases.data(), INT32_MAX, 0, false,
		                            locked.ptr(), kSamples);
	}
	for (int32_t b = 0; b < 60; ++b) {
		spread.clear();
		deluge::dsp::renderHypersaw(phaseIncrementForA4, 0x40000000, 0x40000000, spreadPhases.data(), INT32_MAX, 0,
		                            false, spread.ptr(), kSamples);
	}
	CHECK(locked.sumSquares() > 0);
	CHECK(spread.sumSquares() > 0);
	CHECK(spread.sumSquares() * 4 > locked.sumSquares());
}
