/*
 * Copyright © 2024 Synthstrom Audible Limited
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
#include "gui/l10n/l10n.h"
#include "gui/l10n/strings.h"
#include "gui/menu_item/menu_item.h"
#include "hid/display/display.h"
#include "model/song/song.h"
#include "modulation/arp_flatten.h"

namespace deluge::gui::menu_item::arpeggiator {

/// One-shot action: bakes the current clip's arpeggiated chords into a brand-new clip that
/// plays the same sequence with the arpeggiator turned off.
class Flatten final : public MenuItem {
public:
	using MenuItem::MenuItem;

	MenuItem* selectButtonPress() override {
		InstrumentClip* clip = getCurrentInstrumentClip();
		deluge::l10n::String result = (clip != nullptr)
		                                  ? deluge::modulation::arp_flatten::flattenArpToNewClip(clip, currentSong)
		                                  : deluge::l10n::String::STRING_FOR_NO_NOTES;
		display->displayPopup(deluge::l10n::get(
		    result == deluge::l10n::String::EMPTY_STRING ? deluge::l10n::String::STRING_FOR_FLATTEN_ARP_DONE : result));
		return NO_NAVIGATION;
	}

	bool shouldEnterSubmenu() override { return false; }

	// Melodic clips only — kit arps use a separate code path the bake does not support.
	bool isRelevant(ModControllableAudio* modControllable, int32_t whichThing) override {
		return getCurrentOutputType() != OutputType::KIT;
	}
};

} // namespace deluge::gui::menu_item::arpeggiator
