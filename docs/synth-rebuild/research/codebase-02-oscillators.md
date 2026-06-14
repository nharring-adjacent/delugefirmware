# Codebase Brief 02 — Oscillator & Sound-Source DSP

Foundation map for the sound-source library (doc 03). Covers every current oscillator/source type, generation
method, anti-aliasing, wavetable & sample support, the DX7 FM engine, granular playback, and the exact procedure +
plumbing surface for adding a new source. Cites real symbols and `file:line` (all line numbers verified against
directly-read source unless flagged "~approx").

---

## 1. The `OscType` enum — the source selector

Defined `src/definitions_cxx.hpp:367`:
```cpp
enum class OscType : uint8_t {
    SINE, TRIANGLE, SQUARE, ANALOG_SQUARE, SAW, ANALOG_SAW_2,
    PHASE_DISTORTION, WAVEFOLDER, WAVETABLE, HYPERSAW, SUPERSAW,
    SAMPLE, DX7, INPUT_L, INPUT_R, INPUT_STEREO,
};
constexpr OscType kLastRingmoddableOscType = OscType::WAVETABLE;          // :386
constexpr int32_t kNumOscTypesRingModdable = to_underlying(...) + 1;     // :387
constexpr int32_t kNumOscTypes             = to_underlying(INPUT_STEREO) + 1; // :388
```
**Enum order is load-bearing for ring-mod, NOT for presets.** Ring-modulation eligibility is positional —
everything `<= WAVETABLE` is ringmoddable; HYPERSAW/SUPERSAW/SAMPLE/DX7/INPUT_* deliberately sit *after* the
cutoff, so inserting mid-enum silently re-classifies types. **Presets are string-keyed, not index-keyed**:
`oscTypeToString(OscType)` / `stringToOscType(const char*)` in `util/functions.cpp:733`/`788` map to/from XML names
(`"square"`, `"saw"`, `"analogSaw"`, `"analogSquare"`, `"sine"`, `"triangle"`, `"sample"`, `"wavetable"`,
`"inLeft"/"inRight"/"inStereo"`, `"dx7"`, `"phaseDistortion"`, …). So reordering the enum does NOT corrupt presets,
but **every new type still needs a string case in both functions** or it won't round-trip. Safe rule: append new
types and update `kNumOscTypes` (and `kLastRingmoddableOscType` if ringmoddable).

A `Source` (`src/deluge/processing/source.h:38`) owns one `OscType oscType`; a `Sound` has `kNumSources = 2`
Sources. `CzShape czShape` (source.h:52) is a sub-selector used only when `oscType == PHASE_DISTORTION` (enum at
definitions_cxx.hpp:391, persisted as the `czShape` XML attribute).

## 2. Two render universes (the key architectural fact)

There is **no single switch**. Generation splits in two:

1. **Stateless table/character oscillators** — `deluge::dsp::Oscillator::renderOsc(...)`
   (`src/deluge/dsp/oscillators/oscillator.cpp:30`, decl `oscillator.h:28`). Phase in → mono Q1.31 buffer out.
   Handles SINE, TRIANGLE, SQUARE, ANALOG_SQUARE, SAW, ANALOG_SAW_2, WAVETABLE, plus the new character oscs
   PHASE_DISTORTION and WAVEFOLDER (which early-delegate).
2. **Stateful / stereo / engine / streaming sources** — SAMPLE, INPUT_L/R/STEREO, DX7, HYPERSAW, SUPERSAW — are
   dispatched in **`Voice::renderBasicSource`** in `src/deluge/model/voice/voice.cpp` (def at voice.cpp:1945) by an
   `if/else if` ladder on `sound.sources[s].oscType`, BEFORE/instead of calling `renderOsc`. `renderOsc` itself
   no-ops HYPERSAW/SUPERSAW if they ever reach it (oscillator.cpp:57–60), since the saw-stacks aren't ringmoddable.

> NOTE: `Voice` lives in `model/voice/`, not `processing/sound/`. Per-source setup also touches
> `model/voice/voice_unison_part_source.cpp` (per-unison-part state: DxVoice solicitation at line 67–69, saw-stack
> phase reset at 81–90).

