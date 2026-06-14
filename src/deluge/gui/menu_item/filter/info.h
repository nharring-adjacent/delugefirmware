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

#include "gui/menu_item/number.h"
#include "gui/ui/sound_editor.h"
#include "model/mod_controllable/filters/filter_config.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "modulation/patch/patch_cable_set.h"

namespace deluge::gui::menu_item::filter {

enum class FilterSlot : uint8_t {
	LPF,
	HPF,
};

enum class FilterParamType : uint8_t {
	FREQUENCY,
	RESONANCE,
	MORPH,
	MODE,
};

class FilterInfo {
public:
	FilterInfo(FilterSlot slot_, FilterParamType type_) : slot{slot_}, type{type_} {}
	::FilterMode getMode() const {
		if (slot == FilterSlot::LPF) {
			return soundEditor.currentModControllable->lpfMode;
		}
		else {
			return soundEditor.currentModControllable->hpfMode;
		}
	}
	int32_t getModeValue() const {
		if (slot == FilterSlot::HPF) {
			// Index into kHpfModes — used to live as `enum - kFirstHPFMode` but that only worked
			// when HPF-slot modes were contiguous in the enum. Now FORMANT/PHASER are HPF-eligible
			// without being adjacent to SVF_BAND/SVF_NOTCH/HPLADDER, so explicit lookup it is.
			FilterMode mode = soundEditor.currentModControllable->hpfMode;
			if (mode == FilterMode::OFF) {
				return kNumHPFModes; // Off is rendered last in the menu after all real modes.
			}
			for (int32_t i = 0; i < kNumHPFModes; ++i) {
				if (kHpfModes[i] == mode) {
					return i;
				}
			}
			return 0; // Saved patch had an HPF mode that's no longer accepted: fall back to first.
		}
		else {
			// Off is located past the HPFLadder, which isn't an option for the low pass filter (should it be?)
			int32_t selection = util::to_underlying(soundEditor.currentModControllable->lpfMode);
			return std::min(selection, kNumLPFModes);
		}
	}
	void setMode(int32_t value) const { setModeForModControllable(value, soundEditor.currentModControllable); }
	void setMode(::FilterMode mode) const {
		if (slot == FilterSlot::LPF) {
			soundEditor.currentModControllable->lpfMode = mode;
		}
		else {
			soundEditor.currentModControllable->hpfMode = mode;
		}
	}
	void setModeForModControllable(int32_t value, ModControllableAudio* modControllable) const {
		if (slot == FilterSlot::HPF) {
			// Past the end of the array is the "Off" menu entry.
			if (value >= kNumHPFModes) {
				modControllable->hpfMode = FilterMode::OFF;
			}
			else {
				modControllable->hpfMode = kHpfModes[value];
			}
		}
		else {
			// num lpf modes counts off but there's HPF modes in the middle
			if (value >= kNumLPFModes) {
				modControllable->lpfMode = FilterMode::OFF;
			}
			else {
				modControllable->lpfMode = static_cast<FilterMode>(value);
			}
		}
	}
	void setModeForModControllable(::FilterMode mode, ModControllableAudio* modControllable) const {
		if (slot == FilterSlot::LPF) {
			modControllable->lpfMode = mode;
		}
		else {
			modControllable->hpfMode = mode;
		}
	}
	FilterParamType getFilterParamType() const { return type; }
	FilterSlot getSlot() const { return slot; }
	/// Returns morphname for morph parameters, and the alt argument for others.
	[[nodiscard]] std::string_view getMorphNameOr(std::string_view alt, bool shortName = false) const {
		if (type == FilterParamType::MORPH) {
			using enum l10n::String;
			auto filt = dsp::filter::SpecificFilter(getMode());
			return l10n::getView(filt.getMorphName(shortName));
		}
		return alt;
	}
	[[nodiscard]] bool isMorphable() const {
		auto filter = dsp::filter::SpecificFilter(getMode());
		switch (filter.getFamily()) {
		case dsp::filter::FilterFamily::SVF:
		case dsp::filter::FilterFamily::FORMANT:
		case dsp::filter::FilterFamily::COMB:
		case dsp::filter::FilterFamily::PHASER:
			return true;
		default:
			return false;
		}
	}

	bool isOn() const { return getMode() != ::FilterMode::OFF; }

private:
	FilterSlot slot;
	FilterParamType type;
};

static_assert(sizeof(FilterInfo) <= 4);

} // namespace deluge::gui::menu_item::filter
