# 10 — Internal Audio Busses & Modular Routing

> Part of the [Synth Rebuild Plan](README.md). Prev: [09 Consistency Review](09-consistency-review.md)

## 1. Vision & Scope

The goal is to elevate the Deluge from a linear groovebox into a flexible, semi-modular sound design environment. By allowing tracks to route audio into internal busses—and allowing other tracks to use those busses as oscillator sources—we unlock advanced techniques like:
*   **Track-level Processing:** Running a drum kit through a dedicated, sequenced Comb or Formant filter track.
*   **Parallel Processing:** Splitting a signal into dry and wet paths for complex mixing.
*   **Cascading Effects:** Creating complex, multi-stage effect chains across multiple tracks.
*   **Unstable Feedback Loops:** Routing a bus back into itself through a resonant filter or delay to create controlled (or uncontrolled) bursts of chaotic, colored sound.

## 2. Architectural Strategy: Sequence-Indexed Ring Buffer

To ensure $100\%$ safe feedback loops and a deterministic processing order without complex topological sorting, we adopt a **Sequence-Indexed Ring Buffer** (inspired by the LMAX Disruptor philosophy).

### 2.1 The 1-Block Modular Delay
*   **Global Sequence:** `AudioEngine` maintains a monotonic `uint32_t audioBlockSequence` incremented at the start of every 128-sample block.
*   **Write/Read Offset:** Tracks always write to the "current" slot (`sequence & 3`). Oscillators (Bus Sources) always read from the "previous" slot (`(sequence - 1) & 3`).
*   **Latency Cost:** At 44.1kHz, this introduces a fixed **~2.9ms** of latency per bus hop. This is imperceptible in a musical context and eliminates phase-cancellation issues common in zero-latency parallel routing.
*   **Feedback Safety:** Feedback loops are structurally safe. A track can read from Bus A and write back to Bus A without ever "catching up" to its own write pointer within the same block.

## 3. Implementation Plan

### 3.1 Audio Engine Modifications
1.  **Bus Allocation:** Allocate 4 global stereo buses in `AudioEngine`. Each bus consists of 4 slots (ring buffer) of `StereoSample[128]`.
2.  **Alignment:** Buffers must be **cache-line aligned** (32/64 bytes) to ensure maximum throughput for NEON/SIMD operations.
3.  **RAM Budget:** 4 buses * 4 slots * 128 samples * 8 bytes = ~8KB. This is statically allocated to prevent heap fragmentation.
4.  **Block Lifecycle:** 
    *   Increment `audioBlockSequence`.
    *   Clear the write-slots for all buses for the new sequence.
    *   Render the song.

### 3.2 Output Engine Refactor (Multi-Destination)
1.  **Signature Change:** Update `Output::renderOutput` to take a `std::span<StereoSample> targetBuffer`.
2.  **Routing Logic:** Tracks now support a list of destinations. In `Song::renderAudio`, for each output:
    *   If routed to Master: Render into `masterBuffer`.
    *   If routed to Bus X: Render into `bus[X].buffer[sequence & 3]`.
    *   **Multi-Fan-out:** A track can render its block once and `addStereo` it to multiple target buffers (Master + Busses).

### 3.3 Voice Engine Modifications (The "Bus Oscillator")
1.  **New OscTypes:** Add `OscType::BUS_A` through `OscType::BUS_D` to the `OscType` enum.
2.  **Rendering Path:** Bus Oscillators bypass the periodic oscillator logic (`Oscillator::renderOsc`). Instead, they use the "Live Input" path (`INPUT_L/R/STEREO`).
3.  **DSP Integration:** In `Voice::render`, if the source is a Bus, it copies the 128-sample block from `bus[X].buffer[(sequence - 1) & 3]` at unity pitch into the voice's processing chain (Filters -> VCA -> Pan).
4.  **Polyphony:** Busses are treated as polyphonic oscillators, inheriting the Deluge's entire voice architecture (modulation, envelopes, etc.) for free.

### 3.4 Level-Based "Burst" Conditionals (Future Enhancement)
*   **Threshold Gating:** Repurpose the `PULSE WIDTH` parameter as `THRESHOLD` for Bus oscillators.
*   **Logic:** Calculate the RMS of the incoming bus block. If it falls below the `THRESHOLD`, the oscillator outputs silence. This allows for gated feedback loops that only engage on transients.

## 4. Work Breakdown
- [x] **Phase 1: AudioEngine Foundation**
    - [x] Add `audioBlockSequence` and `busMemory` (aligned) to `AudioEngine`.
    - [x] Implement bus clearing logic in `AudioEngine::renderAudio`.
- [x] **Phase 2: Output Refactor**
    - [x] Update `Output::renderOutput` signature and all implementations (Synth, Kit, Audio).
    - [x] Add `OutputTarget` bitmask/list to `Output`.
    - [x] Update `Song::renderAudio` to handle multi-destination routing.
- [x] **Phase 3: Voice Integration**
    - [x] Add `OscType::BUS_A-D` to `definitions_cxx.hpp`.
    - [x] Update `Voice::render` to read from the ring buffer.
- [x] **Phase 4: UI & Persistence**
    - [x] Add "Output Bus" selection to track menus.
    - [x] Update XML serialization to save/load bus routing and multi-routing.
    - [x] Update parameter naming (PULSE WIDTH -> THRESHOLD) for bus types.