## 3. `renderOsc` dispatch, arm by arm (oscillator.cpp)

Signature `oscillator.cpp:30`: `renderOsc(OscType type, int32_t amplitude, int32_t* bufferStart, bufferEnd,
numSamples, uint32_t phaseIncrement, uint32_t pulseWidth, uint32_t* startPhase, bool applyAmplitude,
amplitudeIncrement, bool doOscSync, resetterPhase, resetterPhaseIncrement, retriggerPhase, waveIndexIncrement,
int sourceWaveIndexLastTime, WaveTable* waveTable, CzShape czShape = SAW)`. Phase is Q32; `*startPhase +=
phaseIncrement*numSamples` up front (oscillator.cpp:39–40). NEON amplitude apply via
`applyAmplitudeVectorToBuffer` (`vqdmulhq_s32`, oscillator.cpp:544).

- **PHASE_DISTORTION** (oscillator.cpp:47): `dsp::renderPhaseDistortion(czShape, phase, phaseIncrement,
  (int32_t)pulseWidth /*=DCW*/, amplitude, …)` and return. Impl `phase_distortion.cpp` (~610 lines). Casio CZ
  linear phase distortion: master phase run through a per-`CzShape` warp (resonant shapes window a faster slave
  osc) then looked up in the bandlimited sine LUT. Reinterprets `pulseWidth`→DCW (header phase_distortion.h:32).
- **WAVEFOLDER** (oscillator.cpp:52): `dsp::renderWavefolder(phase, phaseIncrement, fold=(int32_t)pulseWidth,
  dcOffset=sourceWaveIndexLastTime, amplitude, …)`. Impl `wavefolder.cpp` (~150 lines). West-coast folder: sine ×
  (1+fold) + DC bias, triangle-folded back into [-1,1]; nonzero DC adds even harmonics (header wavefolder.h:24–34).
- **HYPERSAW/SUPERSAW** (oscillator.cpp:57): log + return (rendered in Voice — see §8).
- **SINE** (oscillator.cpp:72, 170): `table = sineWaveSmall`, `tableSizeMagnitude = 8` (256-entry); not mip-mapped
  (no harmonics to alias). Jumps to `callRenderWave`.
- **WAVETABLE** (oscillator.cpp:177): `waveTable->render(buf, numSamples, phaseIncrement, phase, doOscSync, …,
  waveIndex, waveIndexIncrement)`; `waveIndex = sourceWaveIndexLastTime + 0x40000000` is the morph/scan position.
  Amplitude applied afterward (`amplitude <<= 3`). Wavetables support hard osc-sync + index morph natively (§5).
- **TRIANGLE** (oscillator.cpp:199): crude `getTriangleSmall(phase)` when `phaseIncrement < ~69M` or
  `cpuDireness >= 7`; else AA mip ladder `triangleWaveAntiAliasing{21,15,9,5,3,1}` chosen by phaseIncrement
  (oscillator.cpp:263–288).
- **SAW** (oscillator.cpp:297, label `doSaw`): crude when `tableNumber < cpuDireness+6` →
  `dsp::renderCrudeSawWaveWith/WithoutAmplitude` (emits the raw phase ramp!); else AA `dsp::sawTables[tableNumber]`.
- **SQUARE** (oscillator.cpp:357, math square = two ring-modded squares oscillator.cpp:80–88): crude
  `getSquare/getSquareSmall(phase, pulseWidth)` or AA `dsp::squareTables[tableNumber]`; pulse-width waves take a
  dedicated `dsp::renderPulseWave` path (oscillator.cpp:448–487).
- **ANALOG_SAW_2** (oscillator.cpp:491): `dsp::analogSawTables[tableNumber]`; CPU-dire fallback downgrades to SAW
  (oscillator.cpp:94–100).
- **ANALOG_SQUARE** (oscillator.cpp:496): `dsp::analogSquareTables[tableNumber]` (never downgraded — too distinct).
- Common tail `callRenderWave` (oscillator.cpp:508): osc-sync branch uses lambda `storeVectorWaveForOneSync` +
  `renderOscSync(...)`; non-sync branch calls `dsp::renderWave(table, mag, amp, …)`.

