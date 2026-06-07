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

#include "gui/ui/keyboard/layout.h"
#include "model/mod_controllable/filters/filter_config.h"

namespace deluge::gui::ui::keyboard::layout {

class KeyboardLayoutProcessor : public KeyboardLayout {
public:
	KeyboardLayoutProcessor() {}
	~KeyboardLayoutProcessor() override {}

	void evaluatePads(PressedPad presses[kMaxNumKeyboardPadPresses]) override;
	void handleVerticalEncoder(int32_t offset) override {}
	void handleHorizontalEncoder(int32_t offset, bool shiftEnabled, PressedPad presses[kMaxNumKeyboardPadPresses],
	                             bool encoderPressed = false) override {}
	void precalculate() override;

	void renderPads(RGB image[][kDisplayWidth + kSideBarWidth]) override;
	ActionResult timerCallback() override;

	l10n::String name() override { return l10n::String::STRING_FOR_KEYBOARD_LAYOUT_PROCESSOR; }

	// This layout is ONLY available if the track is using a compatible processor (OTT or VOCODER)
	bool supportsInstrument() override;
	bool supportsKit() override { return false; }
	RequiredScaleMode requiredScaleMode() override { return RequiredScaleMode::Disabled; }

private:
	// We don't really use NoteState here, but we could if we wanted to trigger notes too.
};

}; // namespace deluge::gui::ui::keyboard::layout
