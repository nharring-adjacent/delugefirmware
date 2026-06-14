# 01 — Platform Constraints & The Audio Engine

> *Everything in this plan must survive contact with the hardware. This document is the reality
> check that bounds the voice count, sound-source complexity, and modulation depth we can promise.*
> Findings below are first-hand from the codebase; the recon brief
> [`research/codebase-01-voice-engine.md`](research/codebase-01-voice-engine.md) expands on them.

## 1. The chip

The Deluge runs on a **Renesas RZ/A1L** — a single-core **ARM Cortex-A9 @ ~400 MHz** with **NEON**
SIMD and VFPv3 FPU, no L2 to speak of for our purposes, backed by external **SDRAM** (the large
sample/wavetable store) and a small fast internal RAM region used for the hot DSP working set.
Built with **GCC 9.2, `-O2` + LTO** (`src/deluge/processing/engines/audio_engine.h:118-131`).

Practical implications:
- **Float is available and used**, but the hot path is overwhelmingly **fixed-point `q31_t`**
  (Q1.31). The voice mix buffer is `std::array<q31_t, 2 * SSI_TX_BUFFER_NUM_SAMPLES>`
  (`audio_engine.h:228`). New DSP should prefer fixed-point or carefully-budgeted float, and must
  be **NEON-friendly** (work on lanes of 4).
- **One core.** All synthesis, FX, UI, MIDI, and SD streaming share it cooperatively via the task
  scheduler (`src/OSLikeStuff/task_scheduler/`). There is no "spare" core to hide a heavy model in.

## 2. The audio rendering model (this is the crucial part)

From the extensive comment block at `audio_engine.h:60-108`:

- Output is a **circular 128-sample I²S/SSI buffer** (`ssiTxBuffer`) clocked out to the codec at
  **44,100 Hz**, stereo.
- `AudioEngine::routine()` renders in **variable-length "windows"** (1–128 samples). It looks at how
  far DMA has drained the buffer and renders only that many new samples. **Light CPU load → short
  windows; heavy load → longer windows (up to 128).** This auto-regulates CPU.
- Window length is usually **rounded to a multiple of 4** for the **NEON** oscillator/interpolation
  kernels, and is shortened to land exactly on sequencer events.
- **Per-window vs per-sample work:** envelope *stage* transitions and LFO position are recomputed
  only at window start; level/volume/wavetable-position/FM-amount changes are **linearly
  interpolated across the window** via "increment" variables. Pitch and filter resonance are *not*
  interpolated (stepping inaudible). **Design rule:** anything that would zipper must be made
  interpolatable per-window, exactly like the existing engine does it.

> **Consequence for new sound sources:** a model is "cheap enough" if its **per-sample inner loop**
> is light and it can be driven by per-window-interpolated control values. Models with heavy
> per-sample branching, large per-voice state, or that need oversampling are expensive and must be
> budgeted carefully (see §4).

## 3. Voice & memory model

- **Voices are pooled and dynamically allocated/stolen**, not a fixed array:
  `using VoicePool = deluge::memory::ObjectPool<Voice, fast_allocator>` (`audio_engine.h:147`).
  `Sound` keeps a `deluge::fast_vector<ActiveVoice> voices_` and implements
  `acquireVoice()` / `stealOneActiveVoice()` / `forceReleaseOneActiveVoice()`
  (`processing/sound/sound.h:354-377`). **This is exactly the right substrate** for "don't pick a
  target polyphony — let it float with CPU/voice cost," which is what the goal asks for.
- Per-`Sound` today: `Source sources[kNumSources]` (the oscillator/sample sources),
  `kNumModulators` FM modulators (`modulatorTranspose[kNumModulators] = {0, -12}` ⇒ 2),
  `maxVoiceCount = 8` default, unison up to `kMaxNumVoicesUnison`
  (`sound.h:82,116,120-122,128,133`).
- The **memory allocator** is custom (`src/deluge/memory/`: `general_memory_allocator`,
  `external_allocator` for SDRAM, `fast_allocator` for internal RAM, `ObjectPool`, `stealable.h`).
  Large tables (wavetables, samples) live in SDRAM and are *stealable* under memory pressure.

## 4. Feasibility budget (how this shapes the plan)

There is **no fixed voice count target** — and the engine is *built* to float polyphony with load
(`AudioEngine::allowedToStartVoice()`, `cpuDireness`, culling). So the plan adopts the same
philosophy: **each sound source declares a relative CPU cost class, and polyphony floats.**

Rough cost classes we will use throughout doc 03 (calibrate during implementation):

| Class | Examples | Expected simultaneous voices |
|------:|----------|------------------------------|
| **Cheap** | VA BLEP saw/square/tri, sine, wavetable lookup, sample playback | many (engine already does this) |
| **Moderate** | Supersaw/hypersaw (already shipping), 2–4-op FM, phase distortion, simple Karplus-Strong, SVF/ladder per voice | comfortable polyphony |
| **Heavy** | Full 6-op FM, granular, modal/resonator banks, wavefolding with oversampling, additive with many partials | reduced polyphony; budget per-voice |
| **Solo-ish** | Large additive, dense modal banks, sample+granular layered with heavy FX | mono/duo or "feature" patches |

**Anti-aliasing budget:** the engine already ships PolyBLEP (`dsp/oscillators/poly_blep.h`),
band-limited saw, and mip-mapped wavetables. New analog-style sources should reuse PolyBLEP/BLEP or
DPW rather than brute-force oversampling. Where oversampling is unavoidable (wavefolding, some
nonlinear models), prefer **2× with a cheap polyphase half-band**, and gate it behind the cost
class.

## 5. What the platform already gives us for free (don't rebuild)

- Dynamic voice pool + stealing + culling + CPU-direness throttling.
- Fixed-point DSP utilities, NEON kernels, interpolators (`dsp/interpolate/`), lookup tables
  (`util/lookuptables/`).
- A working FM engine (`dsp/dx/`, DX7-class), wavetable engine (`storage/wave_table/`), granular
  (`dsp/granular/`), sample playback + time-stretch (`dsp/timestretch/`).
- Filters: ladder LP/HP, SVF, comb, formant, phaser (`dsp/filter/`).
- FX: reverb (freeverb + a `deluge::dsp::Reverb`), delay, mod-fx, compressor, convolution.
- A real modulation system: `Patcher` + patch cables (mod matrix), 4 envelopes, multiple LFOs,
  `LOCAL_FOLD` (wavefolder) already a patchable param.

> **Bottom line:** the Deluge is already *most of a synth*. This project is less "build a synth from
> scratch" and more "**remove the groovebox, deepen the voice/mod architecture, and explode the
> sound-source palette**" — all on a proven real-time engine.