The NEON table interpolators + tables are declared in `src/deluge/processing/render_wave.h` and defined in
`render_wave.cpp`: `renderWave`, `renderPulseWave`, `renderCrudeSawWaveWith/WithoutAmplitude`,
`getTableNumber(phaseIncrement) -> {tableNumber, tableSize}`, and `extern const int16_t* sawTables[20];
squareTables[20]; analogSquareTables[20]; analogSawTables[20];` (render_wave.h:22–42). Scalar helpers
(`getSquare`, `getSquareSmall`, `getTriangleSmall`, sine LUT) are in `basic_waves.cpp/.h`.

## 4. Anti-aliasing strategy

Three coexisting strategies:
- **Pitch-keyed mip-map wavetables** for saw/square/analog/triangle: `getTableNumber(phaseIncrement)` picks the
  band-limited table (higher pitch → fewer harmonics → smaller table). This is the established AA path.
- **Crude/aliasing fallback under CPU load**: `AudioEngine::cpuDireness` shifts the crude↔AA threshold
  (`tableNumber < cpuDireness + 6`). Saws degrade to raw phase ramp, ANALOG_SAW_2→SAW, triangle→`getTriangleSmall`.
  A new source type should expose its own cheap-mode if it wants to participate (cf. hypersaw's 3-saw core mode).
- **PolyBLEP / PolyBLAMP** — `src/deluge/dsp/oscillators/poly_blep.h` (verified, 103 lines): single-sided
  `polyBlepPost` (value-step correction), `polyBlampPost` (slope-step, slope-capped at ±4·Q31), `satQ31AfterAdd`,
  `kGetSineSlopeAtZero ≈ π`. Single-sided (post-disc only) "cuts ~half the aliasing energy at a fraction of the
  cost." This is the modern, allocation-free, **reusable** AA primitive for new analog-style oscs in doc 03.
- **Band-limited saw primitive** `band_limited_saw.h` provides `bandLimitedSawQ27(phase, phaseIncrement)` (used by
  the saw stacks, §8) and `satToQ31`. Sine has no AA (harmonic-free).

## 5. Wavetable support & format (`storage/wave_table/`)

`WaveTable final : public AudioFile` (`wave_table.h:42`). Render entry (wave_table.h:47):
`render(out, numSamples, phaseIncrement, phase, doOscSync, resetterPhase, resetterPhaseIncrement,
resetterDivideByPhaseIncrement, retriggerPhase, waveIndex, waveIndexIncrement) -> newPhase`. So **wavetables
natively support hard osc-sync AND wave-index morph** (the scan crossfade). Internal loops: `doRenderingLoop` /
`doRenderingLoopSingleCycle` (wave_table.h:70–77).

Format: a wavetable holds `numCycles` single-cycle waveforms (`numCycles`, `numCyclesMagnitude`,
`waveIndexMultiplier`, wave_table.h:57–62). Each is decomposed into harmonic **bands** held in
`OrderedResizeableArrayWith32bitKey bands` (wave_table.h:63); a `WaveTableBand` (wave_table.h:29) carries
`maxPhaseIncrement`, `from/toCycleNumber`, `cycleSizeMagnitude`, `dataAccessAddress`, `WaveTableBandData* data` —
i.e. built-in per-pitch AA. Built from a `Sample` via `cloneFromSample`/`setup` (wave_table.h:46,51); loaded by
`WaveTableReader`, held by `WaveTableHolder`, zoned by `MultiWaveTableRange` (see §6). This is the
Serum/Waldorf-style oscillator and the strong base for doc-03 wavetable expansion.

## 6. Source config & the multi-range zone system

`Source` (source.h) carries: `OscType oscType`; `SampleControls sampleControls`; `transpose`/`cents`/`fineTuner`;
`MultiRangeArray ranges`; `DxPatch* dxPatch` + `dxPatchChanged`; `SampleRepeatMode repeatMode`; `CzShape czShape`;
`int8_t timeStretchAmount`; `defaultRangeI`. Methods incl. `setOscType`, `renderInStereo`, `loadAllSamples`,
`getRange(note)`, `ensureDxPatch()`.

`storage/multi_range/` is the shared keytracked-zone container reused by SAMPLE and WAVETABLE:
`MultiRange`/`MultiRangeArray` (note-range-keyed zones), `MultisampleRange` (a `SampleHolder` per zone),
`MultiWaveTableRange` (a `WaveTableHolder` per zone). A new wavetable/multisample-like source reuses this rather
than inventing storage.

## 7. Sample playback & granular

**Sample player** — `model/sample/` (~25 files). `Sample` (`sample.cpp/.h`); `SampleHolder` /
`SampleHolderForVoice` (per-voice handle); `SampleLowLevelReader` (`sample_low_level_reader.cpp` — the
audio-rate interpolating read, hot path); `SampleCache` + `SampleClusterArray` (SD streaming in clusters);
`SamplePlaybackGuide`; `SampleControls` (`sample_controls.cpp` — interpolation mode, pitch/speed independence);
`SampleRecorder` (record/resample-in). SAMPLE/INPUT_* are rendered in `Voice::renderBasicSource`
(voice.cpp:2009 SAMPLE, 2235–2299 INPUT_L/R/STEREO with line-in fallback at 2245), NOT through `renderOsc`.

**Granular** — `dsp/granular/GranularProcessor.cpp/.h` (~12.5 KB / 4 KB). A grain-cloud time-stretch/freeze
processor (circular grain buffer, windowed grains: pitch/position/size). It is a *processor* applied to sample
data (a sample playback mode), not its own `OscType`. A granular doc-03 "source" would wire like the sample player.

## 8. Super/Hyper Saw (recent commits) — the Voice-level precedent

Free functions, NOT classes, with **state held by the caller**:
- `dsp::renderSupersaw(phaseIncrement, detune, sideMix, uint32_t* phases, amplitude, amplitudeIncrement,
  applyAmplitude, bool stereo, int32_t* bufferStart, numSamples)` — supersaw.cpp:123. 7-saw Roland stack (centre +
  3 detuned side pairs, ±60 cents at max), `detune` from `LOCAL_OSC_A_PHASE_WIDTH+s` param, `sideMix` from
  `sourceWaveIndexesLastTime[s]` (Wave-Index) — both already in the mod matrix so envelopes/LFOs reach them
  (voice.cpp:2427–2428). Optional **stereo** interleaved output with per-saw equal-power pan (supersaw.cpp:146–179)
  and smoothstep side-gain normalization (`computeMonoGains`, supersaw.cpp:111). Uses `bandLimitedSawQ27`
  (supersaw.cpp:160,186).
- `dsp::renderHypersaw(phaseIncrement, spread, mix, uint32_t* phases, amplitude, …, int32_t* bufferStart,
  numSamples)` — hypersaw.h:36. 9-saw Virus stack (mono); degrades to a 3-saw core under `cpuDireness`.

State lives on the voice: `unisonParts[u].sources[s].sawStackPhases[9]` (voice.h:147 — "shared by HYPERSAW (9
saws) and SUPERSAW (7 saws, uses first 7)"). Dispatch: voice.cpp:2399 (HYPERSAW), 2423 (SUPERSAW) — supersaw
chooses stereo vs mono render at 2436/2446. Commits: `60213091 [Super|Hyper]Saw fixes` (level match +
level-preserving stereo spread), `16593992 Fix wimpy supersaw`. **Precedent: a new source can be stereo and
Voice-level with caller-owned phase state.**

## 9. The DX7 FM engine (`dsp/dx/`) and the TWO FM systems

There are two unrelated "FM" implementations — do not conflate:

**(a) Native 2-op FM** = `SynthMode::FM` on a `Sound`. The Deluge's own model: 2 carrier oscs + 2 sine modulators
with feedback, rendered inline in `Voice` using `deluge::dsp::SineOsc` (`sine_osc.h`): `SineOsc::doFMNew(phase,
shift)`, `getSineVector`, `doFMVector` (called voice.cpp:1728,1747,1814,1826,1857,1881,1908). Gated by
`getSynthMode()==FM` throughout `Voice` (e.g. voice.cpp:289,321,1029,1090). This is a 256-entry sine + LUT-diff
interpolation, NOT the dx/ engine.

**(b) Full 6-op DX7** = `OscType::DX7` on a *source*. A complete bolt-on engine of the Music-Synthesizer-for-Android
("msfa") / Dexed lineage — **Apache-2.0**, headers credit "Copyright 2012 Google Inc." / "2016-2017 Pascal
Gauthier" (e.g. dx7note.h:1–16, fm_core.h:1–15). Files: `dx7note.cpp/.h`, `engine.cpp/.h`, `fm_core.cpp/.h`,
`fm_op_kernel.cpp/.h` + hand-written `neon_fm_kernel.s`, `EngineMkI.cpp/.h`, `env.cpp/.h`, `pitchenv.cpp/.h`,
`math_lut.cpp/.h`, `aligned_buf.h`. Wiring:
- `DxPatch` (dx7note.h:38) = a 156-byte DX7 patch (`params[156]`), `FmCore* core`, `uint8_t engineMode`,
  `random_detune`, LFO state. Owned per-Source (`Source::dxPatch`, `ensureDxPatch()`).
- `DxVoice` (dx7note.h:76) = per-note runtime: 6 `Env env_[6]`, `PitchEnv`, `phase[6]`, `gain_out[6]`, feedback
  buf; `init(patch, midinote, vel)`, `compute(buf, n, pitch, ctrls_patch, ctrls_voice) -> active`, `keyup`,
  `oscSync`. Pooled by `DxEngine` (engine.h:25): `DxVoice dxVoicePool[kNumDxVoices]`, `solicitDxVoice()` /
  `recycleDxVoice()`; global accessor `getDxEngine()` (engine.h:41).
- **Two FM cores selectable per patch**: `DxEngine` holds `EngineMkI engineMkI` + `FmCore engineModern`
  (engine.h:37–38); `DxPatch::engineMode` / `setEngineMode()` picks the mkI (authentic DX7) vs modern math.
  `FmCore` has the 32 `algorithms[32]` (fm_core.h:58) and a NEON path (`bool neon`, fm_core.h:59). `DX_MAX_N=132`
  (fm_core.h:26). Operator inaudible threshold `kGainLevelThresh=1120` (fm_op_kernel.h:35).
- Bank loading: `storage/DX7Cartridge.cpp/.h` parses 32-voice .syx banks. UI: `gui/menu_item/dx/*` (param,
  cartridge, engine_select) and `gui/ui/keyboard/column_controls/dx.*`.
- Render dispatch: voice.cpp:2359–2398 — per unison part: `ensureDxPatch()`, `logpitch = log2f(phaseIncrement)*
  (1<<24)` converted to MSFA's pitch units (voice.cpp:2366–2367, with a TODO lamenting the phase→log→phase round
  trip), `ctrl.ampmod = paramFinalValues[LOCAL_OSC_A_PHASE_WIDTH+s] >> 13`, optional `dxVoice->update()` if
  `dxPatchChanged`, then `active = dxVoice->compute(uniBuf, numSamples, adjpitch, patch, &ctrl)`
  (`compute` *adds* into the buffer; inactive → `instantUnassign`). `voice_unison_part_source.cpp:67` solicits the
  pooled DxVoice via `getDxEngine()->solicitDxVoice()` on note-on. SAMPLE/INPUT branches use a `switch` at
  voice.cpp:2071 in renderBasicSource's setup.

