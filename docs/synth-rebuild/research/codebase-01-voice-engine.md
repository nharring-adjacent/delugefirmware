# Codebase Recon 01 — Synth Voice & Sound Engine Architecture

Scope: how a note becomes audio today, the object model, polyphony/voice-stealing,
the per-voice signal path, unison, the block render loop, and CPU/memory budget signals.
This grounds how ambitious the new (Virus-Ti-class) voice architecture can be.

> Tooling note: the standard Read/Bash/Grep tools were returning a stuck "output too large"
> error this session and clangd (serena `read_file`) never finished indexing, so all citations
> below come from serena `search_for_pattern`, which summarizes/abbreviates long function bodies
> (shown as `...`). **Line numbers for declarations and constants are exact; line numbers inside
> large function bodies (`Sound::render`, `Voice::render`, `cullVoice`) are approximate anchors,
> not verbatim, and should be re-verified before code work.**

---

## 1. Object model — Sound vs Voice vs Source vs Unison Part

The engine is a 4-level containment tree. Naming is confusing because "Source" means
**oscillator/sound-source**, not "modulation source" (that's `PatchSource`).

```
SoundInstrument  (the patch / preset; one per synth track)
  └─ Sound          (= ModControllableAudio; the timbre + global mod + FX)
       ├─ Source sources[kNumSources=2]      (2 oscillators / sample slots)
       ├─ Patcher, globalLFO, globalLFO2, params
       └─ (allocates) Voice  ×N  from the GLOBAL pool
            └─ VoiceUnisonPart unisonParts[kMaxNumVoicesUnison=8]
                 └─ VoiceUnisonPartSource sources[kNumSources=2]
                      └─ oscPhase / WaveTable* / DX7Voice* / VoiceSample*
```

Key files & types:

| Concept | Type | File:line |
|---|---|---|
| Patch/preset (track) | `SoundInstrument : MelodicInstrument, Sound` | `processing/sound/sound_instrument.h:40` |
| Timbre + FX + mod | `Sound : ModControllableAudio` | `processing/sound/sound.h:90` |
| Base w/ patcher+params | `Voiced` (paramManager + Patcher) | `model/voice/voiced.h:27` |
| One sounding note | `Voice final : public Voiced` | `model/voice/voice.h:39` |
| Oscillator/sample slot (config) | `Source` (has `OscType oscType`) | `processing/source/source.h:38` |
| Per-note-per-unison container | `VoiceUnisonPart` (`...sources[kNumSources]`) | `model/voice/voice_unison_part.h:27` |
| Per-note-per-unison-per-osc render state | `VoiceUnisonPartSource` (oscPhase, wavetable, dxVoice, voiceSample) | `model/voice/voice_unison_part_source.h:36` |
| Sample playback engine | `VoiceSample` (TimeStretcher*, interp buffer) | `model/voice/voice_sample.h:40` |

- `Sound` owns the **configuration** of 2 oscillators (`Source sources[kNumSources]`,
  `sound.h:98`), the patch/preset params (`ParamManagerForTimeline* paramManager`),
  the **global** LFOs (`globalLFO`, `globalLFO2`, `sound.h:108-109`), polyphony settings,
  unison settings, the FM/ringmod mode (`synthMode`), and (via `ModControllableAudio`) the
  insert-FX chain (delay, modFX, stutter, EQ, bitcrush/SRR, distortion).
- `Voice` owns the **per-note** runtime: `unisonParts[8]`, `Envelope envelopes[kNumEnvelopes=2]`,
  one local `LFO lfo`, `FilterSet filterSets[2]` (one per stereo channel, `voice.h:177`),
  per-source `phaseIncrements[2]`, `sourceAmplitudes[2]`, `PatchSource sourceValues[kNumPatchSources]`,
  portamento state, expression (MPE) values. `Voice* sources` and `paramManager*` are back-pointers
  to its owning `Sound`.
- `VoiceUnisonPartSource` is where actual oscillator phase / wavetable position / DX7 FM operator
  voice (`DX7Voice* dxVoice`, `DxPatch* dxPatch`) / sample voice live, one per (unison × osc).

### How a note becomes audio
1. MIDI/seq note → `MelodicInstrument` → arpeggiator → `Sound::noteOnPostArpeggiator` (`sound.cpp:1850`).
2. Mono/legato reuse existing voice; else if `numVoicesAssigned >= maxVoiceCount` cull within sound;
   else `AudioEngine::solicitVoice(this)` (`sound.cpp:1903-1905`).
3. `solicitVoice` (`audio_engine.cpp:1623`) pops `firstUnassignedVoice` from the free list, or if
   none free calls `cullVoice(true,...)` to steal the longest-going voice; then
   `newVoice->assignStuff(forSound)` and `activeVoices.insertVoice(forSound, newVoice)`.
4. `newVoice->noteOn(...)` (`voice.cpp` / decl `voice.h:110`) sets up unison parts/oscillators/envelopes.
5. Each audio block, `Sound::render` (`sound.cpp:2789`) iterates `activeVoices` and calls
   `thisVoice->render(...)` (`sound.cpp:~2842-2848`); when a voice returns `false` it is unassigned.

---

## 2. Voice allocation / polyphony / voice stealing / max voices

- **Global, statically-allocated voice pool, shared by ALL sounds:**
  `std::array<Voice, kNumVoicesStatic> voices;` with `kNumVoicesStatic = 24`
  (`definitions_cxx.hpp:250`, `audio_engine.h:73`, `audio_engine.cpp:280`).
  **24 is the hard polyphony ceiling for the entire instrument**, not per-track.
- **Allocation:** intrusive free list — `firstUnassignedVoice` + `Voice::nextUnassigned`
  (`audio_engine.h:74`, init loop `audio_engine.cpp:~300-315`). O(1) solicit. No heap alloc per note.
- **Active set:** `VoiceVector activeVoices` (`audio_engine.h:78`, `model/voice/voice_vector.h`) —
  a sorted container indexed by owning `Sound` for fast per-sound iteration.
- **Per-sound limits:** `Sound::maxVoiceCount` (default **8**, `sound.cpp:220`) and
  `Sound::numVoicesAssigned`. `polyphonic` = `PolyphonyMode` {AUTO, POLYPHONIC, MONOPHONIC,
  LEGATO, CHOKE} (default POLYPHONIC, `sound.cpp:228`; enum `definitions_cxx.hpp:300`).
- **Voice stealing:** `cullVoice(...)` (`audio_engine.cpp:1500`) scans all `activeVoices`, scores
  each by `thisVoice->getPriorityRating()` (higher = better steal candidate — favors
  longest-going / released / quietest), and steals the top. `solicitVoice` calls it when the
  free list is empty.
- **CPU-driven culling (overload protection):** in the render routine, `cpuDireness`
  (`audio_engine.cpp:268`) is computed from how many samples the routine ran over its ideal budget:
  `numSamplesOver = timeSinceLastRoutineCall - numSamplesLastTime; newDireness = numSamplesOver>>2`,
  clamped to **14** (`audio_engine.cpp:~523-531`). When direness is high the engine proactively
  `cullVoices(...)` (`audio_engine.cpp:~620`) to keep audio real-time. `bypassCulling` flag exists.

**Implication for rebuild:** A Virus-Ti-class target wants far more than 24 global voices *or* much
heavier per-voice DSP. The static 24-pool + 8-unison + 2-osc shape is the central constraint. Bumping
`kNumVoicesStatic` directly multiplies a `sizeof(Voice)` static array (Voice is large: 8 unison parts ×
2 sources + 2 filter sets + envelopes + LFO + patch arrays), so memory and the per-block
`activeVoices` scan cost both scale with it.

---

## 3. Per-voice signal path & oscillator count

`Voice::render(ModelStackWithVoice*, std::span<q31_t> output, bool soundRenderingInStereo,
int32_t sourceAmplitudeIncrement, ...)` (`voice.h:88`, body `voice.cpp:1296`):

```
per note (Voice::render):
  1. Patcher::performInitialPatching / performNeatly  (voice.cpp:~1410)
        → resolves modulation matrix into sourceAmplitudes[2], filter cutoff/res, etc.
  2. For each of the 2 Sources:  renderBasicSource(sound, pm, s, oscBuffer, numSamples, ...)
        (voice.cpp:~1697; "// This is the expensive bit - rendering each source" voice.cpp:~1690)
        → sums all unison parts for that osc into oscBuffer
        → dispatches on OscType; SynthMode SUBTRACTIVE = sum sources,
          RINGMOD = multiply sources, FM = renderFMWithFeedback / renderSineWaveWithFeedback
  3. Filters:  FilterSet filterSets[2].renderLong / renderLongStereo
        (voice.cpp:~1490 config, ~1620 apply; "// filtering is also costly" voice.cpp:~1750)
  4. Amp/VCA: overallOscAmplitude with per-sample interpolation (sourceAmplitudesIncrements)
  5. write into the Sound's per-block stereo/mono output buffer
```

- **Oscillators per voice TODAY: `kNumSources = 2`** — comment: *"That's sources as in oscillators —
  within a Sound (synth)"* (`definitions_cxx.hpp:230`). This is hard-wired into array sizes everywhere
  (`Source sources[kNumSources]`, `phaseIncrements[kNumSources]`, `sourceAmplitudes[kNumSources]`,
  `VoiceUnisonPartSource sources[kNumSources]`). Raising it touches dozens of fixed-size arrays.
- **Oscillator/source types** — `enum class OscType` (`definitions_cxx.hpp:150`):
  `SINE, TRIANGLE, SQUARE, ANALOG_SQUARE, SAW, ANALOG_SAW_2, WAVETABLE, SAMPLE,
  INPUT_L, INPUT_R, INPUT_STEREO, DX7, SUPERSAW, HYPERSAW, DX7_2`.
  - Subset before `kLastRingmoddableOscType = ANALOG_SAW_2` can be ring-modulated.
  - `INPUT_*` = live audio input as an oscillator (vocoder/processing potential).
  - `DX7`/`DX7_2` = full 6-operator FM via `DX7Voice`/`DxPatch` (`dsp/dx/`), already integrated.
  - `SUPERSAW`/`HYPERSAW` = JP-8000-style stacked saws, `kNumVoicesUnisonSuperSaw = 7`
    (`definitions_cxx.hpp:245`).
  - `WAVETABLE` = `WaveTable*` per unison-source; `SAMPLE` = `VoiceSample` w/ `TimeStretcher`.
- **Two synthesis topologies** — `enum class SynthMode {SUBTRACTIVE, RINGMOD, FM}`
  (`definitions_cxx.hpp:~172`). FM here is osc1→osc2 phase-mod (2-op) plus the separate DX7 6-op path;
  it is NOT a general operator matrix.
- **Filters** — `FilterSet` (`dsp/filter/filter_set.h:32`) contains `LpLadderFilter`, `HpLadderFilter`,
  `SVFilter`. `enum class FilterMode`: `TRANSISTOR_12DB, TRANSISTOR_24DB, TRANSISTOR_24DB_DRIVE`
  (Moog ladder LPF/HPF variants), `SVF_BAND, SVF_NOTCH, HPLADDER` (`dsp/filter/filter_config.h:30`).
  Routing `enum class FilterRoute {HIGH_TO_LOW, LOW_TO_HIGH, PARALLEL}` — i.e. **2 filters,
  serial-either-order or parallel**. NEON SIMD used in `filter_set.cpp` (`#include <arm_neon.h>`).
- **Modulation sources** — `enum class PatchSource` (`definitions_cxx.hpp:200`):
  `LFO_GLOBAL, LFO_LOCAL, LFO_GLOBAL2, LFO_LOCAL2, ENVELOPE_0, ENVELOPE_1, VELOCITY, NOTE,
  SIDECHAIN, RANDOM, AFTERTOUCH, X, Y`. So **2 global + 2 local (per-voice) LFOs, 2 envelopes**,
  plus MPE X/Y/aftertouch, velocity, note, sidechain, random. Routed by the `Patcher`
  (`modulation/patch/patcher.h:40`, `performInitialPatching`/`performNeatly`).
- **Per-Sound post-voice insert FX** (in `Sound::render` tail, `sound.cpp:~2880-2895`):
  `processSRRAndBitcrushing` → `processFX` (modFX: chorus/flanger/phaser) → `processStutter`
  → `processReverbSendAndVolume`. Plus `Delay delay`, `Stutterer`, `StereoEQ`, `clippingAmount`
  (distortion/saturation) in `ModControllableAudio` (`mod_controllable_audio.h:199-209`).
- **Master chain** (`audio_engine.cpp` renderAudio, ~700-790): `currentSong->renderAudio()` mixes all
  tracks → global `reverb.process()` (shared send) → master compressor/saturation → output buffer.

---

## 4. Unison architecture

- `Sound::numUnison` (default **1**, `sound.cpp:225`), `kMaxNumVoicesUnison = 8`
  (`definitions_cxx.hpp:251`). `unisonDetune` (default 8, `sound.cpp:230`) and
  `unisonStereoSpread` (`sound.h:163-165`).
- Each `Voice` always holds `VoiceUnisonPart unisonParts[8]` (`voice.h:43`) but only the first
  `numUnison` are active. Each unison part has its own `VoiceUnisonPartSource sources[2]` — so a fully
  unison'd note runs up to **8 × 2 = 16 oscillators per Voice**, and with 8 voices that's up to
  **128 oscillators rendering simultaneously** from one Sound (bounded by the 24-voice global pool).
- Detune/stereo-spread are applied as per-unison-part pitch offsets + L/R pan; `renderBasicSource`
  sums all unison parts of a given osc index into one buffer (`voice.cpp:~1697`).
- SUPERSAW/HYPERSAW have their **own internal 7-saw spread** (`kNumVoicesUnisonSuperSaw=7`) layered
  *on top of* the unison system.

**Implication:** the existing unison machinery is a ready-made stacked-oscillator mechanism we can
repurpose (e.g. Virus "Hyper-/Mixed-mode unison", Hydrasynth-style multi-osc), but it is bolted to the
fixed `kNumSources=2` / `kMaxNumVoicesUnison=8` dimensions.

---

## 5. Audio render loop — block size, sample rate, fixed-point

- **Sample rate:** `kSampleRate 44100` (`dsp/stereo_sample.h:27`). Comments note an aspirational
  88200 mode not yet implemented.
- **Block size:** `SSI_TX_BUFFER_NUM_SAMPLES 128` (`definitions.h:38`). Each `AudioEngine::routine()`
  (`audio_engine.cpp:372`) renders `min(elapsed_samples, 128)` samples per call
  (`audio_engine.cpp:~415-442`). So **render blocks are 1–128 frames**, driven by the I2S/SSI DMA
  buffer position (`i2sTXBufferPos`).
- **Buffers** (static, `audio_engine.cpp`): `StereoSample renderingBuffer[128]` (:150),
  `int32_t spareRenderingBuffer[4][128]` cache-line aligned (:155), `int32_t reverbBuffer[128]` (:160).
- **Fixed-point, NOT float:** `using q31_t = int32_t;` = **Q1.31** fixed point
  (`util/fixedpoint.h:28`, `:33`). `StereoSample { q31_t l; q31_t r; }` (`dsp/stereo_sample.h:40`).
  Core math via `multiply_32x32_rshift32` (`fixedpoint.h:30`) → maps to ARM `SMMUL`. Filters use
  NEON. The RZ/A1L Cortex-A9 has VFP/NEON but the entire signal path is integer/fixed-point by
  design — a deliberate performance choice on a ~400 MHz core.
- **Per-block vs per-sample work:**
  - *Per-block*: patcher mod-matrix resolution (`performInitialPatching`/`performNeatly`),
    amplitude/cutoff target computation, voice/cull bookkeeping, FX param updates. Many params are
    computed once per block and **linearly interpolated per-sample** via `*Increment` fields
    (e.g. `sourceAmplitudesIncrements`, `sourceAmplitudeIncrement` arg to `Voice::render`).
  - *Per-sample*: oscillator phase accumulation + waveform gen (`renderBasicSource` /
    `renderWave`/`renderCrudeSawWaveWithAmplitude`, `processing/render_wave.h`), filter sample loop,
    VCA multiply, FX (delay line, bitcrush, modFX) inner loops.
- LFOs/envelopes render one value per block-ish and are smoothed; expression (MPE) values are
  smoothed (`localExpressionSourceValuesBeforeSmoothing`, `voice.h`).

---

## 6. CPU / memory budget signals

**Hardware:** Renesas RZ/A1L, ARM Cortex-A9 single-core ~400 MHz, VFPv3+NEON.

- **Memory map** (`definitions.h`):
  - Internal on-chip RAM: `INTERNAL_MEMORY_BEGIN 0x20000000 … 0x20100000` = **1 MB** (fast, tight).
  - External SDRAM: `EXTERNAL_MEMORY_BEGIN 0x0C000000 … 0x10000000` = **64 MB** (sample/wavetable
    cache, larger allocations).
  - `GeneralMemoryAllocator` (`memory/general_memory_allocator.cpp`) manages both regions;
    internal region = "remaining space after static allocations" (:60), external = SDRAM (:95).
  - **`Stealable`** mechanism (`memory/stealable.h`) lets the allocator reclaim sample-cache memory
    under pressure — a model the new engine can lean on for wavetable/sample budgets.
- The 24 `Voice` objects are a **large static allocation** in internal/SDRAM (each Voice ≈ 8 unison
  parts × 2 sources of render state + 2 `FilterSet`s + 2 envelopes + LFO + patch arrays). This is the
  dominant fixed voice-engine memory cost and it scales linearly with `kNumVoicesStatic`.
- **CPU headroom signals:**
  - Explicit "expensive" markers: `// This is the expensive bit - rendering each source`
    (`voice.cpp:~1690`); `// filtering is also costly` (`voice.cpp:~1750`).
  - `cpuDireness` (0–14) overload metric + automatic CPU-driven voice culling
    (`audio_engine.cpp:~523-620`) — the firmware *already* runs at the edge of its budget and sheds
    voices when late. This is the loudest signal that DSP ambition trades directly against polyphony.
  - Aggressive optimization already present: NEON in filters, fixed-point everywhere,
    per-block param interpolation, intrusive free lists, no per-note heap alloc.

---

## 7. Takeaways for the new (Virus-Ti-class) voice architecture

1. **Hard ceilings to renegotiate:** `kNumSources=2` (oscs/voice), `kMaxNumVoicesUnison=8`,
   `kNumVoicesStatic=24` (global), `kNumLFOs=2`, `kNumEnvelopes=2`, `kNumExpressionDimensions=3`.
   These are compile-time constants wired into fixed-size arrays across Voice/Sound/UnisonPartSource.
2. **The unison system is a free stacked-oscillator engine** (up to 16 oscs/voice today) we can
   generalize toward Virus/Hydrasynth multi-osc, but it is entangled with the 2-source assumption.
3. **Modulation matrix is real but small** (Patcher + ~13 PatchSources, 2+2 LFOs, 2 envelopes). A
   Virus-Ti target implies a much larger, more free mod matrix and more LFOs/envelopes/mod-slots.
4. **Filter block is already flexible** (Moog-ladder 12/24dB + drive, SVF band/notch, HP ladder;
   serial-either-order or parallel) — a strong base; needs more modes (comb, formant, etc.).
5. **FM is partial:** 2-op intra-voice + a bolt-on 6-op DX7 engine. A general operator-FM matrix
   would be new architecture, not an extension of `SynthMode::FM`.
6. **Everything is fixed-point Q1.31 at 44.1 kHz, 128-sample blocks, per-block params interpolated
   per-sample.** Any new DSP must fit that model (or justify float/NEON islands) and respect the
   `cpuDireness` real-time budget on a single ~400 MHz core.
7. **Memory:** 1 MB internal + 64 MB SDRAM with a stealable sample cache. Big wavetable/sample
   sound-source ambitions belong in SDRAM via `GeneralMemoryAllocator`/`Stealable`.
8. **No groovebox coupling in the voice path itself** — `Voice`/`Sound` are clean DSP objects; the
   sequencer/arp sit upstream (`MelodicInstrument` → arpeggiator → `noteOnPostArpeggiator`). Removing
   groovebox features is largely an upstream/UI concern, not a voice-engine rewrite.
