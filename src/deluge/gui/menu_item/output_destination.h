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
#include "gui/menu_item/selection.h"
#include "model/output.h"
#include "model/song/song.h"

namespace deluge::gui::menu_item {
class OutputDestinationSelection final : public Selection {
public:
	using Selection::Selection;
	void readCurrentValue() override {
		uint8_t d = getCurrentOutput()->destinations;
		if (d & Output::BUS_A)
			this->setValue(1);
		else if (d & Output::BUS_B)
			this->setValue(2);
		else if (d & Output::BUS_C)
			this->setValue(3);
		else if (d & Output::BUS_D)
			this->setValue(4);
		else
			this->setValue(0); // MASTER
	}
	void writeCurrentValue() override {
		int32_t val = this->getValue();
		uint8_t d = 0;
		switch (val) {
		case 0:
			d = Output::MASTER;
			break;
		case 1:
			d = Output::BUS_A;
			break;
		case 2:
			d = Output::BUS_B;
			break;
		case 3:
			d = Output::BUS_C;
			break;
		case 4:
			d = Output::BUS_D;
			break;
		}
		getCurrentOutput()->destinations = d;
		getCurrentInstrument()->beenEdited();
	}

	deluge::vector<std::string_view> getOptions(OptType optType) override {
		(void)optType;
		return {
		    "MASTER", "BUS A", "BUS B", "BUS C", "BUS D",
		};
	}
};
} // namespace deluge::gui::menu_item
