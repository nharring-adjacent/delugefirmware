/*
 * Copyright © 2026 Synthstrom Audible Limited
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

#include "processor.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui_timer_manager.h"
#include "model/song/song.h"
#include "model/voice/voice.h"
#include "modulation/params/param.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_instrument.h"
#include "timers_interrupts/timers_interrupts.h"

namespace params = deluge::modulation::params;

namespace deluge::gui::ui::keyboard::layout {

bool KeyboardLayoutProcessor::supportsInstrument() {
	if (soundEditor.currentModControllable && soundEditor.currentModControllable->isSound()) {
		Sound* sound = static_cast<Sound*>(soundEditor.currentModControllable);
		return sound->lpfMode == FilterMode::OTT || sound->lpfMode == FilterMode::VOCODER
		       || sound->lpfMode == FilterMode::PRISM || sound->lpfMode == FilterMode::FREQ_SHIFTER
		       || sound->lpfMode == FilterMode::COMB || sound->lpfMode == FilterMode::TUNED_COMB
		       || sound->lpfMode == FilterMode::RESONATOR;
	}
	return false;
}

void KeyboardLayoutProcessor::precalculate() {
	// Request initial UI update
	uiTimerManager.setTimer(TimerName::UI_SPECIFIC, 30);
}

ActionResult KeyboardLayoutProcessor::timerCallback() {
	// Re-arm timer for continuous animation
	uiTimerManager.setTimer(TimerName::UI_SPECIFIC, 30);
	keyboardScreen.requestRendering();
	return ActionResult::DEALT_WITH;
}

void KeyboardLayoutProcessor::renderPads(RGB image[][kDisplayWidth + kSideBarWidth]) {
	if (!soundEditor.currentModControllable || !soundEditor.currentModControllable->isSound()) {
		return;
	}

	Sound* sound = static_cast<Sound*>(soundEditor.currentModControllable);

	// Clear background
	for (int32_t x = 0; x < kDisplayWidth; ++x) {
		for (int32_t y = 0; y < kDisplayHeight; ++y) {
			image[y][x] = {0, 0, 0};
		}
	}

	// Get current parameter values for UI indicators (0..ONE_Q31 range)
	q31_t curRes = sound->paramFinalValues[util::to_underlying(params::LOCAL_LPF_RESONANCE)
	                                       - util::to_underlying(params::FIRST_GLOBAL)];
	q31_t curMorph = sound->paramFinalValues[util::to_underlying(params::LOCAL_LPF_MORPH)
	                                         - util::to_underlying(params::FIRST_GLOBAL)];
	q31_t curFreq =
	    sound
	        ->paramFinalValues[util::to_underlying(params::LOCAL_LPF_FREQ) - util::to_underlying(params::FIRST_GLOBAL)];

	// Snapshot state from the audio thread safely
	FilterMode activeMode = FilterMode::OFF;
	union Snapshot {
		struct {
			float in[3];
			float out[3];
		} ott;
		struct {
			float in[8];
			float out[8];
		} vocoder;
		float prismEnvs[8];
		q31_t combBuffer[512]; // We'll just copy one channel for visualization
		struct {
			uint32_t phase;
			q31_t mix;
		} fs;
	} snapshot{};

	ENTER_CRITICAL_SECTION();
	const Sound::ActiveVoice* targetVoice = nullptr;
	if (!sound->voices().empty()) {
		targetVoice = &sound->voices().back();
		activeMode = sound->lpfMode; // Current track mode

		// Verify voice is actually using this mode before snapshotting
		if (activeMode == FilterMode::OTT) {
			for (int i = 0; i < 3; i++) {
				snapshot.ott.in[i] = (*targetVoice)->filterSet.lpfilter.ott.getBandEnv(i);
				snapshot.ott.out[i] = (*targetVoice)->filterSet.lpfilter.ott.getBandOutLevel(i);
			}
		}
		else if (activeMode == FilterMode::VOCODER) {
			for (int i = 0; i < 8; i++) {
				// Vocoder input bands are the modulator (bus) levels
				snapshot.vocoder.in[i] = (float)((*targetVoice)->filterSet.lpfilter.vocoder.getBandEnv(i)) / ONE_Q31f;
				snapshot.vocoder.out[i] = (*targetVoice)->filterSet.lpfilter.vocoder.getBandOutLevel(i);
			}
		}
		else if (activeMode == FilterMode::PRISM) {
			for (int i = 0; i < 8; i++)
				snapshot.prismEnvs[i] = (*targetVoice)->filterSet.lpfilter.prism.getStageEnv(i);
		}
		else if (activeMode == FilterMode::TUNED_COMB || activeMode == FilterMode::RESONATOR) {
			// Fast copy of one channel's buffer
			memcpy(snapshot.combBuffer, (*targetVoice)->filterSet.lpfilter.comb.getBufferChunkMaxPtr(),
			       sizeof(snapshot.combBuffer));
		}
		else if (activeMode == FilterMode::FREQ_SHIFTER) {
			snapshot.fs.phase = (*targetVoice)->filterSet.lpfilter.freqShifter.getOscPhase();
			snapshot.fs.mix = (*targetVoice)->filterSet.lpfilter.freqShifter.getMorphMix();
		}
	}
	else {
		// No voice active, but we can still show bus levels for some modes if we're monitoring a bus
		activeMode = sound->lpfMode;
	}
	EXIT_CRITICAL_SECTION();

	if (activeMode == FilterMode::OTT) {
		// Draw 3 bands (Low, Mid, High)
		for (int b = 0; b < 3; ++b) {
			int xStart = b * 5;
			int xEnd = xStart + 4;

			// Input level (dry bus) - draw as a dimmed background
			float inEnv = snapshot.ott.in[b];
			float dbIn = 20.0f * std::log10(inEnv + 1e-12f);
			int32_t inRow = (int32_t)((dbIn + 60.0f) * 7.0f / 60.0f);
			inRow = std::clamp<int32_t>(inRow, 0, 7);

			for (int y = 0; y <= inRow; ++y) {
				for (int x = xStart; x <= xEnd; ++x) {
					image[7 - y][x] = {0, 20, 20}; // Dim Cyan
				}
			}

			// Output level (responds to Depth and Makeup Gain dials)
			float env = snapshot.ott.out[b];
			float dbEnv = 20.0f * std::log10(env + 1e-12f);
			int32_t envRow = (int32_t)((dbEnv + 60.0f) * 7.0f / 60.0f);
			envRow = std::clamp<int32_t>(envRow, 0, 7);

			// Draw output level (green)
			for (int y = 0; y <= envRow; ++y) {
				for (int x = xStart; x <= xEnd; ++x) {
					image[7 - y][x] = {0, 60, 0};
				}
			}

			// Threshold indicators (Hardcoded in DSP)
			image[7 - 5][xStart] = {100, 0, 0}; // Down thresh (Red)
			image[7 - 4][xStart] = {0, 0, 100}; // Up thresh (Blue)

			// Current Parameter Indicators (linked to dials)
			// Depth (Resonance) on left side of band
			int32_t resRow = (curRes * 7ULL) / ONE_Q31;
			image[7 - resRow][xStart + 1] = {255, 255, 255}; // White dot

			// Makeup Gain (Morph) on right side of band (OTT only applies makeup to High band [b=2] currently)
			if (b == 2) {
				int32_t morphRow = (curMorph * 7ULL) / ONE_Q31;
				image[7 - morphRow][xEnd] = {255, 200, 0}; // Gold dot
			}
		}
	}
	else if (activeMode == FilterMode::VOCODER) {
		// Vocoder has 8 bands
		for (int b = 0; b < 8; ++b) {
			int xStart = b * 2;
			int xEnd = xStart + 1;

			// Input modulator level (cyan background)
			float inEnv = snapshot.vocoder.in[b];
			float dbIn = 20.0f * std::log10(inEnv + 1e-12f);
			int32_t inRow = (int32_t)((dbIn + 60.0f) * 7.0f / 60.0f);
			inRow = std::clamp<int32_t>(inRow, 0, 7);

			for (int y = 0; y <= inRow; ++y) {
				image[7 - y][xStart] = {0, 30, 30}; // Dim Cyan
				image[7 - y][xEnd] = {0, 30, 30};
			}

			// Output level (responds to carrier and modulator)
			float env = snapshot.vocoder.out[b];
			float dbEnv = 20.0f * std::log10(env + 1e-12f);
			int32_t envRow = (int32_t)((dbEnv + 60.0f) * 7.0f / 60.0f);
			envRow = std::clamp<int32_t>(envRow, 0, 7);

			for (int y = 0; y <= envRow; ++y) {
				image[7 - y][xStart] = {0, 80, 80}; // Cyan
				image[7 - y][xEnd] = {0, 80, 80};
			}
		}
		// Morph Indicator (Release)
		int32_t mRow = (curMorph * 7ULL) / ONE_Q31;
		image[7 - mRow][kDisplayWidth - 1] = {255, 200, 0};
	}
	else if (activeMode == FilterMode::PRISM) {
		for (int b = 0; b < 8; ++b) {
			float env = snapshot.prismEnvs[b];
			float dbEnv = 20.0f * std::log10(env + 1e-12f);
			int32_t envRow = (int32_t)((dbEnv + 60.0f) * 7.0f / 60.0f);
			envRow = std::clamp<int32_t>(envRow, 0, 7);

			int xStart = b * 2;
			int xEnd = xStart + 1;

			for (int y = 0; y <= envRow; ++y) {
				RGB color = {(uint8_t)(b * 30), (uint8_t)(100 - b * 10), (uint8_t)(255 - b * 30)};
				image[7 - y][xStart] = color;
				image[7 - y][xEnd] = color;
			}
		}
		// Indicators
		int32_t mRow = (curMorph * 7ULL) / ONE_Q31;
		int32_t rCol = (curRes * 15ULL) / ONE_Q31;
		image[7 - mRow][rCol] = {255, 255, 255};
	}
	else if (activeMode == FilterMode::TUNED_COMB || activeMode == FilterMode::RESONATOR) {
		for (int x = 0; x < 16; ++x) {
			int startIdx = x * 32;
			int endIdx = startIdx + 32;
			q31_t maxVal = 0;
			for (int i = startIdx; i < endIdx; ++i) {
				q31_t v = std::abs(snapshot.combBuffer[i]);
				if (v > maxVal)
					maxVal = v;
			}
			float chunkMax = (float)maxVal / ONE_Q31f;
			float dbEnv = 20.0f * std::log10(chunkMax + 1e-12f);
			int32_t maxRow = (int32_t)((dbEnv + 60.0f) * 7.0f / 60.0f);
			maxRow = std::clamp<int32_t>(maxRow, 0, 7);

			for (int y = 0; y <= maxRow; ++y) {
				image[7 - y][x] = {100, 100, 0}; // Yellow waveform
			}
		}
		// Indicators
		int32_t mRow = (curMorph * 7ULL) / ONE_Q31;
		int32_t rCol = (curRes * 15ULL) / ONE_Q31;
		image[7 - mRow][rCol] = {255, 255, 255};
	}
	else if (activeMode == FilterMode::FREQ_SHIFTER) {
		uint32_t phase = snapshot.fs.phase;
		int xPos = (phase >> 28);
		q31_t mix = snapshot.fs.mix;
		int yPos = (int)(((int64_t)mix + ONE_Q31) * 7 / ((int64_t)ONE_Q31 * 2));
		yPos = std::clamp<int>(yPos, 0, 7);

		image[7 - yPos][xPos] = {100, 0, 100};
		int xTrail1 = (xPos - 1) & 15;
		int xTrail2 = (xPos - 2) & 15;
		image[7 - yPos][xTrail1] = {40, 0, 40};
		image[7 - yPos][xTrail2] = {10, 0, 10};

		// Freq Indicator
		int32_t fCol = (curFreq * 15ULL) / ONE_Q31;
		image[0][fCol] = {255, 255, 255};
	}
}

void KeyboardLayoutProcessor::evaluatePads(PressedPad presses[kMaxNumKeyboardPadPresses]) {
	if (!soundEditor.currentModControllable || !soundEditor.currentModControllable->isSound()) {
		return;
	}

	Sound* sound = static_cast<Sound*>(soundEditor.currentModControllable);
	currentNotesState = NotesState{}; // DO NOT trigger notes from the grid

	for (int i = 0; i < kMaxNumKeyboardPadPresses; i++) {
		if (presses[i].dead || presses[i].x >= kDisplayWidth)
			continue;

		int x = presses[i].x;
		int y = 7 - presses[i].y; // Invert Y so 0 is bottom, 7 is top

		// Map X (0-15) and Y (0-7) to full parameter range (0 to ONE_Q31)
		int32_t valX = (x * (int64_t)ONE_Q31) / 15;
		int32_t valY = (y * (int64_t)ONE_Q31) / 7;

		// Helper to safely update parameters
		auto setParamValue = [](int32_t paramId, int32_t val) {
			char memory[MODEL_STACK_MAX_SIZE];
			ModelStackWithThreeMainThings* modelStack = soundEditor.getCurrentModelStack(memory);
			if (modelStack) {
				ModelStackWithAutoParam* paramStack = modelStack->getPatchedAutoParamFromId(paramId);
				if (paramStack && paramStack->autoParam) {
					paramStack->autoParam->setCurrentValueInResponseToUserInput(val, paramStack);
					soundEditor.markInstrumentAsEdited();
				}
			}
		};

		if (presses[i].active) {
			if (sound->lpfMode == FilterMode::OTT) {
				int b = x / 5;
				if (b <= 2) {
					int col = x % 5;
					if (col <= 2) {
						setParamValue(params::LOCAL_LPF_RESONANCE, valY);
					}
					else {
						setParamValue(params::LOCAL_LPF_MORPH, valY);
					}
				}
			}
			else if (sound->lpfMode == FilterMode::VOCODER) {
				setParamValue(params::LOCAL_LPF_MORPH, valY);
			}
			else if (sound->lpfMode == FilterMode::PRISM) {
				setParamValue(params::LOCAL_LPF_MORPH, valY);
				setParamValue(params::LOCAL_LPF_RESONANCE, valX);
			}
			else if (sound->lpfMode == FilterMode::TUNED_COMB || sound->lpfMode == FilterMode::RESONATOR) {
				setParamValue(params::LOCAL_LPF_MORPH, valY);
				setParamValue(params::LOCAL_LPF_RESONANCE, valX);
			}
			else if (sound->lpfMode == FilterMode::FREQ_SHIFTER) {
				setParamValue(params::LOCAL_LPF_FREQ, valX);
				setParamValue(params::LOCAL_LPF_MORPH, valY);
			}

			// Mark it dead so it's not processed by other layers, ensuring interactive control only
			presses[i].dead = true;
		}
	}
}

}; // namespace deluge::gui::ui::keyboard::layout
