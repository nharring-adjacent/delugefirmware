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

#include "modulation/arp_flatten.h"
#include "modulation/arp_flatten_internal.h"

#include "definitions_cxx.hpp"
#include "model/action/action_logger.h"
#include "model/clip/clip_array.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/output.h"
#include "model/song/song.h"
#include "model/sync.h"
#include "modulation/arpeggiator.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"
#include "util/containers.h"

#include <algorithm>
#include <cstdint>

namespace deluge::modulation::arp_flatten {

namespace {

// One note-on or note-off boundary from a source-clip Note, used to feed the arpeggiator.
struct Edge {
	int32_t pos;
	bool isOn;
	int16_t noteCode;
	uint8_t velocity;
};

// Writes a single baked note into `clip`, creating its NoteRow if it does not exist yet.
void writeBakedNote(InstrumentClip* clip, ModelStackWithTimelineCounter* modelStack, int32_t pitch, int32_t pos,
                    int32_t length, int32_t velocity) {
	if (pitch < 0 || pitch > 127) {
		return;
	}
	bool scaleAltered = false;
	ModelStackWithNoteRow* modelStackWithNoteRow =
	    clip->getOrCreateNoteRowForYNote(pitch, modelStack, nullptr, &scaleAltered);
	NoteRow* noteRow = modelStackWithNoteRow->getNoteRowAllowNull();
	if (noteRow == nullptr) {
		return;
	}
	// attemptNoteAdd clamps length to the gap before the next note and drops silently on
	// overlap, so adjacent/duplicate baked notes can never corrupt the row.
	noteRow->attemptNoteAdd(pos, length, velocity, noteRow->getDefaultProbability(), noteRow->getDefaultIterance(),
	                        noteRow->getDefaultFill(modelStackWithNoteRow), modelStackWithNoteRow, nullptr);
}

} // namespace

deluge::l10n::String flattenArpToNewClip(InstrumentClip* srcClip, Song* song) {
	using deluge::l10n::String;

	if (srcClip == nullptr || song == nullptr) {
		return String::STRING_FOR_NO_NOTES;
	}

	// --- Validate -------------------------------------------------------------------------
	if (srcClip->output != nullptr && srcClip->output->type == OutputType::KIT) {
		return String::STRING_FOR_CANT_FLATTEN_KIT;
	}
	ArpeggiatorSettings* arpSettings = &srcClip->arpSettings;
	if (arpSettings->mode == ArpMode::OFF) {
		return String::STRING_FOR_ARP_IS_OFF;
	}
	// syncLevel 0 == free-running (audio-clocked); the bake only supports tick-synced arps.
	int32_t syncLevel = static_cast<int32_t>(arpSettings->syncLevel);
	if (syncLevel < 1 || syncLevel > 9) {
		return String::STRING_FOR_SYNCED_ONLY;
	}

	// Period length in ticks — mirrors ArpeggiatorBase::doTickForward().
	uint32_t ticksPerPeriod = 3u << (9 - syncLevel);
	if (arpSettings->syncType == SYNC_TYPE_TRIPLET) {
		ticksPerPeriod = ticksPerPeriod * 2 / 3;
	}
	else if (arpSettings->syncType == SYNC_TYPE_DOTTED) {
		ticksPerPeriod = ticksPerPeriod * 3 / 2;
	}
	if (ticksPerPeriod == 0) {
		return String::STRING_FOR_SYNCED_ONLY;
	}

	int32_t loopLength = srcClip->getLoopLength();
	if (loopLength <= 0) {
		return String::STRING_FOR_NO_NOTES;
	}

	// --- Build a timeline-sorted edge list from every source NoteRow ----------------------
	int32_t sourceNoteCount = 0;
	for (int32_t r = 0; r < srcClip->noteRows.getNumElements(); r++) {
		sourceNoteCount += srcClip->noteRows.getElement(r)->notes.getNumElements();
	}
	if (sourceNoteCount == 0) {
		return String::STRING_FOR_NO_NOTES;
	}

	deluge::vector<Edge> edges;
	// The clip's notes already reside in RAM, so an edge list (~one edge struct per note) is
	// strictly cheaper than the note data itself — no allocation-failure handling needed.
	edges.reserve(static_cast<size_t>(sourceNoteCount) * 2);
	for (int32_t r = 0; r < srcClip->noteRows.getNumElements(); r++) {
		NoteRow* noteRow = srcClip->noteRows.getElement(r);
		for (int32_t n = 0; n < noteRow->notes.getNumElements(); n++) {
			Note* note = noteRow->notes.getElement(n);
			int32_t startPos = note->pos;
			if (startPos < 0 || startPos >= loopLength) {
				continue;
			}
			// A note whose tail wraps the loop is clipped to release at the loop boundary;
			// the arp does not carry a held set across loop boundaries.
			int32_t endPos = std::min(note->pos + note->getLength(), loopLength);
			edges.push_back({startPos, true, noteRow->y, static_cast<uint8_t>(note->getVelocity())});
			edges.push_back({endPos, false, noteRow->y, 0});
		}
	}
	if (edges.empty()) {
		return String::STRING_FOR_NO_NOTES;
	}
	// At equal positions apply note-offs before note-ons, matching real playback:
	// InstrumentClip::processCurrentPos sends every note-off for a tick during its per-row
	// loop, then dispatches that tick's note-ons from the pending-note-on list afterwards.
	// A gapless chord change therefore briefly empties the arp's held set, restarting its
	// sequence — the bake reproduces that so the flattened clip matches live arp playback.
	std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
		if (a.pos != b.pos) {
			return a.pos < b.pos;
		}
		return !a.isOn && b.isOn;
	});

	// --- Create the destination clip (clone of the source, arp off, notes cleared) --------
	if (!song->sessionClips.ensureEnoughSpaceAllocated(1)) {
		return String::STRING_FOR_ERROR_INSUFFICIENT_RAM;
	}

	// Search for an available slot or an empty clip of the same instrument to "fill".
	auto target = findTargetSectionAndClipInternal<InstrumentClip, Song, Clip>(srcClip, song);

	char cloneStackMemory[MODEL_STACK_MAX_SIZE];
	ModelStackWithTimelineCounter* cloneStack =
	    setupModelStackWithSong(cloneStackMemory, song)->addTimelineCounter(srcClip);
	if (srcClip->clone(cloneStack) != Error::NONE) {
		return String::STRING_FOR_ERROR_INSUFFICIENT_RAM;
	}
	auto* newClip = static_cast<InstrumentClip*>(cloneStack->getTimelineCounter());

	int32_t srcLoopLength = srcClip->getLoopLength();
	int32_t targetLoopLength = (target.targetClip != nullptr) ? target.targetClip->getLoopLength() : srcLoopLength;
	newClip->loopLength = targetLoopLength;

	// The flattened clip plays as a plain note sequence — no arpeggiator.
	newClip->arpSettings.mode = ArpMode::OFF;
	newClip->arpSettings.updatePresetFromCurrentSettings();

	char destStackMemory[MODEL_STACK_MAX_SIZE];
	ModelStackWithTimelineCounter* destStack =
	    setupModelStackWithSong(destStackMemory, song)->addTimelineCounter(newClip);

	// The clone carries copies of the source chord notes; clear them so only the baked
	// arpeggiated sequence remains. Param automation is kept so the clip still sounds right.
	for (int32_t r = 0; r < newClip->noteRows.getNumElements(); r++) {
		NoteRow* noteRow = newClip->noteRows.getElement(r);
		ModelStackWithNoteRow* modelStackWithNoteRow =
		    destStack->addNoteRow(newClip->getNoteRowId(noteRow, r), noteRow);
		noteRow->clear(nullptr, modelStackWithNoteRow, /*clearAutomation=*/false, /*clearSequenceAndMPE=*/true);
	}

	if (target.targetClip != nullptr) {
		int32_t targetIndex = song->sessionClips.getIndexForClip(target.targetClip);
		newClip->section = target.targetClip->section;
		song->removeSessionClip(target.targetClip, targetIndex);
		song->sessionClips.insertClipAtIndex(newClip, targetIndex);
		song->deleteClipObject(target.targetClip, false, InstrumentRemoval::NONE);
	}
	else {
		newClip->section = target.finalSection;
		int32_t srcIndex = song->sessionClips.getIndexForClip(srcClip);
		int32_t insertIndex = (srcIndex >= 0) ? srcIndex + 1 : song->sessionClips.getNumElements();
		song->sessionClips.insertClipAtIndex(newClip, insertIndex);
	}

	// --- Simulate the arpeggiator and write the baked notes -------------------------------
	// Step settings: a local copy of the source's arp settings. For synth clips the
	// automatable params are refreshed from the param set, mirroring Sound::render().
	ArpeggiatorSettings sim;
	sim.cloneFrom(arpSettings);
	sim.flagForceArpRestart = false;

	bool isSynth = (srcClip->output != nullptr && srcClip->output->type == OutputType::SYNTH);
	ParamManagerForTimeline* paramManager = srcClip->getCurrentParamManager();
	UnpatchedParamSet* unpatchedParams = (paramManager != nullptr) ? paramManager->getUnpatchedParamSet() : nullptr;
	if (isSynth && unpatchedParams != nullptr) {
		sim.updateParamsFromUnpatchedParamSet(unpatchedParams);
	}

	// Gate threshold as a 24-bit fraction (mirrors ArpeggiatorBase::render()): the gate
	// value comes from the unpatched param set for synths, or directly from settings.gate
	// for MIDI/CV clips.
	uint32_t gateValue;
	if (isSynth && unpatchedParams != nullptr) {
		gateValue = static_cast<uint32_t>(unpatchedParams->getValue(params::UNPATCHED_ARP_GATE)) + 2147483648u;
	}
	else {
		gateValue = static_cast<uint32_t>(sim.gate) + 2147483648u;
	}
	uint32_t gateThreshold24 = gateValue >> 8; // 0 .. (1 << 24) - 1

	Arpeggiator arp;
	arp.bakeMode = true; // suppress noteOn()'s immediate switchNoteOn(); step only via ticks
	ArpReturnInstruction instruction;
	int16_t zeroMpe[kNumExpressionDimensions] = {};

	// If the target clip is longer than the source, we repeat the source notes (edges) to
	// fill the destination. Arp state continues across loop boundaries.
	if (targetLoopLength > srcLoopLength) {
		size_t baseEdgeCount = edges.size();
		for (int32_t offset = srcLoopLength; offset < targetLoopLength; offset += srcLoopLength) {
			for (size_t i = 0; i < baseEdgeCount; i++) {
				Edge e = edges[i];
				e.pos += offset;
				if (e.pos < targetLoopLength) {
					edges.push_back(e);
				}
			}
		}
		// Since we clipped source notes at srcLoopLength, appending shifted copies in
		// loop order results in an already-sorted edge list.
	}

	size_t edgeIndex = 0;
	for (int32_t p = 0; p < targetLoopLength; p += static_cast<int32_t>(ticksPerPeriod)) {
		// Sync the arp's held-note set to everything sounding at tick p.
		while (edgeIndex < edges.size() && edges[edgeIndex].pos <= p) {
			const Edge& edge = edges[edgeIndex++];
			if (edge.isOn) {
				arp.noteOn(&sim, edge.noteCode, edge.velocity, &instruction, MIDI_CHANNEL_NONE, zeroMpe);
			}
			else {
				arp.noteOff(&sim, edge.noteCode, &instruction);
			}
		}

		instruction.arpNoteOn = nullptr;
		arp.doTickForward(&sim, &instruction, static_cast<uint32_t>(p), false);
		if (instruction.arpNoteOn == nullptr) {
			continue; // a rest, or this step suppressed by rhythm/probability
		}

		// Ratchet: emit N evenly-spaced sub-notes within the period, all at the step's
		// pitch(es). N is clamped so a sub-note is never shorter than one tick.
		uint32_t ratchetCount = arp.isRatchetActive() ? arp.getRatchetNotesCount() : 1u;
		ratchetCount = std::clamp<uint32_t>(ratchetCount, 1u, ticksPerPeriod);
		uint32_t subPeriod = ticksPerPeriod / ratchetCount; // >= 1

		int32_t noteLength = static_cast<int32_t>((static_cast<uint64_t>(subPeriod) * gateThreshold24) >> 24);
		noteLength = std::clamp<int32_t>(noteLength, 1, std::max<int32_t>(1, static_cast<int32_t>(subPeriod) - 1));

		ArpNote* arpNote = instruction.arpNoteOn;
		for (uint32_t k = 0; k < ratchetCount; k++) {
			int32_t subPos = p + static_cast<int32_t>(k * subPeriod);
			if (subPos >= targetLoopLength) {
				break;
			}
			for (uint32_t v = 0; v < ARP_MAX_INSTRUCTION_NOTES; v++) {
				int16_t code = arpNote->noteCodeOnPostArp[v];
				if (code == ARP_NOTE_NONE) {
					continue;
				}
				writeBakedNote(newClip, destStack, code, subPos, noteLength, arpNote->velocity);
			}
		}
	}

	// Clip creation is intentionally non-undoable in this codebase (see
	// SessionView::createNewInstrumentClip); drop the now-stale undo history rather than
	// leave logs that reference pre-creation song state.
	actionLogger.deleteAllLogs();

	return String::EMPTY_STRING;
}

} // namespace deluge::modulation::arp_flatten
