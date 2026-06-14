#include "CppUTest/TestHarness.h"
#include "clip_mocks.h"
#include "modulation/arp_flatten_internal.h"
#include "song_mock.h"

using namespace deluge::modulation::arp_flatten;

TEST_GROUP(ArpFlattenTests) {
	Song song;
	InstrumentClip* srcClip;

	void setup() {
		song.clear();
		srcClip = new InstrumentClip(1);
		srcClip->section = 0;
		srcClip->output = (void*)0x1234;
		song.sessionClips.push(srcClip);
	}

	void teardown() {
		delete srcClip;
	}
};

TEST(ArpFlattenTests, findTarget_EmptySlot) {
	auto target = findTargetSectionAndClipInternal<InstrumentClip, Song, Clip>(srcClip, &song);
	CHECK(target.targetClip == nullptr);
	CHECK_EQUAL(1, target.finalSection);
}

TEST(ArpFlattenTests, findTarget_ExistingEmptyClip) {
	InstrumentClip* emptyClip = new InstrumentClip(2);
	emptyClip->section = 1;
	emptyClip->output = srcClip->output;
	emptyClip->hasNotes = false;
	song.sessionClips.push(emptyClip);

	auto target = findTargetSectionAndClipInternal<InstrumentClip, Song, Clip>(srcClip, &song);
	CHECK_EQUAL(emptyClip, target.targetClip);

	delete emptyClip;
}

TEST(ArpFlattenTests, findTarget_SkipOccupiedSlot) {
	InstrumentClip* occupiedClip = new InstrumentClip(2);
	occupiedClip->section = 1;
	occupiedClip->output = srcClip->output;
	occupiedClip->hasNotes = true;
	song.sessionClips.push(occupiedClip);

	auto target = findTargetSectionAndClipInternal<InstrumentClip, Song, Clip>(srcClip, &song);
	CHECK(target.targetClip == nullptr);
	CHECK_EQUAL(2, target.finalSection);

	delete occupiedClip;
}

TEST(ArpFlattenTests, findTarget_OtherInstrumentDoesNotOccupied) {
	InstrumentClip* otherClip = new InstrumentClip(2);
	otherClip->section = 1;
	otherClip->output = (void*)0x5678;
	otherClip->hasNotes = true;
	song.sessionClips.push(otherClip);

	auto target = findTargetSectionAndClipInternal<InstrumentClip, Song, Clip>(srcClip, &song);
	CHECK(target.targetClip == nullptr);
	CHECK_EQUAL(1, target.finalSection);

	delete otherClip;
}
