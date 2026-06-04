# Internal Audio Busses & Color Bass Toolkit

## 1. Internal Audio Busses

The Internal Audio Bus system transforms the Deluge into a semi-modular sound design environment. It allows audio to be routed between tracks in real-time with a deterministic 1-block delay (~2.9ms), enabling complex parallel processing and stable feedback loops.

### 1.1 Routing Logic
*   **Destinations**: Every track (Synth, Kit, or Audio) can now be routed to any combination of the **Master** mix and four internal buses (**Bus A, B, C, D**).
*   **Multi-Fan-out**: A single track can be sent to both the Master and one or more buses simultaneously. This is ideal for parallel processing or using a bus as a sidechain trigger while still hearing the dry signal.
*   **Feedback Safety**: The architecture uses a sequence-indexed ring buffer. A track can read from a bus and write back to the same bus; the result is a perfectly stable feedback loop with a fixed 1-block delay.

### 1.2 Accessing Bus Routing
1.  Enter the **Master** menu for any track (`SHIFT + SELECT` -> `MASTER`).
2.  Navigate to the **Output Bus** (`OBUS`) parameter.
3.  Select between `MASTER`, `BUS A`, `BUS B`, `BUS C`, or `BUS D`.

---

## 2. Bus Oscillators

Internal buses can be used as oscillator sources for any Synth track.

### 2.1 Usage
1.  On a Synth track, navigate to the **Oscillator Type** menu.
2.  Select `busA`, `busB`, `busC`, or `busD`.
3.  The Synth track will now monitor the real-time audio on that bus.
4.  **Note-Tracking**: Bus oscillators operate at unity pitch but are processed through the track's entire voice chain (Filters, Envelopes, VCA, Pan). This allows a track to act as a polyphonic processor for another track's audio.

---

## 3. Color Bass & Spectral DSP Toolkit

A suite of high-end spectral and physical modeling tools designed to leverage the internal bus system.

### 3.1 Accessing the Processors
When a Synth track has an oscillator set to a **Bus**, a new **Processor** (`PROC`) menu item automatically appears in both the **Sound** root menu and the **Oscillator** horizontal menu group.

1.  Set **OSC1** to `busA`.
2.  Navigate to the **Processor** (`PROC`) menu (right next to the oscillators).
3.  Select your desired effect (Vocoder, Resonator, etc.).
4.  **Note**: Selecting a Processor utilizes the track's **LPF slot**. Choosing "---" (None) returns the slot to a standard transistor filter.

### 3.2 Sidechained Vocoder (`VOCODER`)
An 8-band real-time analysis/synthesis engine.
*   **Modulator**: Automatically uses the internal bus selected as an oscillator.
*   **Spectral Warp (`WARP`)**: The `MORPH` knob is repurposed as `WARP`.
    *   **At 50%**: Standard vocoding.
    *   **> 50% (Explode)**: Slices a narrow frequency region from the modulator and "explodes" it across the full carrier spectrum.
*   **Threshold (`THRES`)**: The `THRESHOLD` parameter (Osc Pulse Width) controls the envelope release time ($5\text{ms}$ to $500\text{ms}$).

### 3.2 Tuned Comb Filter & Resonator
*   **Tuned Comb (`TCOM`)**: Automatically tunes its delay line to the track's notes. `FREQ` provides precision fine-tuning ($+/- 1$ octave).
*   **Resonator (`RESN`)**: A high-feedback variant optimized for physical modeling.
*   **Exciter Gating**: When monitoring a bus, use the `THRESHOLD` parameter to gate the resonator. It will only "pluck" or "strike" when the bus audio exceeds the energy threshold—perfect for triggering melodic tails from drum loops.

### 3.3 Frequency Shifter (`FRQS`)
A Bode frequency shifter for metallic, clanky, and robotic textures.
*   **Shift (`FREQ`)**: $0\text{Hz}$ to $5\text{kHz}$ shift.
*   **Feedback (`RESONANCE`)**: Introduces an internal feedback loop for spiraling spectral delays.
*   **Sideband Mix (`MORPH`)**: Blend between Up-shifting, Down-shifting, and Ring Modulation (Dual-sideband).

### 3.4 Harmonic Prism (`PRSM`)
A spectral dispersion filter using 8 stages of tuned allpass filters.
*   **Dispersion (`FREQ`)**: Sets the base phase-smear amount.
*   **Spread (`MORPH`)**: Detunes the stages relative to each other.
*   **Shimmer (`RESONANCE`)**: Adds global feedback for long, crystalline melodic tails.

### 3.5 Audio-Rate Bus Modulation
Internal buses can be used as **Modulation Sources** in the Patch Matrix.
*   **Audio-Rate Growls**: Patch a Bus to the **LPF Frequency** with a high positive amount. This allows the track's audio content to modulate the filter cutoff at audio rate, creating the signature growling textures of modern bass music.
*   **Technical**: Per-sample modulation is supported for the **Ladder Filter** cutoff; other destinations utilize high-speed Peak energy tracking.
