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
#include "gui/menu_item/selection.h"
#include "gui/ui/sound_editor.h"
#include "model/mod_controllable/filters/filter_config.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "processing/sound/sound.h"

namespace deluge::gui::menu_item::filter {

/**
 * @brief A menu item to select specific "Color Bass" processors (which are implemented as LPF modes).
 */
class ProcessorSelection final : public Selection {
public:
	using Selection::Selection;

	void readCurrentValue() override {
		FilterMode mode = soundEditor.currentModControllable->lpfMode;
		switch (mode) {
		case FilterMode::TUNED_COMB:
			setValue(1);
			break;
		case FilterMode::RESONATOR:
			setValue(2);
			break;
		case FilterMode::VOCODER:
			setValue(3);
			break;
		case FilterMode::FREQ_SHIFTER:
			setValue(4);
			break;
		case FilterMode::PRISM:
			setValue(5);
			break;
		case FilterMode::OTT:
			setValue(6);
			break;
		default:
			setValue(0); // OFF / Standard Filter
			break;
		}
	}

	void writeCurrentValue() override {
		int32_t val = this->getValue();
		FilterMode mode;
		switch (val) {
		case 1:
			mode = FilterMode::TUNED_COMB;
			break;
		case 2:
			mode = FilterMode::RESONATOR;
			break;
		case 3:
			mode = FilterMode::VOCODER;
			break;
		case 4:
			mode = FilterMode::FREQ_SHIFTER;
			break;
		case 5:
			mode = FilterMode::PRISM;
			break;
		case 6:
			mode = FilterMode::OTT;
			break;
		default:
			mode = FilterMode::TRANSISTOR_24DB; // Fall back to standard filter
			break;
		}

		if (soundEditor.currentModControllable->lpfMode != mode) {
			soundEditor.currentModControllable->lpfMode = mode;
			getCurrentInstrument()->beenEdited();
			// Kill voices to reset the filter union slot
			if (soundEditor.currentSound) {
				soundEditor.currentSound->killAllVoices();
			}
		}
	}

	deluge::vector<std::string_view> getOptions(OptType optType) override {
		(void)optType;
		using enum l10n::String;
		return {
		    "---", // None / Standard
		    l10n::getView(STRING_FOR_TUNED_COMB),
		    l10n::getView(STRING_FOR_RESONATOR),
		    l10n::getView(STRING_FOR_VOCODER),
		    l10n::getView(STRING_FOR_FREQ_SHIFTER),
		    l10n::getView(STRING_FOR_PRISM),
		    l10n::getView(STRING_FOR_MULTIBAND_COMP),
		};
	}

	bool isRelevant(ModControllableAudio* modControllable, int32_t whichThing) override {
		if (!modControllable->isSound()) {
			return false;
		}

		Sound* sound = static_cast<Sound*>(modControllable);

		// Always relevant if a processor is currently active (so user can turn it off)
		FilterMode currentMode = sound->lpfMode;
		if (currentMode == FilterMode::TUNED_COMB || currentMode == FilterMode::RESONATOR
		    || currentMode == FilterMode::VOCODER || currentMode == FilterMode::FREQ_SHIFTER
		    || currentMode == FilterMode::PRISM || currentMode == FilterMode::OTT) {
			return true;
		}

		// Otherwise, only relevant if monitoring a bus
		return (sound->sources[0].oscType >= OscType::BUS_A && sound->sources[0].oscType <= OscType::BUS_D)
		       || (sound->sources[1].oscType >= OscType::BUS_A && sound->sources[1].oscType <= OscType::BUS_D);
	}
};

} // namespace deluge::gui::menu_item::filter
