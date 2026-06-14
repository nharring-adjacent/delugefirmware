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
#include "gui/views/automation_view.h"
#include "gui/views/view.h"
#include "model/instrument/kit.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "model/model_stack.h"
#include "modulation/params/param_set.h"
#include "processing/sound/sound.h"
#include "processing/sound/sound_drum.h"
#include "processing/source.h"

namespace deluge::gui::menu_item::osc::source {

class CzShapeSelection final : public menu_item::Selection, public FormattedTitle {
public:
	CzShapeSelection(l10n::String name, l10n::String title_format_str, uint8_t source_id)
	    : Selection(name), FormattedTitle(title_format_str, source_id + 1), sourceId_{source_id} {
		param_ = (sourceId_ == 0) ? modulation::params::UNPATCHED_CZ_SHAPE_0 : modulation::params::UNPATCHED_CZ_SHAPE_1;
	}

	[[nodiscard]] std::string_view getTitle() const override { return FormattedTitle::title(); }

	void readCurrentValue() override {
		q31_t val = soundEditor.currentParamManager->getUnpatchedParamSet()->getValue(param_);
		uint64_t val64 = (uint64_t)((int64_t)val + 2147483648ll);
		int32_t sIdx = (int32_t)((val64 * kNumCzShapes) >> 32);
		if (sIdx >= kNumCzShapes)
			sIdx = kNumCzShapes - 1;
		setValue(sIdx);
	}

	void writeCurrentValue() override {
		// Map 0-N index to Q31 centers.
		q31_t val = (q31_t)((((uint64_t)getValue() << 32) + (1ull << 31)) / kNumCzShapes - 2147483648ll);

		// If affect-entire button held, do whole kit
		if (currentUIMode == UI_MODE_HOLDING_AFFECT_ENTIRE_IN_SOUND_EDITOR && soundEditor.editingKitRow()) {
			Kit* kit = getCurrentKit();
			for (Drum* thisDrum = kit->firstDrum; thisDrum != nullptr; thisDrum = thisDrum->next) {
				if (thisDrum->type == DrumType::SOUND) {
					auto* soundDrum = static_cast<SoundDrum*>(thisDrum);

					char modelStackMemory[MODEL_STACK_MAX_SIZE];
					ModelStackWithAutoParam* modelStackWithParam =
					    getModelStackFromSoundDrum(modelStackMemory, soundDrum)->getUnpatchedAutoParamFromId(param_);
					updateParamValue(modelStackWithParam, val);
				}
			}
		}
		// Or, the normal case of just one sound
		else {
			char modelStackMemory[MODEL_STACK_MAX_SIZE];
			ModelStackWithAutoParam* modelStackWithParam =
			    soundEditor.getCurrentModelStack(modelStackMemory)->getUnpatchedAutoParamFromId(param_);
			updateParamValue(modelStackWithParam, val);
		}
	}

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
	void updateParamValue(ModelStackWithAutoParam* modelStackWithParam, int32_t value) {
		modelStackWithParam->autoParam->setCurrentValueInResponseToUserInput(value, modelStackWithParam);

		// send midi follow feedback
		int32_t knobPos = modelStackWithParam->paramCollection->paramValueToKnobPos(value, modelStackWithParam);
		::view.sendMidiFollowFeedback(modelStackWithParam, knobPos);

		if (getRootUI() == &::automationView) {
			int32_t p = modelStackWithParam->paramId;
			modulation::params::Kind kind = modelStackWithParam->paramCollection->getParamKind();
			::automationView.possiblyRefreshAutomationEditorGrid(getCurrentClip(), kind, p);
		}
	}

	uint8_t sourceId_;
	int32_t param_;
};

} // namespace deluge::gui::menu_item::osc::source
