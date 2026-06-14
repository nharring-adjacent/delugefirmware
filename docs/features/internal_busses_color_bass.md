# Internal Audio Busses & Color Bass Toolkit

## 1. Internal Audio Busses: The Routing Workflow

The Internal Audio Bus system transforms the Deluge into a semi-modular environment. It allows audio to be routed between tracks in real-time with a deterministic 1-block delay (~2.9ms).

### 1.1 Setting Up a Send
Every track (Synth, Kit, or Audio) can be sent to one or more internal buses.
1.  Enter the track-level **Master** menu (`SHIFT` + `SELECT` -> `MASTER`).
2.  Navigate to **Output Bus** (`OBUS`) and click.
3.  You will see a list of toggles: `MASTER`, `BUS A`, `BUS B`, `BUS C`, `BUS D`.
4.  **Multi-Fan-out**: Turn **ON** any combination of these.
    *   *Example*: Send a Drum Kit to `BUS A` and `MASTER`. You will hear the drums normally, but their audio is also available on Bus A for other tracks to use.
    *   *Example*: Send a Synth to `BUS B` and turn **OFF** `MASTER`. The synth will be silent at the main outputs, acting as a "hidden" modulator for other tracks.

### 1.2 Per-Bus Send Levels (`SNDS`)
Once you have routed a track to one or more buses in the `OBUS` menu, a new **Sends** (`SNDS`) menu will appear inside the `MASTER` menu.
*   This menu allows you to set independent volume levels (0-50) for the `MASTER` output and each active bus.
*   *Workflow*: Send a track to `BUS A` to feed a vocoder, but lower its `BUS A` send level so it doesn't overdrive the modulator envelope.

---

## 2. Bus Oscillators: Monitoring and Processing

Any Synth track can use an internal bus as its oscillator source.

### 2.1 Basic Workflow
1.  On a Synth track, go to **OSC1** (or OSC2) > **Type**.
2.  Scroll to `busA`, `busB`, `busC`, or `busD`.
3.  **Opening the VCA**: To hear the bus audio, you **must play or sequence notes** on this track. These notes open the track's VCA and envelopes, allowing the bus audio to flow through the track's signal chain.
4.  **Polyphonic Splitting**: Because the Deluge treats this as a standard oscillator, playing a chord will create multiple "voices" of the bus audio, each with its own independent filter and envelope.

---

## 3. The Processor Menu (`PROC`)

To make specialized DSP tools easier to find, a dynamic **Processor** menu appears automatically.

### 3.1 How to Access
*   **Processor Menu (`PROC`)**: Appears in the **Oscillator** group and **Sound** root menu when an Oscillator is set to a **Bus**. It provides a quick way to select specialized DSP tools.
*   **LPF Mode Menu**: If you prefer the standard workflow, specialized bus-processors (Tuned Comb, Resonator, Vocoder, Spectral Prism, Frequency Shifter, and OTT) also appear in the standard **LPF slot** menu (`LPF` > `MODE`) ONLY when a Bus input is active on the track.
*   **What it does**: Selecting a processor automatically configures the track's **LPF slot**. Choosing `---` (None) or a standard filter returns the slot to normal.
*   **Notes Mode**: While a processor is active, you can play notes in the clip to control the "tuned" aspects of the DSP.

### 3.2 High-Pass Filter Slot Support
The track's **HPF slot** can also be used as a processor. `FRQS` (Frequency Shifter) and `PRSM` (Harmonic Prism) are fully supported in the HPF position, allowing you to stack two different processors on a single track (e.g., a Vocoder on the LPF and a Frequency Shifter on the HPF).

---

## 4. DSP Toolkit & Note Interaction

Many of these tools are "tuned," meaning the notes you play in the clip directly control the DSP's frequency or timing.

### 4.1 Sidechained Vocoder (`VOCODER`)
An 8-band analysis/synthesis engine.
*   **Interaction**: Automatically monitors the bus selected as an oscillator.
*   **Warp (`MORPH` knob)**: Controls the spectral mapping. 
    *   **50%**: Natural vocoding.
    *   **Max (Explode)**: Maps a narrow slice of source audio (centered at `FREQ`) across the entire output spectrum.
*   **Threshold (`THRESHOLD` parameter)**: Controls the envelope release time ($5\text{ms}$ to $500\text{ms}$).

### 4.2 Tuned Comb Filter (`TCOM`)
A precision-tuned feedback delay.
*   **Note Interaction**: The delay line length is **calculated per-note**. Playing a higher note in the clip creates a shorter delay, perfectly tuning the "comb" to that note.
*   **FREQ**: Provides precision fine-tuning / harmonic offset ($+/- 1$ octave).
*   **RESONANCE**: Controls the "ring" duration.

### 4.3 Resonator (`RESN`)
A high-feedback variant of the Tuned Comb optimized for physical modeling.
*   **Note Interaction**: Each polyphonic note acts as a tuned resonator for the incoming bus audio.
*   **Exciter Gating**: Use the **`THRESHOLD`** parameter (in the OSC menu). When monitoring a bus, the resonator only receives audio when the bus energy exceeds this threshold. 
    *   *Workflow*: Send a drum loop to Bus A. On a Synth track with `OSC1=busA` and `Mode=RESN`, sequence a melodic line and turn up `THRESHOLD`. The resonator will now "pluck" only on the drum transients, creating melodic percussion.

