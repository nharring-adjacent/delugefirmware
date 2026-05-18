#include "gui/menu_item/value_scaling.h"
#include "definitions_cxx.hpp"
#include "modulation/arpeggiator_rhythms.h"

#include <cstdint>

int32_t computeCurrentValueForStandardMenuItem(int32_t value) {
	return (((int64_t)value + 2147483648) * kMaxMenuValue + 2147483648) >> 32;
}

int32_t computeCurrentValueForHalfPrecisionMenuItem(int32_t value) {
	return ((int64_t)value * (kMaxMenuValue * 2) + 2147483648) >> 32;
}

int32_t computeCurrentValueForPan(int32_t value) {
	return ((int64_t)value * (kMaxMenuRelativeValue * 2) + 2147483648) >> 32;
}

int32_t computeCurrentValueForUnsignedMenuItem(uint32_t value) {
	return ((int64_t)value * kMaxMenuValue + 2147483648) >> 32;
}

int32_t computeFinalValueForStandardMenuItem(int32_t value) {
	if (value == kMaxMenuValue) {
		return 2147483647;
	}
	else if (value == kMinMenuValue) {
		return -2147483648;
	}
	else {
		// (2147483648 / kMidMenuValue) == 85899345
		return (uint32_t)value * 85899345 - 2147483648;
	}
}

int32_t computeFinalValueForHalfPrecisionMenuItem(int32_t value) {
	// comp params and osc pulse width aren't set up for negative inputs
	if (value == kMaxMenuValue) {
		return 2147483647;
	}
	else if (value == kMinMenuValue) {
		return 0;
	}
	else {
		return (uint32_t)value * (2147483648 / kMidMenuValue) >> 1;
	}
}

int32_t computeFinalValueForPan(int32_t value) {
	if (value == kMaxMenuRelativeValue) {
		return 2147483647;
	}
	else if (value == kMinMenuRelativeValue) {
		return -2147483648;
	}
	else {
		return ((int32_t)value * (2147483648 / (kMaxMenuRelativeValue * 2)) * 2);
	}
}

uint32_t computeFinalValueForUnsignedMenuItem(int32_t value) {
	return (uint32_t)value * 85899345;
}

int32_t computeCurrentValueForTranspose(int32_t transpose, int32_t cents) {
	return transpose * 100 + cents;
}

void computeFinalValuesForTranspose(int32_t value, int32_t* transpose, int32_t* cents) {
	int32_t currentValue = value + 25600;
	int32_t semitones = (currentValue + 50) / 100;
	*cents = currentValue - semitones * 100;
	*transpose = semitones - 256;
}

int32_t computeCurrentValueForRhythmStandard(int32_t value) {
	return (((int64_t)value + 2147483648) * kMaxPresetArpRhythm + 2147483648) >> 32;
}

int32_t computeFinalValueForRhythmStandard(int32_t value) {
	if (value >= kMaxPresetArpRhythm) {
		return 2147483647;
	}
	else if (value <= 0) {
		return -2147483648;
	}
	else {
		// (UINT32_MAX + 1) / kMaxPresetArpRhythm, applied as the per-step quantum so that
		// the menu values 0..kMaxPresetArpRhythm map evenly across the int32 range.
		return (int64_t)value * (4294967296LL / kMaxPresetArpRhythm) - 2147483648;
	}
}

int32_t computeCurrentValueForRhythmUnsigned(uint32_t value) {
	return ((int64_t)value * kMaxPresetArpRhythm + 2147483648) >> 32;
}

uint32_t computeFinalValueForRhythmUnsigned(int32_t value) {
	if (value <= 0) {
		return 0;
	}
	if (value >= kMaxPresetArpRhythm) {
		return (uint32_t)((int64_t)kMaxPresetArpRhythm * (4294967296LL / kMaxPresetArpRhythm));
	}
	return (uint32_t)((int64_t)value * (4294967296LL / kMaxPresetArpRhythm));
}
