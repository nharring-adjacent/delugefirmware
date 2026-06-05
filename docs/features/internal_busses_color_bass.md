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
*   **Where it is**: The `PROC` menu appears in the **Oscillator** horizontal menu group and the **Sound** root menu.
*   **When it shows**: It only appears if an Oscillator is set to a **Bus**, or if a processor is already active.
*   **What it does**: Selecting a processor automatically configures the track's **LPF slot**. Choosing `---` (None) returns the slot to a standard transistor filter.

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

---

## 5. Audio-Rate Modulation

You can use a bus to drive "growl" textures in the modulation matrix.
1.  Select a track with a **Ladder Filter** (12dB, 24dB, or Drive).
2.  In the **Patch Matrix**, select a **Bus** as the Source and **LPF Frequency** as the Destination.
3.  Set a high positive amount.
4.  **Result**: The audio content of the bus will now modulate the filter cutoff at audio rate, creating complex sidebands and vocal-like growls.
