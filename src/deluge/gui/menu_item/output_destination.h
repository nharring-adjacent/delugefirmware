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
#include "deluge/model/settings/runtime_feature_settings.h"
#include "gui/menu_item/toggle.h"
#include "model/output.h"
#include "model/song/song.h"
#include "processing/sound/sound.h"

namespace deluge::gui::menu_item {

/**
 * @brief A toggle for a specific output destination (Master, Bus A, etc.)
 */
class OutputRoutingToggle final : public Toggle {
public:
	OutputRoutingToggle(l10n::String name, Output::Destination mask) : Toggle(name), mask_(mask) {}

	void readCurrentValue() override { this->setValue((getCurrentOutput()->destinations & mask_) != 0); }

	void writeCurrentValue() override {
		if (this->getValue()) {
			getCurrentOutput()->destinations |= mask_;
		}
		else {
			// Prevent track from having NO destinations (otherwise it would be stuck in silence)
			// But allow it if there is at least one other destination.
			if ((getCurrentOutput()->destinations & ~mask_) != 0) {
				getCurrentOutput()->destinations &= ~mask_;
			}
			else {
				// Re-force the toggle to ON in the UI if it was the last destination
				this->setValue(true);
			}
		}
		getCurrentInstrument()->beenEdited();
	}

	bool isRelevant(ModControllableAudio* modControllable, int32_t whichThing) override {
		// Master is always relevant
		if (mask_ == Output::MASTER) {
			return true;
		}

		Output* output = getCurrentOutput();

		// Limit Kit Bus Routing
		if (runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::LimitKitBusRouting)) {
			if (output->type == OutputType::KIT) {
				return false;
			}
		}

		// Limit Sample Bus Routing
		if (runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::LimitSampleBusRouting)) {
			if (output->type == OutputType::AUDIO) {
				return false;
			}
			if (modControllable->isSound()) {
				Sound* sound = static_cast<Sound*>(modControllable);
				for (int i = 0; i < kNumSources; i++) {
					if (sound->sources[i].oscType == OscType::SAMPLE) {
						return false;
					}
				}
			}
		}

		return true;
	}

private:
	Output::Destination mask_;
};

/**
 * @brief A numeric control for a specific output send level (Master, Bus A, etc.)
 */
class OutputSendLevel final : public Integer {
public:
	OutputSendLevel(l10n::String name, int32_t destIdx, Output::Destination mask)
	    : Integer(name), destIdx_(destIdx), mask_(mask) {}

	void readCurrentValue() override {
		q31_t level = getCurrentOutput()->sendLevels[destIdx_];
		// Map q31_t (0 to ONE_Q31) to 0-50
		this->setValue((int32_t)(((int64_t)level * 50) >> 31));
	}

	void writeCurrentValue() override {
		// Map 0-50 to q31_t
		q31_t level = (q31_t)(((int64_t)this->getValue() << 31) / 50);
		getCurrentOutput()->sendLevels[destIdx_] = level;
		getCurrentInstrument()->beenEdited();
	}

	bool isRelevant(ModControllableAudio* modControllable, int32_t whichThing) override {
		// Only show level control if the destination is actually selected
		if (!(getCurrentOutput()->destinations & mask_)) {
			return false;
		}

		// Also check global performance limits
		if (mask_ != Output::MASTER) {
			Output* output = getCurrentOutput();
			if (runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::LimitKitBusRouting)
			    && output->type == OutputType::KIT) {
				return false;
			}
			if (runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::LimitSampleBusRouting)) {
				if (output->type == OutputType::AUDIO)
					return false;
				if (modControllable->isSound()) {
					Sound* sound = static_cast<Sound*>(modControllable);
					for (int i = 0; i < kNumSources; i++) {
						if (sound->sources[i].oscType == OscType::SAMPLE)
							return false;
					}
				}
			}
		}

		return true;
	}

protected:
	int32_t getMaxValue() const override { return 50; }

private:
	int32_t destIdx_;
	Output::Destination mask_;
};

} // namespace deluge::gui::menu_item
