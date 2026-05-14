/*
 * Copyright © 2026 Synthstrom Audible Limited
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
#include "gui/menu_item/formatted_title.h"
#include "gui/menu_item/selection.h"
#include "gui/ui/sound_editor.h"
#include "processing/sound/sound.h"
#include "processing/source.h"

namespace deluge::gui::menu_item::osc::source {

class CzShapeSelection final : public menu_item::Selection, public FormattedTitle {
public:
	CzShapeSelection(l10n::String name, l10n::String title_format_str, uint8_t source_id)
	    : Selection(name), FormattedTitle(title_format_str, source_id + 1), sourceId_{source_id} {}

	[[nodiscard]] std::string_view getTitle() const override { return FormattedTitle::title(); }

	void readCurrentValue() override {
		setValue(static_cast<int32_t>(soundEditor.currentSound->sources[sourceId_].czShape));
	}

	void writeCurrentValue() override { soundEditor.currentSound->sources[sourceId_].czShape = getValue<::CzShape>(); }

	deluge::vector<std::string_view> getOptions(OptType optType) override {
		(void)optType;
		using enum l10n::String;
		return {
		    l10n::getView(STRING_FOR_CZ_SAW),        //<
		    l10n::getView(STRING_FOR_CZ_SQUARE),     //<
		    l10n::getView(STRING_FOR_CZ_PULSE),      //<
		    l10n::getView(STRING_FOR_CZ_SINE_PULSE), //<
		    l10n::getView(STRING_FOR_CZ_RESO_SAW),   //<
		    l10n::getView(STRING_FOR_CZ_RESO_TRI),   //<
		    l10n::getView(STRING_FOR_CZ_RESO_TRAP),  //<
		};
	}

	bool isRelevant(ModControllableAudio* modControllable, int32_t whichThing) override {
		const auto sound = static_cast<Sound*>(modControllable);
		if (sound->getSynthMode() == SynthMode::FM) {
			return false;
		}
		return sound->sources[sourceId_].oscType == OscType::PHASE_DISTORTION;
	}

private:
	uint8_t sourceId_;
};

} // namespace deluge::gui::menu_item::osc::source