**This is the template for hosting any large self-contained alternate engine** (additive, physical-model,
Braids-style macro-osc) behind one `OscType` + a per-voice runtime object pooled by a global engine.

## 10. EXACTLY how to add a new oscillator/source type

### Pattern A — cheap mono table/character wave (inside `renderOsc`)
1. Append member to `OscType` (definitions_cxx.hpp:367) and update `kNumOscTypes` / `kLastRingmoddableOscType`.
2. Add a render arm in `Oscillator::renderOsc` (oscillator.cpp): either build a band-limited `table` + `goto
   callRenderWave;` (free osc-sync + amplitude), or early-delegate to a new `dsp::renderXxx(...)` like
   PHASE_DISTORTION/WAVEFOLDER (oscillator.cpp:47–56), repurposing `pulseWidth` / `sourceWaveIndexLastTime` as
   custom params.
3. AA: reuse `poly_blep.h` or precompute mip tables in `render_wave`.

### Pattern B — stateful / stereo / engine / streaming source (in `Voice`)
1. Append the `OscType` (as above).
2. Add a safe no-op arm in `renderOsc` (mirror oscillator.cpp:57–60) for stray ringmod dispatch.
3. Add the real `else if (oscType == NEW)` branch in `Voice::renderBasicSource` (voice.cpp:1945+, beside SAMPLE /
   DX7 / SUPERSAW / HYPERSAW). Hold per-voice state on `unisonParts[u].sources[s]` (voice.h — cf. `sawStackPhases`
   at :147, `dxVoice`); allocate/free it in `voice_unison_part_source.cpp` (cf. DxVoice solicit at :67, saw-stack
   reset at :81).

