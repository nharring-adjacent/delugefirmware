/*
 * Copyright (c) 2026 Synthstrom Audible Limited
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
#include "gui/menu_item/filter/info.h"
#include "gui/menu_item/selection.h"
#include "gui/ui/sound_editor.h"
#include "gui/views/automation_view.h"
#include "gui/views/view.h"
#include "model/instrument/kit.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "model/model_stack.h"
#include "modulation/params/param_set.h"
#include "processing/sound/sound_drum.h"

namespace deluge::gui::menu_item::filter {
class FormantTable final : public Selection {
public:
	FormantTable(l10n::String name, int32_t newP, FilterSlot slot) : Selection(name), param_{newP}, slot_{slot} {}

	bool isRelevant(ModControllableAudio* modControllable, int32_t /*whichThing*/) override {
		FilterMode currentMode = (slot_ == FilterSlot::LPF) ? modControllable->lpfMode : modControllable->hpfMode;
		return currentMode == FilterMode::FORMANT;
	}

	void readCurrentValue() override {
		q31_t val = soundEditor.currentParamManager->getUnpatchedParamSet()->getValue(param_);
		uint64_t val64 = (uint64_t)((int64_t)val + 2147483648ll);
		int32_t tIdx = (int32_t)((val64 * 4) >> 32);
		if (tIdx >= 4)
			tIdx = 3;
		setValue(tIdx);
	}

	void writeCurrentValue() override {
		// Map 0-3 index to Q31.
		static constexpr q31_t centers[4] = {-1610612736, -536870912, 536870912, 1610612736};
		int32_t index = std::clamp<int32_t>(getValue(), 0, 3);
		q31_t val = centers[index];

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
		return {
		    l10n::getView(l10n::String::STRING_FOR_VOWELS),
		    l10n::getView(l10n::String::STRING_FOR_FRICATIVES),
		    l10n::getView(l10n::String::STRING_FOR_NASALS),
		    l10n::getView(l10n::String::STRING_FOR_FULL_SWEEP),
		};
	}

private:
	void updateParamValue(ModelStackWithAutoParam* modelStackWithParam, int32_t value) {
		modelStackWithParam->autoParam->setCurrentValueInResponseToUserInput(value, modelStackWithParam);

		// send midi follow feedback
		int32_t knobPos = modelStackWithParam->paramCollection->paramValueToKnobPos(value, modelStackWithParam);
		view.sendMidiFollowFeedback(modelStackWithParam, knobPos);

		if (getRootUI() == &automationView) {
			int32_t p = modelStackWithParam->paramId;
			modulation::params::Kind kind = modelStackWithParam->paramCollection->getParamKind();
			automationView.possiblyRefreshAutomationEditorGrid(getCurrentClip(), kind, p);
		}
	}

	int32_t param_;
	FilterSlot slot_;
};
} // namespace deluge::gui::menu_item::filter
