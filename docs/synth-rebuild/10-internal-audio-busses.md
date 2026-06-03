# 10 — Internal Audio Busses & Modular Routing

> Part of the [Synth Rebuild Plan](README.md). Prev: [09 Consistency Review](09-consistency-review.md)

## 1. Vision & Scope

The goal is to elevate the Deluge from a linear groovebox into a flexible, semi-modular sound design environment. By allowing tracks to route audio into internal busses—and allowing other tracks to use those busses as oscillator sources—we unlock advanced techniques like:
*   **Track-level Processing:** Running a drum kit through a dedicated, sequenced Comb or Formant filter track.
*   **Cascading Effects:** Creating complex, multi-stage effect chains across multiple tracks.
*   **Unstable Feedback Loops:** Routing a bus back into itself through a resonant filter or delay to create controlled (or uncontrolled) bursts of chaotic, colored sound.

## 2. Architectural Strategy: The 1-Block Delay

The primary challenge of internal routing in a block-based audio engine is **Execution Order**. If Track B processes audio from Track A, Track A must be rendered first.

Instead of implementing a complex, zero-latency topological sort (which explicitly forbids feedback loops and crashes if a cycle is detected), we will adopt the **1-Block Delay (Modular) Approach**:
*   Audio written to a bus during the *current* 128-sample rendering block becomes the read source for the *next* rendering block.
*   **Latency Cost:** At 44.1kHz, a 128-sample block introduces **~2.9ms** of latency per bus hop. In a groovebox/musical context, this is imperceptible (equivalent to standing 3 feet further from a speaker) and eliminates phase-cancellation issues common in parallel zero-latency routing.
*   **The Massive Benefit:** It makes **feedback loops 100% safe**. A track can read from Bus A, process it, and write it back to Bus A without stalling the engine.

## 3. Implementation Plan

### 3.1 Audio Engine Modifications
1.  **Bus Memory:** Allocate 2 to 4 global stereo buffers in `AudioEngine` (e.g., `busAMemory`, `busBMemory`), parallel to `renderingMemory` and `reverbMemory`. Cost is negligible (~1KB per stereo bus).
2.  **State Management:** Maintain two pointers per bus: a "Write Buffer" (cleared at the start of each block) and a "Read Buffer" (containing the finalized audio from the previous block). Swap them at the end of `AudioEngine::renderAudio`.
3.  **Output Routing:** Add a `TargetBus` option to the Track/Output settings (currently hardcoded to Master/Output). During `Song::renderAudio`, tracks mix their output into the selected bus buffer instead of `renderingBuffer`.

### 3.2 Voice Engine Modifications (The "Bus Oscillator")
1.  **New OscTypes:** Add `OscType::BUS_A`, `OscType::BUS_B`, etc., to the `OscType` enum, handled similarly to the existing physical `INPUT_L` and `INPUT_STEREO` types.
2.  **DSP Integration:** When a synth voice uses a Bus oscillator, it simply reads the interleaved stereo samples from that bus's "Read Buffer".
3.  **Polyphony & MIDI:** Because the bus is treated as an oscillator, it inherits the Deluge's entire polyphonic voice architecture for free. 

### 3.3 Conditional Feedback & "Playing" the Bus
By routing audio into a synth track via a Bus Oscillator, we gain immense power without writing new DSP:
*   **Rhythmic Gating:** To rhythmically chop or gate a feedback loop, the user simply draws notes on the Synth track's sequencer.
*   **Probability:** The existing `UNPATCHED_NOTE_PROBABILITY` dictates whether the feedback loop opens on a given sequencer step.
*   **Modulation:** LFOs, Envelopes, and Sidechain compression can all modulate the VCA of the "Bus Synth," making the feedback loop pump or swell dynamically.

### 3.4 Level-Based "Burst" Conditionals (Future Enhancement)
To support advanced "unstable topology" tricks (e.g., feedback that only engages on loud snare hits), we can repurpose unused oscillator parameters on the Bus Oscillator.
*   Using the dynamic naming system, we rename `PULSE WIDTH` to `THRESHOLD` for Bus oscillators.
*   In the oscillator rendering loop, calculate the RMS of the incoming bus block. If it falls below the `THRESHOLD` parameter, the oscillator outputs silence. This creates gated, burst-like feedback loops perfect for industrial/neuro sound design.

## 4. Work Breakdown
- [ ] Add `busMemory` buffers to `AudioEngine`.
- [ ] Add `OutputTarget` enum (Master, Bus A, Bus B) to `Output`/Track settings and UI.
- [ ] Add `OscType::BUS_A` and `OscType::BUS_B`.
- [ ] Update `Voice` to read from the appropriate `busMemory` read-buffer when a Bus `OscType` is selected.
- [ ] Update UI documentation and parameter naming to reflect the new routing options.