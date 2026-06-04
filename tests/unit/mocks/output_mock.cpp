#include "model/output.h"
#include "util/d_string.h"

String::~String() {
}

ClipInstanceVector::ClipInstanceVector() : OrderedResizeableArrayWith32bitKey(0) {
}

OrderedResizeableArrayWith32bitKey::OrderedResizeableArrayWith32bitKey(int32_t newElementSize,
                                                                       int32_t newMaxNumEmptySpacesToKeep,
                                                                       int32_t newNumExtraSpacesToAllocate)
    : OrderedResizeableArray(0, 0) {
}

OrderedResizeableArray::OrderedResizeableArray(int32_t newElementSize, int32_t keyNumBits, int32_t newKeyOffset,
                                               int32_t newMaxNumEmptySpacesToKeep, int32_t newNumExtraSpacesToAllocate)
    : ResizeableArray(0), keyMask(0), keyOffset(0), keyShiftAmount(0) {
}

ResizeableArray::ResizeableArray(int32_t newElementSize, int32_t newMaxNumEmptySpacesToKeep,
                                 int32_t newNumExtrarSpacesToAllocate)
    : maxNumEmptySpacesToKeep(0), numExtraSpacesToAllocate(0) {
	numElements = 0;
}

ResizeableArray::~ResizeableArray() {
}

Output::Output(OutputType newType) : type(newType), destinations(MASTER) {
	next = nullptr;
	mutedInArrangementMode = false;
	mutedInArrangementModeBeforeStemExport = false;
	exportStem = false;
	soloingInArrangementMode = false;
	inValidState = true;
	wasCreatedForAutoOverdub = false;
	armedForRecording = true;
}

Output::~Output() {
}

Clip* Output::getActiveClip() const {
	return nullptr;
}

void Output::setupWithoutActiveClip(ModelStack* modelStack) {
}

bool Output::setActiveClip(ModelStackWithTimelineCounter* modelStack, PgmChangeSend maySendMIDIPGMs) {
	return true;
}

Error Output::readFromFile(Deserializer& reader, Song* song, Clip* clip, int32_t readAutomationUpToPos) {
	return Error::NONE;
}

bool Output::readTagFromFile(Deserializer& reader, char const* tagName) {
	return false;
}

ParamManager* Output::getParamManager(Song* song) {
	return nullptr;
}

bool Output::writeDataToFile(Serializer& writer, Clip* clipForSavingOutputOnly, Song* song) {
	return false;
}