### Files you must touch (the plumbing surface, BOTH patterns)
- `src/definitions_cxx.hpp` — `OscType` enum + count/ringmod constants (+ any new `CzShape`-style sub-enum).
- `src/deluge/dsp/oscillators/oscillator.cpp` — render arm or no-op.
- `src/deluge/model/voice/voice.cpp` (`renderBasicSource`) + `voice.h` (per-source state) +
  `model/voice/voice_unison_part_source.cpp` (per-unison-part alloc/reset) — Pattern B.
- `src/deluge/processing/source.h/.cpp` — new per-source config fields (cf. `dxPatch`, `czShape`,
  `timeStretchAmount`) + their XML read/write.
- **Serialization**: the per-Source/Sound preset save-load (under `processing/source.cpp` + `processing/sound/`)
  serializes `oscType` (and sub-params like `czShape`). New types must round-trip; remember the enum value is the
  stored index, so append-only ordering protects old presets.
- **Menu / UI**: `gui/menu_item/osc/type.*` (osc-type chooser, its option list + `isRelevant`); any dedicated
  param menus (cf. `gui/menu_item/dx/*` for DX7).
- **l10n / 7-seg**: localized names in `src/deluge/gui/l10n/` — note the regenerated `g_english.cpp`,
  `g_seven_segment.cpp`, and `gui/menu_item/generate/g_menus.inc` in the working tree; the 7-seg path needs a
  ≤4-char name.