### 4.4 Frequency Shifter (`FRQS`)
Moves all frequencies by a constant Hz amount, creating inharmonic, metallic timbres.
*   **FREQ**: Shift amount ($0\text{Hz}$ to $5\text{kHz}$).
*   **MORPH**: Mix between **Up-shifting** (Max), **Ringmod** (Min), and **Down-shifting** (Center).
*   **RESONANCE**: Internal feedback for "spiraling" spectral delays.

### 4.5 Harmonic Prism (`PRSM`)
Spectral dispersion via 8 stages of tuned allpass filters.
*   **Note Interaction**: The dispersion stages are tied to the note period, ensuring the crystalline "tails" are always in harmony with your sequence.
*   **FREQ**: Base phase-smear amount.
*   **MORPH**: Spread/detune between the 8 stages.
*   **RESONANCE**: Global shimmer feedback.

### 4.6 Multiband Compressor (`MULT`)
An aggressive, 3-band upward/downward compressor inspired by the famous OTT effect.
*   **FREQ**: Controls the **Time Scale** (envelope attack and release speeds). Lower values make the compressor react faster.
*   **RESONANCE**: Controls the **Depth** (Wet/Dry mix). Max is 100% wet.
*   **MORPH**: Controls the **Makeup Gain** (up to +6dB). Use this to recover high frequencies squashed by the aggressive compression.
*   **Note Interaction**: The 3 bands (Low, Mid, High) use crossover points tuned to ~88Hz and ~2.5kHz. Each band independently applies downward compression to loud signals and upward expansion to quiet signals.

---

## 5. Audio-Rate Modulation

You can use a bus to drive "growl" textures in the modulation matrix.
1.  Select a track with a **Ladder Filter** (12dB, 24dB, or Drive).
2.  In the **Patch Matrix**, select a **Bus** as the Source and **LPF Frequency** as the Destination.
3.  Set a high positive amount.
4.  **Result**: The audio content of the bus will now modulate the filter cutoff at audio rate, creating complex sidebands and vocal-like growls.

---

## 6. Processor Keyboard View (`PROC`)

When a track is using a Color Bass processor (like OTT, Vocoder, Prism, etc.), you can transform the 16x8 pad matrix into a tactile visualizer and control surface.

### 6.1 How to Access
1.  Navigate into the `PROCESSOR` menu of a track that has an active Color Bass effect.
2.  Press the `[KEYBOARD]` button.
3.  Alternatively, while in any keyboard view, hold `[KEYBOARD]` and turn `[SELECT]` until `PROC` (Processor) is displayed. Note: This layout is only available if the active track is using a supported processor.

### 6.2 Visualizations and Controls

The pad matrix features dynamic, high-framerate (~33fps) visualizations for all processor modes. These visualizers use a safe snapshotting mechanism to provide real-time feedback from the audio engine without thread interference. Sliding your finger across the X and Y axes of the pads directly modifies parameters with fader-like precision.

*   **Multiband Compressor (`MULT`)**:
    *   **Visuals**: The grid is split into three 5-column strips (Low, Mid, High). A green bar acts as an RMS envelope follower for each band. Red and Blue dots sit on rows 5 and 4, representing the Downward and Upward compression thresholds.
    *   **Control**: Sliding on the **Y-Axis** adjusts the Depth (Resonance) on the left side of a band, and the Makeup Gain (Morph) on the right side of a band.
*   **Vocoder (`VOCODER`)**:
    *   **Visuals**: A 16-column real-time spectral analyzer! The 8 vocoder bands are spread across the grid (2 columns per band), drawn as cyan vertical bars that dance to the audio envelope.
    *   **Control**: Sliding on the **Y-Axis** controls the Release Time (Morph), allowing you to "draw" the envelope response speed dynamically.
*   **Harmonic Prism (`PRSM`)**:
    *   **Visuals**: The 8 dispersion stages are mapped to 2 columns each, drawn as a reactive rainbow gradient indicating the energy in each tuned stage.
    *   **Control**: **Y-Axis** controls the Spread/Detune (Morph). **X-Axis** controls global Feedback (Resonance).
*   **Tuned Comb & Resonator (`TCOM` / `RESN`)**:
    *   **Visuals**: We reach directly into the 512-sample comb delay line buffer, downsample it to 16 chunks, and draw the absolute peaks as a real-time yellow waveform across the grid.
    *   **Control**: **Y-Axis** controls Damping (Morph). **X-Axis** controls Feedback (Resonance).
*   **Frequency Shifter (`FRQS`)**:
    *   **Visuals**: A sweeping magenta dot with a dimmer trail tracks the quadrature oscillator's phase, providing visual feedback of the shift speed.
    *   **Control**: **X-Axis** controls the Shift Amount (Frequency). **Y-Axis** controls the Ringmod Mix (Morph).
