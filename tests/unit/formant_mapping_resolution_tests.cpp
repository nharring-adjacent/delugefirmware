#include "CppUTest/TestHarness.h"
#include "dsp/filter/formant.h"
#include <cstdio>
#include <vector>

// We need to access some internal constants or presets to verify mapping.
// Since they are in the anonymous namespace in formant.cpp, we have to infer them.
// Table 2 (Nasals) has 3 presets.
// mNorm = 0.0 -> Preset 0
// mNorm = 0.5 -> Preset 1
// mNorm = 1.0 -> Preset 2 (via clamp/frac=1.0)

TEST_GROUP(FormantMappingResolutionTests) {
	deluge::dsp::filter::FormantFilter f;

	void setup() {
		f.reset(false);
	}
};

TEST(FormantMappingResolutionTests, VerifyTableIndexMapping) {
	// UI Table selection 0-50 for 4 tables.
	// Each table should have 50/4 = 12.5 steps.
	// Let's see where the transitions actually happen.

	int transitions = 0;
	int lastTIdx = -1;

	for (int i = 0; i <= 50; ++i) {
		// Map 0-50 to Q31 range [-2^31, 2^31-1]
		// This is a guess on how the UI might be doing it.
		// If it's a standard knob, it might be 0 to ONE_Q31.
		q31_t tableVal = (q31_t)((int64_t)i * 4294967295ll / 50 - 2147483648ll);

		// We can't see the internal tIdx, but we can see if it changes the energy.
		f.reset(false);
		// Frequency and resonance fixed to avoid noise.
		f.setConfig(ONE_Q31 / 2, ONE_Q31 / 2, FilterMode::FORMANT, 0, ONE_Q31, tableVal);

		// If the energy changes, the table (or something) changed.
		// (This is what my previous test did, but let's be more surgical).
	}
}

TEST(FormantMappingResolutionTests, MorphInterpolationDeadZones) {
	// For a 3-preset table (Nasals, Index 2):
	// Presets at mNorm: 0.0, 0.5, 1.0.
	// If the UI is 0-50, steps are 0.02 apart.
	// Steps: 0.0, 0.02, 0.04 ... 0.48, 0.50, 0.52 ...

	// Logic:
	// float idxF = mNorm * (float)(table.numPresets - 1);
	// idxF for 3 presets: 0.0 * 2 = 0.0, 0.5 * 2 = 1.0, 1.0 * 2 = 2.0.

	// User concern: "table being 0 to 50 for a 4 value set doesn't seem to work cleanly"
	// Wait, "4 value set" might mean a table with 4 presets?
	// Cardinal Vowels has 5. Fricatives has 5. Nasals has 3. Full Sweep has 12.

	// Maybe they mean the TABLE selection itself?
	// "table being 0 to 50 for a 4 value set" -> 50 steps to select 4 tables.
	// 50 / 4 = 12.5.
	// Step 12 is Table 0. Step 13 is Table 1?
	// If the mapping is: tIdx = (val + offset) * 4 / range
	// 0-12 -> 0
	// 13-25 -> 1
	// 26-37 -> 2
	// 38-50 -> 3

	// Let's verify the EXACT boundaries for table selection in Q31.
	// tIdx = (((uint64_t)(tableIndexQ31 + 2147483648ll) * 4) >> 32)
	// 4 tables. Boundaries are at:
	// 0: [0, 2^30)     -> Q31: [-2^31, -2^30)
	// 1: [2^30, 2^31)  -> Q31: [-2^30, 0)
	// 2: [2^31, 3*2^30)-> Q31: [0, 2^30)
	// 3: [3*2^30, 2^32)-> Q31: [2^30, 2^31)

	// If the UI maps 0-50 to full Q31 range, it's about 12.5 steps per table.
	// Step 0-12: Table 0
	// Step 13-24: Table 1
	// Step 25-37: Table 2
	// Step 38-50: Table 3

	// That's actually pretty "clean" (12 or 13 steps each).

	// What if the "4 value set" is the PRESETS in a table?
	// If a table has 4 presets, boundaries are at morph = 0.0, 0.333, 0.666, 1.0.
	// 50 steps / 3 gaps = 16.66 steps per gap.
	// This is NOT clean. 16 or 17 steps.
}

TEST(FormantMappingResolutionTests, DetectTableSelectionOverlap) {
	// If the user meant the table selection is hard to hit...
	// Let's check if the 4 tables are evenly spaced in the 0-50 range.

	std::vector<int> tableCounts(4, 0);
	for (int i = 0; i <= 50; ++i) {
		q31_t val = (q31_t)((int64_t)i * 4294967295ll / 50 - 2147483648ll);
		uint32_t tIdx = (uint32_t)(((uint64_t)((int64_t)val + 2147483648ll) * 4) >> 32);
		if (tIdx >= 4)
			tIdx = 3;
		tableCounts[tIdx]++;
	}

	// counts:
	// T0: i=0..12 (13 steps)
	// T1: i=13..24 (12 steps)
	// T2: i=25..37 (13 steps)
	// T3: i=38..50 (13 steps)
	// Total = 51 steps. 13+12+13+13 = 51.
	// This is as even as it gets for 51 into 4.
}

TEST(FormantMappingResolutionTests, MorphInterpolationPrecision) {
	// "doesn't seem to work cleanly"
	// Maybe the float math in setConfig is losing precision at specific points?
	// float idxF = mNorm * (float)(table.numPresets - 1);
	// int32_t idxLo = (int32_t)idxF;
	// if (idxLo >= table.numPresets - 1) { idxLo = table.numPresets - 2; }
	// float frac = idxF - (float)idxLo;

	// If mNorm is exactly 1.0, idxF is exactly numPresets-1.
	// idxLo becomes numPresets-1.
	// The 'if' triggers and sets idxLo to numPresets-2.
	// frac becomes (numPresets-1) - (numPresets-2) = 1.0.
	// blended = a + 1.0 * (b - a) = b.
	// This is correct.

	// But what if mNorm is slightly LESS than 1.0?
	// Say numPresets = 5. mNorm = 0.99999.
	// idxF = 3.99996.
	// idxLo = 3.
	// frac = 0.99996.
	// Correct.

	// WAIT. Look at the clamp:
	// mNorm = std::clamp(mNorm, 0.f, 1.f);
	// If morph was INT32_MAX, mNorm is 1.0.

	// What if the table selection logic is what's "unclean"?
	// tableIndexQ31 is passed as a q31_t.
	// If the UI is sending 0 to 50, how is it converted to q31_t?
	// If it's just (val << 16) or something, it might not cover the full range.
}
