#pragma once

#include "definitions_cxx.hpp"

#include <cstdint>
#include <vector>

class Clip {
public:
	Clip(int id_ = -1) : id(id_) {}
	int id;
	ClipType type = ClipType::INSTRUMENT;
	bool deleted = false;
	uint8_t section = 0;
	void* output = nullptr;
};

class InstrumentClip : public Clip {
public:
	InstrumentClip(int id_ = -1) : Clip(id_) {}
	bool containsAnyNotes() { return hasNotes; }
	bool hasNotes = true;
	int32_t loopLength = 48;
	int32_t getLoopLength() const { return loopLength; }
};

class AudioClip : public Clip {};

class ClipArray {
public:
	Clip** getElementAddress(int32_t index) { return &data[index]; }
	Clip* getClipAtIndex(int32_t index) { return data[index]; }
	int32_t getNumElements() { return data.size(); }
	void deleteAtIndex(int32_t index) {
		for (int32_t i = index; i < data.size() - 1; i++) {
			data[i] = data[i + 1];
		}
		data.pop_back();
	}
	void clear() { data.clear(); }
	void push(Clip* clip) { data.push_back(clip); }
	int32_t getIndexForClip(Clip* clip) {
		for (int32_t i = 0; i < data.size(); i++) {
			if (data[i] == clip)
				return i;
		}
		return -1;
	}
	Error insertClipAtIndex(Clip* clip, int32_t index) {
		data.insert(data.begin() + index, clip);
		return Error::NONE;
	}

private:
	std::vector<Clip*> data;
};
