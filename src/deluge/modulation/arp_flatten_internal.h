#pragma once

#include "definitions_cxx.hpp"

namespace deluge::modulation::arp_flatten {

/**
 * Common logic to find the next available section for a track, or an existing empty clip.
 * Works with both real objects and mocks that provide the following interface:
 * - song->sessionClips.getNumElements()
 * - song->sessionClips.getClipAtIndex(i)
 * - clip->output
 * - clip->section
 * - clip->type (must support comparison with ClipType::INSTRUMENT)
 * - clip->containsAnyNotes()
 */
template <typename TInstrumentClip, typename TSong, typename TClip>
auto findTargetSectionAndClipInternal(TInstrumentClip* srcClip, TSong* song) {
	struct Result {
		TInstrumentClip* targetClip = nullptr;
		uint8_t finalSection = 0;
	} result;

	uint8_t candidateSection = static_cast<uint8_t>((srcClip->section + 1) % kMaxNumSections);
	while (candidateSection != srcClip->section) {
		bool slotOccupied = false;
		TInstrumentClip* emptyClipInSlot = nullptr;

		for (int32_t c = 0; c < song->sessionClips.getNumElements(); c++) {
			TClip* existingClip = song->sessionClips.getClipAtIndex(c);
			if (existingClip->output == srcClip->output && existingClip->section == candidateSection) {
				if (existingClip->type == ClipType::INSTRUMENT
				    && !((TInstrumentClip*)existingClip)->containsAnyNotes()) {
					emptyClipInSlot = static_cast<TInstrumentClip*>(existingClip);
				}
				else {
					slotOccupied = true;
				}
				break;
			}
		}

		if (emptyClipInSlot != nullptr) {
			result.targetClip = emptyClipInSlot;
			break;
		}
		if (!slotOccupied) {
			result.finalSection = candidateSection;
			break;
		}
		candidateSection = static_cast<uint8_t>((candidateSection + 1) % kMaxNumSections);
	}
	return result;
}

} // namespace deluge::modulation::arp_flatten
