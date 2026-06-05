/*
 * Copyright © 2015-2023 Synthstrom Audible Limited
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
#include "dsp/filter/comb.h"
#include "dsp/filter/formant.h"
#include "dsp/filter/freq_shifter.h"
#include "dsp/filter/hpladder.h"
#include "dsp/filter/lpladder.h"
#include "dsp/filter/ott.h"
#include "dsp/filter/phaser.h"
#include "dsp/filter/prism.h"
#include "dsp/filter/svf.h"
#include "dsp/filter/vocoder.h"
#include "model/mod_controllable/filters/filter_config.h"
#include "util/fixedpoint.h"
#include <cstdint>

class Sound;

namespace deluge::dsp::filter {

union LowPass {
	LpLadderFilter ladder;
	SVFilter svf;
	FormantFilter formant;
	CombFilter comb;
	VocoderFilter vocoder;
	FreqShifterFilter freqShifter;
	PrismFilter prism;
	PhaserFilter phaser;
	OTTFilter ott;
	LowPass() {}
};

union HighPass {
	HpLadderFilter ladder;
	SVFilter svf;
	// Formant + Phaser are also accepted in the HPF slot (kHpfModes in filter_config.h).
	// Their state is small (~tens of bytes each), so adding them to the union doesn't grow
	// HighPass's footprint meaningfully — it stays dominated by the largest of these,
	// which is still HpLadderFilter / SVFilter, not the new entries. Comb is deliberately
	// NOT included: its 4 KB delay buffer would double the per-voice filter RAM, and
	// HIGH_TO_LOW routing with a Comb LPF already gives the equivalent signal chain.
	FormantFilter formant;
	PhaserFilter phaser;
	HighPass() {}
};

class FilterSet {
public:
	void reset();
	int32_t setConfig(q31_t lpfFrequency, q31_t lpfResonance, FilterMode lpfmode, q31_t lpfMorph, q31_t lpfFormantTable,
	                  q31_t hpfFrequency, q31_t hpfResonance, FilterMode hpfmode, q31_t hpfMorph, q31_t hpfFormantTable,
	                  q31_t filterGain, FilterRoute routing, bool adjustVolumeForHPFResonance,
	                  q31_t* overallOscAmplitude, uint32_t pitch = 0, int32_t modulatorBusIndex = -1,
	                  int32_t release = 0, int32_t audioModBusIndex = -1, int32_t audioModAmount = 0);

	void renderLong(q31_t* startSample, q31_t* endSample, int32_t numSamples, int32_t sampleIncrememt = 1);

	// expects to receive an interleaved stereo stream
	void renderLongStereo(q31_t* startSample, q31_t* endSample);

	// used to check whether the filter is used at all
	inline bool isLPFOn() { return LPFOn; }
	inline bool isHPFOn() { return HPFOn; }
	inline bool isOn() { return HPFOn || LPFOn; }

private:
	FilterMode lpfMode_;
	FilterMode lastLPFMode_;
	FilterMode hpfMode_;
	FilterMode lastHPFMode_;
	int32_t audioModBusIndex_ = -1;
	int32_t audioModAmount_ = 0;
	FilterRoute routing_;

	void renderLPFLong(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement = 1);
	void renderLPFLongStereo(q31_t* startSample, q31_t* endSample);
	void renderHPFLongStereo(q31_t* startSample, q31_t* endSample);
	void renderHPFLong(q31_t* startSample, q31_t* endSample, int32_t sampleIncrement = 1);

	// all filters share a state. This is fine since they just hold plain data and initialization is handled by
	// reset/configure calls.  This is faster than using a variant at the cost of not throwing on incorrect access.
	// However since there are no invariants to uphold, the worst case scenario is an audio glitch so whatever
	// This cuts 250 bytes from the size of this class, which is fairly significant since every voice has a filterset
	LowPass lpfilter;
	HighPass hpfilter;

	bool LPFOn;
	bool HPFOn;
};
} // namespace deluge::dsp::filter
