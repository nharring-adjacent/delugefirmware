/*
 * Copyright (c) 2014-2023 Synthstrom Audible Limited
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
#include "gui/l10n/l10n.h"
#include "gui/menu_item/filter/info.h"
#include "gui/menu_item/selection.h"
#include "gui/ui/sound_editor.h"
#include "model/instrument/kit.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "processing/sound/sound.h"
#include "processing/sound/sound_drum.h"
#include "util/misc.h"

namespace deluge::gui::menu_item::filter {

class FilterModeSelection final : public Selection {
public:
	FilterModeSelection(deluge::l10n::String newName, deluge::l10n::String newTitle, FilterSlot slot_)
	    : Selection{newName, newTitle}, info{slot_, FilterParamType::MODE} {}

	void readCurrentValue() override {
		FilterMode current = info.getMode();
		auto available = getAvailableModes();
		for (size_t i = 0; i < available.size(); ++i) {
			if (available[i] == current) {
				this->setValue(i);
				return;
			}
		}
		this->setValue(available.size() - 1); // Default to OFF if not found
	}

	bool usesAffectEntire() override { return true; }

	void writeCurrentValue() override {
		auto available = getAvailableModes();
		int32_t val = this->getValue();
		if (val >= 0 && val < (int32_t)available.size()) {
			FilterMode mode = available[val];

			// If affect-entire button held, do whole kit
			if (currentUIMode == UI_MODE_HOLDING_AFFECT_ENTIRE_IN_SOUND_EDITOR && soundEditor.editingKitRow()) {
				Kit* kit = getCurrentKit();

				for (Drum* thisDrum = kit->firstDrum; thisDrum != nullptr; thisDrum = thisDrum->next) {
					if (thisDrum->type == DrumType::SOUND) {
						auto* soundDrum = static_cast<SoundDrum*>(thisDrum);
						info.setModeForModControllable(mode, soundDrum);
					}
				}
			}
			// Or, the normal case of just one sound
			else {
				info.setMode(mode);
			}
		}
	}

	bool wrapAround() override { return display->have7SEG(); }

	deluge::vector<std::string_view> getOptions(OptType optType) override {
		bool shortOpt = optType == OptType::SHORT;
		auto available = getAvailableModes();
		deluge::vector<std::string_view> options;
		for (auto mode : available) {
			options.push_back(getModeName(mode, shortOpt));
		}
		return options;
	}

private:
	FilterInfo info;

	deluge::vector<FilterMode> getAvailableModes() {
		if (info.getSlot() == FilterSlot::HPF) {
			deluge::vector<FilterMode> modes(kHpfModes, kHpfModes + kNumHPFModes);
			modes.push_back(FilterMode::OFF);
			return modes;
		}

		deluge::vector<FilterMode> modes = {
		    FilterMode::TRANSISTOR_12DB,
		    FilterMode::TRANSISTOR_24DB,
		    FilterMode::TRANSISTOR_24DB_DRIVE,
		    FilterMode::FORMANT,
		    FilterMode::COMB,
		};

		bool busActive = false;
		if (soundEditor.currentModControllable && soundEditor.currentModControllable->isSound()) {
			Sound* sound = static_cast<Sound*>(soundEditor.currentModControllable);
			for (int i = 0; i < kNumSources; i++) {
				if (sound->sources[i].oscType >= OscType::BUS_A && sound->sources[i].oscType <= OscType::BUS_D) {
					busActive = true;
					break;
				}
			}
		}

		if (busActive) {
			modes.push_back(FilterMode::TUNED_COMB);
			modes.push_back(FilterMode::RESONATOR);
			modes.push_back(FilterMode::VOCODER);
			modes.push_back(FilterMode::FREQ_SHIFTER);
			modes.push_back(FilterMode::PRISM);
			modes.push_back(FilterMode::OTT);
		}

		modes.push_back(FilterMode::PHASER);
		modes.push_back(FilterMode::SVF_BAND);
		modes.push_back(FilterMode::SVF_NOTCH);
		modes.push_back(FilterMode::OFF);
		return modes;
	}

	std::string_view getModeName(FilterMode mode, bool shortOpt) {
		using enum l10n::String;
		switch (mode) {
		case FilterMode::TRANSISTOR_12DB:
			return l10n::getView(shortOpt ? STRING_FOR_12DB_LADDER_SHORT : STRING_FOR_12DB_LADDER);
		case FilterMode::TRANSISTOR_24DB:
			return l10n::getView(shortOpt ? STRING_FOR_24DB_LADDER_SHORT : STRING_FOR_24DB_LADDER);
		case FilterMode::TRANSISTOR_24DB_DRIVE:
			return l10n::getView(STRING_FOR_DRIVE);
		case FilterMode::FORMANT:
			return l10n::getView(shortOpt ? STRING_FOR_FORMANT_SHORT : STRING_FOR_FORMANT);
		case FilterMode::COMB:
			return l10n::getView(shortOpt ? STRING_FOR_COMB_SHORT : STRING_FOR_COMB);
		case FilterMode::TUNED_COMB:
			return l10n::getView(shortOpt ? STRING_FOR_TCOM_SHORT : STRING_FOR_TUNED_COMB);
		case FilterMode::RESONATOR:
			return l10n::getView(shortOpt ? STRING_FOR_RESN_SHORT : STRING_FOR_RESONATOR);
		case FilterMode::VOCODER:
			return l10n::getView(shortOpt ? STRING_FOR_VOCO_SHORT : STRING_FOR_VOCODER);
		case FilterMode::FREQ_SHIFTER:
			return l10n::getView(shortOpt ? STRING_FOR_FRQS_SHORT : STRING_FOR_FREQ_SHIFTER);
		case FilterMode::PRISM:
			return l10n::getView(shortOpt ? STRING_FOR_PRSM_SHORT : STRING_FOR_PRISM);
		case FilterMode::PHASER:
			return l10n::getView(shortOpt ? STRING_FOR_PHASER_SHORT : STRING_FOR_PHASER);
		case FilterMode::OTT:
			return l10n::getView(STRING_FOR_MULTIBAND_COMP);
		case FilterMode::SVF_BAND:
			return l10n::getView(shortOpt ? STRING_FOR_SVF_BAND_SHORT : STRING_FOR_SVF_BAND);
		case FilterMode::SVF_NOTCH:
			return l10n::getView(shortOpt ? STRING_FOR_SVF_NOTCH_SHORT : STRING_FOR_SVF_NOTCH);
		case FilterMode::HPLADDER:
			return l10n::getView(shortOpt ? STRING_FOR_12DB_LADDER_SHORT : STRING_FOR_HPLADDER);
		case FilterMode::OFF:
			return l10n::getView(STRING_FOR_OFF);
		}
		return "";
	}
};

} // namespace deluge::gui::menu_item::filter
