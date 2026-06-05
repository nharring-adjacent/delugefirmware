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
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_instrument.h"

namespace deluge::gui::ui::keyboard::layout {

bool KeyboardLayoutProcessor::supportsInstrument() {
	if (soundEditor.currentModControllable && soundEditor.currentModControllable->isSound()) {
		Sound* sound = static_cast<Sound*>(soundEditor.currentModControllable);
		return sound->lpfMode == FilterMode::OTT || sound->lpfMode == FilterMode::VOCODER;
	}
	return false;
}

void KeyboardLayoutProcessor::precalculate() {
	// Request continuous UI updates for live visualization while this layout is active
	// 30ms is a good refresh rate (~33fps)
	uiTimerManager.setTimer(TimerName::UI_SPECIFIC, 30);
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

	if (sound->lpfMode == FilterMode::OTT) {
		// Find the most recently active voice to visualize
		const Sound::ActiveVoice* targetVoice = nullptr;
		for (const Sound::ActiveVoice& v : sound->voices()) {
			targetVoice = &v; // Just grab the last one
		}

		if (!targetVoice)
			return;

		dsp::filter::OTTFilter* ott = &(*targetVoice)->filterSet.lpfilter.ott;

		// Draw 3 bands (Low, Mid, High)
		for (int b = 0; b < 3; ++b) {
			int xStart = b * 5;
			int xEnd = xStart + 4;

			// Env level
			float env = ott->getBandEnv(b);
			float dbEnv = 20.0f * std::log10(env + 1e-12f);
			int32_t envRow = (int32_t)((dbEnv + 60.0f) * 7.0f / 60.0f);
			envRow = std::clamp<int32_t>(envRow, 0, 7);

			// Draw envelope (green with dim brightness)
			for (int y = 0; y <= envRow; ++y) {
				for (int x = xStart; x <= xEnd; ++x) {
					image[y][x] = {0, 40, 0};
				}
			}

			// The thresholds: Down ~ -12dB (~5.6 rows), Up ~ -24dB (~4.2 rows)
			// We draw bright dots on the threshold rows to act as a slider reference
			for (int x = xStart; x <= xEnd; ++x) {
				image[5][x] = {100, 0, 0}; // Down thresh (Red)
				image[4][x] = {0, 0, 100}; // Up thresh (Blue)
			}
		}
	}
	else if (sound->lpfMode == FilterMode::VOCODER) {
		const Sound::ActiveVoice* targetVoice = nullptr;
		for (const Sound::ActiveVoice& v : sound->voices()) {
			targetVoice = &v;
		}
		if (!targetVoice)
			return;

		dsp::filter::VocoderFilter* vocoder = &(*targetVoice)->filterSet.lpfilter.vocoder;

		// Vocoder has 8 bands, which maps well to the grid
		for (int b = 0; b < dsp::filter::VocoderFilter::kNumBands; ++b) {
			float env = (float)vocoder->getBandEnv(b) / ONE_Q31f;
			float dbEnv = 20.0f * std::log10(env + 1e-12f);
			int32_t envRow = (int32_t)((dbEnv + 60.0f) * 7.0f / 60.0f);
			envRow = std::clamp<int32_t>(envRow, 0, 7);

			// Expand 8 bands across 16 columns (2 columns per band)
			int xStart = b * 2;
			int xEnd = xStart + 1;

			// Draw the spectral envelope as vertical bars
			for (int y = 0; y <= envRow; ++y) {
				image[y][xStart] = {0, 60, 60}; // Cyan
				image[y][xEnd] = {0, 60, 60};
			}
		}
	}
}

void KeyboardLayoutProcessor::evaluatePads(PressedPad presses[kMaxNumKeyboardPadPresses]) {
	if (!soundEditor.currentModControllable || !soundEditor.currentModControllable->isSound()) {
		return;
	}

	// Just consume the pad presses so we don't trigger notes in the visualizer mode.
	for (int i = 0; i < kMaxNumKeyboardPadPresses; i++) {
		if (presses[i].dead || presses[i].x >= kDisplayWidth)
			continue;
		// Mark it dead so it's not processed by other layers
		presses[i].dead = true;
	}
}

}; // namespace deluge::gui::ui::keyboard::layout
