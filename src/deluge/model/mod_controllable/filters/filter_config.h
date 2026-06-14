/*
 * Copyright © 2015-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "definitions_cxx.hpp"
#include "gui/l10n/strings.h"
#include "util/misc.h"

// non namespaced
enum class FilterMode {
	TRANSISTOR_12DB,
	TRANSISTOR_24DB,
	TRANSISTOR_24DB_DRIVE, // filter logic relies on ladders being first and contiguous
	FORMANT,               // LPF-slot only: vowels + fricatives (MORPH = vowel index)
	COMB,                  // LPF-slot only: feedback comb with damping (MORPH = damp)
	TUNED_COMB,            // LPF-slot only: pitch-tracking comb filter
	RESONATOR,             // LPF-slot only: resonator bank
	VOCODER,               // LPF-slot only: sidechained vocoder
	FREQ_SHIFTER,          // LPF-slot only: Bode frequency shifter
	PRISM,                 // LPF-slot only: harmonic prism (spectral dispersion)
	PHASER,                // LPF-slot only: 4-stage allpass cascade (MORPH = feedback)
	OTT,                   // LPF-slot only: multiband OTT compressor
	SVF_BAND,              // first HPF mode
	SVF_NOTCH,             // last LPF mode
	HPLADDER,
	OFF, // Keep last as a sentinel. Signifies that the filter is not on, used for filter reset logic
};
constexpr int32_t kNumFilterModes = util::to_underlying(FilterMode::OFF);
constexpr FilterMode kLastLadder = FilterMode::TRANSISTOR_24DB_DRIVE;
// Off is not an LPF mode but is used to reset filters
constexpr int32_t kNumLPFModes = util::to_underlying(FilterMode::SVF_NOTCH) + 1;
constexpr FilterMode lastLpfMode = FilterMode::SVF_NOTCH;

inline bool isBusProcessorMode(FilterMode mode) {
	return mode == FilterMode::OTT || mode == FilterMode::VOCODER || mode == FilterMode::PRISM
	       || mode == FilterMode::FREQ_SHIFTER || mode == FilterMode::COMB || mode == FilterMode::TUNED_COMB
	       || mode == FilterMode::RESONATOR;
}

// HPF slot accepted modes, in display order. Lookup-table replaces the old
// kFirstHPFMode arithmetic — that only worked while the HPF modes were contiguous in
// the FilterMode enum (SVF_BAND, SVF_NOTCH, HPLADDER at positions 6, 7, 8). FORMANT
// and PHASER live at LPF-region positions in the enum (3 and 5) for legacy patch
// compatibility, so slot membership now has to be tracked explicitly. To add/remove
// HPF modes, edit this array and the matching menu options list in
// gui/menu_item/filter/mode.h together.
constexpr FilterMode kHpfModes[] = {
    FilterMode::FORMANT,      //
    FilterMode::PHASER,       //
    FilterMode::FREQ_SHIFTER, //
    FilterMode::PRISM,        //
    FilterMode::SVF_BAND,     //
    FilterMode::SVF_NOTCH,    //
    FilterMode::HPLADDER,     //
};
constexpr int32_t kNumHPFModes = sizeof(kHpfModes) / sizeof(kHpfModes[0]);
constexpr FilterMode firstHPFMode = kHpfModes[0];
enum class FilterRoute {
	HIGH_TO_LOW,
	LOW_TO_HIGH,
	PARALLEL,
};

constexpr int32_t kNumFilterRoutes = util::to_underlying(FilterRoute::PARALLEL) + 1;

FilterRoute stringToFilterRoute(char const* string);
char const* filterRouteToString(FilterRoute route);

char const* lpfTypeToString(FilterMode lpfType);
FilterMode stringToLPFType(char const* string);

namespace deluge::dsp::filter {

enum class FilterFamily { LP_LADDER, FORMANT, COMB, PHASER, SVF, HP_LADDER, VOCODER, FREQ_SHIFTER, PRISM, OTT, NONE };
constexpr uint8_t kNumFamilies = 10;
enum LpLadderType { LP12, LP24, DRIVE };
constexpr uint8_t kNumLadders = 3;
enum FormantType { FORMANT_SINGLE };
constexpr uint8_t kNumFormants = 1;
enum CombType { COMB_SINGLE, TUNED, RESONATOR };
constexpr uint8_t kNumCombs = 3;
enum PhaserType { PHASER_SINGLE };
constexpr uint8_t kNumPhasers = 1;
enum SVFType { BAND, NOTCH };
constexpr uint8_t kNumSVF = 2;
enum HPFType { HP12 };
constexpr uint8_t kNumHPLadders = 1;
enum VocoderType { VOCODER_SINGLE };
constexpr uint8_t kNumVocoders = 1;
enum FreqShifterType { FREQ_SHIFTER_SINGLE };
constexpr uint8_t kNumFreqShifters = 1;
enum PrismType { PRISM_SINGLE };
constexpr uint8_t kNumPrisms = 1;
enum OTTType { OTT_SINGLE };
constexpr uint8_t kNumOTT = 1;

using specificFilterType = uint8_t;
// must match order of filter family declaration for indexing to work
constexpr uint8_t numForVariant[kNumFamilies] = {kNumLadders,   kNumFormants, kNumCombs,        kNumPhasers, kNumSVF,
                                                 kNumHPLadders, kNumVocoders, kNumFreqShifters, kNumPrisms,  kNumOTT};

/// A filters family (types which can all share an implementation for toggling) and specific type within that family
class SpecificFilter {
public:
	SpecificFilter() = default;
	/// Construct a filtertype from a mode
	SpecificFilter(FilterMode mode) {
		switch (mode) {
		case FilterMode::OFF:
			family = FilterFamily::NONE;
			type = LpLadderType::LP12;
			break;
		case FilterMode::HPLADDER:
			family = FilterFamily::HP_LADDER;
			type = HPFType::HP12;
			break;
		case FilterMode::SVF_BAND:
			family = FilterFamily::SVF;
			type = SVFType::BAND;
			break;
		case FilterMode::SVF_NOTCH:
			family = FilterFamily::SVF;
			type = SVFType::NOTCH;
			break;
		case FilterMode::TRANSISTOR_12DB:
			family = FilterFamily::LP_LADDER;
			type = LpLadderType::LP12;
			break;
		case FilterMode::TRANSISTOR_24DB:
			family = FilterFamily::LP_LADDER;
			type = LpLadderType::LP24;
			break;
		case FilterMode::TRANSISTOR_24DB_DRIVE:
			family = FilterFamily::LP_LADDER;
			type = LpLadderType::DRIVE;
			break;
		case FilterMode::FORMANT:
			family = FilterFamily::FORMANT;
			type = FormantType::FORMANT_SINGLE;
			break;
		case FilterMode::COMB:
		case FilterMode::TUNED_COMB:
		case FilterMode::RESONATOR:
			family = FilterFamily::COMB;
			if (mode == FilterMode::COMB)
				type = CombType::COMB_SINGLE;
			else if (mode == FilterMode::TUNED_COMB)
				type = CombType::TUNED;
			else if (mode == FilterMode::RESONATOR)
				type = CombType::RESONATOR;
			break;
		case FilterMode::VOCODER:
			family = FilterFamily::VOCODER;
			type = VocoderType::VOCODER_SINGLE;
			break;
		case FilterMode::FREQ_SHIFTER:
			family = FilterFamily::FREQ_SHIFTER;
			type = FreqShifterType::FREQ_SHIFTER_SINGLE;
			break;
		case FilterMode::PRISM:
			family = FilterFamily::PRISM;
			type = PrismType::PRISM_SINGLE;
			break;
		case FilterMode::OTT:
			family = FilterFamily::OTT;
			type = OTTType::OTT_SINGLE;
			break;
		case FilterMode::PHASER:
			family = FilterFamily::PHASER;
			type = PhaserType::PHASER_SINGLE;
			break;
		}
	}

	FilterFamily getFamily() { return family; }

	specificFilterType getType() { return type; }

	[[nodiscard]] l10n::String getMorphName(bool shortName = false) const {

		switch (family) {
		case FilterFamily::LP_LADDER:
			return l10n::String::STRING_FOR_DRIVE;
		case FilterFamily::HP_LADDER:
			return l10n::String::STRING_FOR_FM;
		case FilterFamily::SVF:
			return shortName ? l10n::String::STRING_FOR_MORPH_SHORT : l10n::String::STRING_FOR_MORPH;
		case FilterFamily::FORMANT:
			return shortName ? l10n::String::STRING_FOR_VOWEL_SHORT : l10n::String::STRING_FOR_VOWEL;
		case FilterFamily::COMB:
			return shortName ? l10n::String::STRING_FOR_DAMPING_SHORT : l10n::String::STRING_FOR_DAMPING;
		case FilterFamily::VOCODER:
			return shortName ? l10n::String::STRING_FOR_WARP_SHORT : l10n::String::STRING_FOR_WARP;
		case FilterFamily::PHASER:
			return shortName ? l10n::String::STRING_FOR_FEEDBACK_SHORT : l10n::String::STRING_FOR_FEEDBACK;
		default:
			return l10n::String::STRING_FOR_NONE;
		};
	};

	SpecificFilter& incrementMode() {
		type = (type + 1) % numForVariant[util::to_underlying(family)];
		return *this;
	}

	FilterMode toMode() {
		int32_t baseNum = util::to_underlying(family);
		int32_t base = 0;
		for (int32_t i = 0; i < baseNum; i++) {
			int32_t famNum = numForVariant[i];
			base += famNum;
		}
		return static_cast<FilterMode>(base + type);
	}

private:
	FilterFamily family;
	specificFilterType type;
};

} // namespace deluge::dsp::filter
