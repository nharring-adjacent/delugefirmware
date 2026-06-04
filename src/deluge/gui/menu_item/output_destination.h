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
#include "gui/menu_item/toggle.h"
#include "model/output.h"
#include "model/song/song.h"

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

private:
	Output::Destination mask_;
};

} // namespace deluge::gui::menu_item