- **Params**: reuse an existing patched param (PW / Wave-Index / FM amount / the `pulseWidth`+`sourceWaveIndex`
  char-osc hack) to avoid new `Param::Local::*` + patch-matrix + automation + serialization plumbing.

## 11. Takeaways for doc 03 (sound-source library)

- **Two extension points**: cheap mono waves → `renderOsc`; stereo/stateful/engine/streaming → Voice-level
  `renderBasicSource`. Worked examples both ways: PD/WAVEFOLDER (delegate-from-renderOsc) and
  SUPERSAW/HYPERSAW/DX7/SAMPLE (Voice-level).
- **Already in-tree & reusable**: PolyBLEP/BLAMP, `bandLimitedSawQ27`, mip-table interpolators (`render_wave`),
  the full wavetable engine (native osc-sync + index morph + per-band AA), the multi-range zone container, a
  streaming SD sample player, a granular processor, a 256-entry sine FM kernel (`SineOsc`), and a complete dual-core
  6-op DX7/msfa engine (Apache-2.0). Most of the doc-03 wishlist has a concrete starting primitive here.
- **Char-osc param hack** (`pulseWidth`=DCW/fold, `sourceWaveIndex`=DC offset) is the cheapest way to add vintage/
  experimental shaping that maps to 1–2 knobs without new param infra.
- **Constraints**: enum order is positional (ring-mod + preset index) — append only; the 7-seg unit needs a short
  name per type; CPU-direness fallbacks are expected for anything heavy. Use the RGB pad grid for state the 7-seg
  can't show.
