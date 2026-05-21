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

#include "gui/l10n/strings.h"

class InstrumentClip;
class Song;

namespace deluge::modulation::arp_flatten {

/// Bakes the arpeggiated output of `srcClip` into a brand-new InstrumentClip on the same
/// Output, with the arpeggiator disabled. The arpeggiator is stepped offline across the
/// source clip's length, and every note it would play is written into the new clip as a
/// literal Note. The source clip is left untouched.
///
/// Returns `deluge::l10n::String::EMPTY_STRING` on success. On failure returns an l10n
/// string explaining why (arp off, not synced, kit clip, no notes, out of RAM); the caller
/// should display it as a popup.
deluge::l10n::String flattenArpToNewClip(InstrumentClip* srcClip, Song* song);

} // namespace deluge::modulation::arp_flatten
