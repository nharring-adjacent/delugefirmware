# Codebase Brief 04 — Modulation Architecture (Mod Matrix, Params, LFOs, Envelopes, Macros)

Scope: `src/deluge/modulation/**` plus the `PatchSource`/LFO/param constants in
`src/definitions_cxx.hpp`. This brief maps the *patcher* (mod matrix), the param-ID system,
the modulation sources (LFO / envelope / expression / sidechain / random), the gold-knob
ModKnob layer, and what a Virus/Hydrasynth-class matrix needs given that sources and
destinations are **compile-time `uint8_t` enums backed by per-voice arrays**. All enum
members, structs and line numbers below were confirmed from direct reads.

---

## 1. Mod-matrix model — Patcher + PatchCableSet + PatchCable

Three cooperating types in `src/deluge/modulation/patch/`:

- **`PatchCable`** (`patch_cable.h:38`) — one matrix connection. Fields (`:69-73`):
  `PatchSource from`, `Polarity polarity` (UNIPOLAR/BIPOLAR, `:29`), `ParamDescriptor
  destinationParamDescriptor`, **`AutoParam param`** (the depth — so a cable depth is itself
  fully automatable/recordable), and `int32_t const* rangeAdjustmentPointer`. Amounts are
  clamped to ±1073741824 (`:72`). `toPolarity()` (`:50`) converts source values: aftertouch
  is stored unipolar, MPE-Y shares the mod-wheel source so can't be converted, everything
  else bipolar. `applyRangeAdjustment()` (`:64`) multiplies the cable amount by the value
  pointed to by `rangeAdjustmentPointer` — this is the **source-to-source / range-modulation
  hook** (see below).

- **`PatchCableSet`** (`patch_cable_set.h:41`) — `final : public ParamCollection`. Owns
  `PatchCable patchCables[kMaxNumPatchCables]` (`:110`, fixed array, `TODO: move to dynamic
  memory`), plus `numUsablePatchCables`/`numPatchCables` (`uint8_t`, `:111-112`). Tracks
  `uint32_t sourcesPatchedToAnything[2]` (`:108`) and `Destination* destinations[2]`
  (`:114`) — the **`[2]` is GLOBALITY_LOCAL=0 / GLOBALITY_GLOBAL=1** (`Globality` enum,
  `patcher.h:33`). A `Destination` (`:34`) groups all cables hitting one param:
  `{ParamDescriptor destinationParamDescriptor; uint32_t sources; uint8_t firstCable;
  uint8_t endCable;}` — `sources` is a bitmask of which `PatchSource`s drive it (≤32 fits in
  one word). Because it is a `ParamCollection`, every cable depth participates in automation;
  `getParamKind()` returns `Kind::PATCH_CABLE` (`:106`).

- **`Patcher`** (`patcher.h:38`) — the per-block evaluator. Built from a
  **`Patcher::Config`** (`:40`) carrying the combination-class boundaries:
  `firstParam, firstNonVolumeParam, firstHybridParam, firstExpParam, endParams, globality`.
  Constructed with `std::span<int32_t> source_values` and `std::span<int32_t>
  param_final_values` (`:49`). Two Patcher instances exist per Sound — one local (per Voice,
  `GLOBALITY_LOCAL`) and one global (`GLOBALITY_GLOBAL`). Methods: `performInitialPatching`,
  `performPatching(sources_changed, ...)` (`:52`, only re-evaluates dests whose sources
  changed), and `recalculateFinalValueForParamWithNoCables`. Private combiners:
  `combineCablesLinear`, `combineCablesExp`, `combineCablesLinearForRangeParam`, and the
  per-cable `cableToLinearParam` / `cableToExpParam` (with/without range adjustment),
  `:56-67`.

**Addressing.** Destination = `ParamDescriptor` (Kind + ParamType, + secondary source for
range cables). Source = `PatchSource`. Cable param-IDs:
`PatchCableSet::getParamId(ParamDescriptor dest, PatchSource s)` and
`dissectParamId(...)` (`:87, :118`) pack/unpack `(dest, source)` into one ID.

**Capacity.** `definitions_cxx.hpp:276-277`:
`kNumUnsignedIntegersToRepPatchCables = 1` → **`kMaxNumPatchCables = 32`**. So **at most 32
simultaneous cables** across all sources/destinations in one Sound. That is the single
hardest cap to compare against Hydrasynth's 32-row matrix (we're already at parity in raw
slots, but UI surfaces them per-source, not as a flat 32-row table).

**Depth / range / scaling.** UI range `kMaxMenuPatchCableValue = kMaxMenuValue*100 = 5000`,
`kMin = -5000` (bipolar -50..+50 shown). Internally signed `int32_t` Q-format. Combination
math is **per param Kind** (`param.h:32-37`):
- **Linear**: source values multiplied together, then × neutral.
- **Volume**: like linear, but the result is squared (perceptual loudness).
- **Hybrid**: sources summed, then added to neutral (pan, phase width, wave index).
- **Exp**: sources summed, mapped exponential, then × neutral (all freq/pitch).
This per-Kind rule, encoded in `Patcher::Config`'s `firstNonVolume/firstHybrid/firstExp`
boundaries, is the most important structural fact: **adding a destination means slotting it
into the right contiguous block** so the patcher stacks its cables correctly.

**Source-to-source patching.** Implemented as **range modulation** via
`rangeAdjustmentPointer` / `combineCablesLinearForRangeParam` and the `PATCH_CABLE` param
kind. One source can modulate the *depth* of another (source→dest) cable. This is exactly
**one level deep** (Virus-style "mod amount as a destination"), not arbitrary N-deep chains.

---

## 2. PatchSource enum (`definitions_cxx.hpp:298`)

```
enum class PatchSource : uint8_t {
  LFO_GLOBAL_1, LFO_GLOBAL_2, SIDECHAIN,        // global (evaluated once per Sound)
  ENVELOPE_0, ENVELOPE_1, ENVELOPE_2, ENVELOPE_3,
  LFO_LOCAL_1, LFO_LOCAL_2,
  X, Y, AFTERTOUCH, VELOCITY, NOTE, RANDOM,      // per-Voice / note-on snapshots
  NONE,
  SOON = 254, NOT_AVAILABLE = 255 };             // shortcut sentinels
constexpr PatchSource kLastPatchSource = PatchSource::NONE;       // :320
constexpr int32_t kNumPatchSources = (int)kLastPatchSource;       // :321 = 15 real sources
constexpr PatchSource kFirstLocalSource = PatchSource::ENVELOPE_0;// :324
```

Key corrections vs. earlier assumptions:
- **15 real sources** (NONE excluded from the count). Global block = `LFO_GLOBAL_1`,
  `LFO_GLOBAL_2`, **`SIDECHAIN`** (sidechain is global). Everything from `ENVELOPE_0`
  onward is **local / per-Voice** (`kFirstLocalSource = ENVELOPE_0`).
- **All four envelopes (0-3) are patch sources**, not just 0/1.
- `X`/`Y`/`AFTERTOUCH` are the three MPE axes; `VELOCITY`/`NOTE` are note-on snapshots;
  `RANDOM` is a per-note sample-and-hold random (generated at note-on in the patch path; no
  dedicated file). The commented `kFirstUnchangeableSource = VELOCITY` (`:325`) marks where
  "static within a note" sources begin.

---

## 3. LFOs (`lfo.h`, `definitions_cxx.hpp`)

Reconciling the two counts:
- **`LFO_ID` enum (`definitions:407-420`)**: `LFO1_ID=0` (global), `LFO2_ID=1` (local),
  `LFO3_ID=2` (global), `LFO4_ID=3` (local), **`LFO_COUNT = 4`**. The comments confirm:
  LFO1 = global, grid-relative when synced; LFO2 = local, retriggers per note-on. So there
  are **2 global + 2 local = 4 LFO slots**, surfaced as sources `LFO_GLOBAL_1/2` and
  `LFO_LOCAL_1/2`.
- **`kNumLFOs = 2`** (`:269`) is the count *per scope* (2 global, 2 local).
- **`LFOType` (`:422`)**: `SINE, TRIANGLE, SQUARE, SAW, SAMPLE_AND_HOLD, RANDOM_WALK,
  WARBLER` (7 shapes). `RANDOM_WALK` and `WARBLER` are smooth random generators (warble =
  2nd-order filtered random, `lfo.cpp`/`lfo.h:111`).
- **`LFOConfig` (`lfo.h:26`)**: `{LFOType waveType; SyncType syncType; SyncLevel
  syncLevel;}` — sync can be free (`SYNC_LEVEL_NONE`) or tempo-locked at a sync level.
- The `LFO` class itself (`lfo.h:35`) is a phase accumulator (`uint32_t phase`) + shape
  lookup, header-inlined `render()`. Local LFO rate is patchable
  (`LOCAL_LFO_LOCAL_FREQ_1/2`); global LFO rate is `GLOBAL_LFO_FREQ_1/2`.

---

## 4. Envelopes (`envelope.h`, `definitions_cxx.hpp`)

`kNumEnvelopes = 4` (`:268`) — **this supersedes the older "2 per Voice" brief**. `param.h`
confirms 4 full envelopes: `LOCAL_ENV_0..3_SUSTAIN` (`:86-89`) and
`LOCAL_ENV_0..3_ATTACK/DECAY/RELEASE` (`:112-123`). `EnvelopeStage` (`:279`):
`ATTACK, HOLD, DECAY, SUSTAIN, RELEASE, FAST_RELEASE, OFF` (so it's actually **AHDSR** with
a hold stage + a fast-release/cull path, `kNumEnvelopeStages = 7`). The `Envelope` class
(`envelope.h:27`) is stateless-config: `render(numSamples, attack, decay, sustain, release,
releaseTable)` is fed the per-block param values from the patcher, so attack/decay/release
*times* and sustain *level* are all mod-matrix destinations. All four envelopes are also
patch *sources* (§2). No DAHDSR/loopable-envelope features beyond AHDSR + cull.

---

## 5. Param ID system (`params/param.h`)

Namespace `deluge::modulation::params`. `using ParamType = uint8_t` (`:65`) — **note the
"some things depend on this being exactly uint8_t" warning (`:63`)**. A param = (`Kind`,
`ParamType`) wrapped in `ParamDescriptor`. `enum class Kind` (`:42`):
`NONE, PATCHED, UNPATCHED_SOUND, UNPATCHED_GLOBAL, STATIC, MIDI, PATCH_CABLE, EXPRESSION`.

Patched destinations are two contiguous enums in one ID space, grouped by combination class
via marker constants (these markers feed `Patcher::Config`):
- **`enum Local` (`:68`, → `LOCAL_LAST :126`)** per-Voice: linear (osc A/B/noise/mod
  volumes, `LOCAL_FOLD`), `FIRST_LOCAL_NON_VOLUME` (`:79`: mod/carrier feedbacks, LPF/HPF
  resonance, the 4 env sustains, LPF/HPF morph), `FIRST_LOCAL__HYBRID` (`:94`: osc A/B phase
  width, osc A/B wave index, pan), `FIRST_LOCAL_EXP` (`:102`: LPF/HPF freq, all pitch
  adjusts, **`LOCAL_LFO_LOCAL_FREQ_1/2`**, and **all 4 envelopes' attack/decay/release**).
- **`enum Global` (`:131`, `FIRST_GLOBAL = LOCAL_LAST`)** per-Sound: post-FX / post-reverb
  volume, reverb amount, mod-fx depth, delay feedback, then exp group (delay rate, mod-fx
  rate, `GLOBAL_LFO_FREQ_1/2`, `GLOBAL_ARP_RATE`), ending `GLOBAL_NONE`.
- **`kNumParams = GLOBAL_NONE` (`:253`)** = count of patchable (Local+Global) destinations.

Non-patchable params live above `UNPATCHED_START = 90` (`:171`): `UnpatchedShared` (`:177`,
stutter/bass/treble/SRR/bitcrush/mod-fx/sidechain-shape/comp-threshold + a large arp block),
`UnpatchedSound` (portamento), `UnpatchedGlobal` (`:218`, mod-fx, delay, arp rate, pan,
LPF/HPF freq/res/morph, reverb send, volume, sidechain volume, pitch, tempo). `Static`
(`:241`, e.g. `STATIC_SIDECHAIN_ATTACK/RELEASE/VOLUME`) and `PATCH_CABLE = 190` (`:250`)
finish the space. The whole thing compresses into one array bounded by
`kUnpatchedAndPatchedMaximum = kMaxNumUnpatchedParams + UNPATCHED_START` (`:260`).

---

## 6. Param storage / automation / MIDI

- **`ParamSet`** (`param_set.h/.cpp`) — array of `Param`s; subclasses `PatchedParamSet`,
  `UnpatchedParamSet`. Each `Param` holds user/automation value + per-block final value.
- **`ParamManager`** (`param_manager.h/.cpp`) — owns the param sets + the `PatchCableSet`
  for a preset/ModControllable; the bridge object both UI and audio engine reference.
- **`ParamCollection`** (`param_collection.h/.cpp`) — abstract base unifying patched,
  unpatched, MIDI, expression and patch-cable collections (tick/automation/value access).
- **`AutoParam`** (`automation/auto_param.h/.cpp`) — per-param automation as a
  `ParamNodeVector` of interpolated nodes (clip automation; groovebox-flavoured, mostly
  orthogonal to live routing but reused for cable depths).
- **MIDI/expression** (`midi/`) — `MIDIParamCollection`/`MIDIParam` (CC→param, MIDI-learn);
  `midi_knob_array` binds physical/MIDI knobs to params. Expression flows via an
  `ExpressionParamSet`; `kNumExpressionDimensions = 3` (`:929`, `Expression` enum
  `X_PITCH_BEND, Y_SLIDE_TIMBRE, Z_PRESSURE`) = the X/Y/AFTERTOUCH sources.

---

## 7. Macros — the gold-knob ModKnob system (`knob.h`)

`knob.h` (`:24`): base `Knob` holds a `ParamDescriptor paramDescriptor`. `MIDIKnob` (`:34`)
binds a `LearnedMIDI` input (relative / 14-bit / CC). `ModKnob` (`:46`) is the gold-encoder
binding — always relative, 7-bit. Sizing: `kNumModButtons = 8` (`:86`) ×
`kNumPhysicalModKnobs = 2` (`:477`) = **16 assignable knob "pages"** (8 mod-button rows × 2
gold encoders), plus 4 gold-knob indicator LEDs (`kNumGoldKnobIndicatorLEDs = 4`). Each
ModKnob points at exactly one `ParamDescriptor` (a param **or** a patch-cable depth) — it is
*pointer assignment*, **not** a value-blending macro engine like Hydrasynth's 8 macros (no
"macro = weighted fan-out to N destinations" object exists). For the 7-seg unit, this 8×2
grid + the RGB pad matrix is the primary hands-on surface; a macro layer (see §8) slots here.

---

## 8. RECOMMENDATIONS — scaling to Virus/Hydrasynth-class modulation

**Core constraint.** Sources (`PatchSource`) and destinations (`Local`/`Global`) are
compile-time `uint8_t` enums; patched-param buffers are per-Voice arrays sized by them; cable
capacity is `kMaxNumPatchCables = kNumUnsignedIntegersToRepPatchCables*32`. The work splits
into three independent levers:

1. **More slots (Hydrasynth 32-row / Virus 6-slot).** Cheapest. Bump
   `kNumUnsignedIntegersToRepPatchCables` (2 → 64 cables, 3 → 96). Cost = a few more 32-bit
   mask words + `sizeof(PatchCable)` per slot, allocated **per ParamManager (preset), not per
   voice** — modest RAM. **But** several structures assume the source/cable bitmask fits one
   `uint32_t`: `Destination::sources` (`patch_cable_set.h:36`) and the combine loops use a
   single 32-bit `sources` word. Going past 32 *sources* needs wider masks; going past 32
   *cables* mostly needs the array + `numPatchCables`/`firstCable`/`endCable` (`uint8_t`,
   fine to 255). Also do the array → dynamic-memory TODO (`:110`). Net: 32→64 cables is easy;
   it's the **32-source bitmask** that's the real ceiling. **First step: raise cable cap +
   build a flat 32-row matrix browser** (the engine already supports the slots; only the
   per-source menu UI needs a flat view).

2. **More sources (LFOs / envs / macros as sources).** Each is a new `PatchSource` value;
   position relative to `kFirstLocalSource` decides global vs per-Voice cost. Per-Voice
   sources cost state in `Voice` × `kNumVoicesStatic (24)`. Cheap wins: envelopes 2/3 and
   local LFO slots **already exist** — adding more local LFOs means more per-voice phase
   state ×24. **Critical:** `Destination::sources` and `sourcesPatchedToAnything[2]` are
   `uint32_t` — we currently have 15 sources, so there's headroom to ~32 before the bitmask
   must widen to `uint64_t`/array. Budget for that when adding LFO 5+/macros.

3. **More destinations.** Each is a new `Local`/`Global` enum entry **placed in the correct
   combination block** (`FIRST_LOCAL_NON_VOLUME` / `_HYBRID` / `_EXP`) and reflected in
   `Patcher::Config` boundaries, plus display-name + file-serialization (heed the "ANY TIME
   YOU UPDATE THIS LIST" notes at `param.h:130, 175`). Cost: one slot in every per-Voice
   param buffer ×24 voices. Because `ParamType` is `uint8_t` (`:63`), the **total** patched +
   unpatched + static + placeholder IDs must stay < 256 (today the space runs to ~190+; a
   full Virus-Ti destination set would force `ParamType` → `uint16_t`, a wide-ranging audit).

**Macro engine (highest leverage, fits the 7-seg goal).** Add `MACRO_0..7` as new global
`PatchSource`s: a macro's *value* is set by a gold knob / pad, and it fans out through
ordinary cables to many destinations. This **reuses the whole matrix** (macro → cable → dest)
and needs only 8 enum values + 8 `int32_t` of per-Sound state + binding into the
`kNumModButtons × kNumPhysicalModKnobs` ModKnob grid — but watch the 32-source bitmask
(15 + 8 = 23, still safe). This gives Hydrasynth-style macros without touching the combine
math.

**Range / source-to-source.** Already present (`rangeAdjustmentPointer` +
`combineCablesLinearForRangeParam` + `Kind::PATCH_CABLE`), one level deep = Virus parity. A
fully-routable "any slot's depth is a destination" matrix is already expressible; only UI to
surface depth-of-cable as a target is missing.

**Suggested priority:** (1) raise cable cap (32→64) + flat matrix browser; (2) `MACRO_0..7`
sources bound to the gold-knob grid; (3) more local LFOs / wider use of env 2/3 as sources;
(4) selectively add high-value destinations into the right combination block per new
oscillator/filter. Defer widening the source bitmask past 32 and `ParamType` past uint8 until
those budgets are actually hit.

---

## 9. Key file / symbol index

- Matrix: `modulation/patch/patcher.{h,cpp}` (`Patcher`, `Patcher::Config`, `Globality`),
  `patch_cable.{h,cpp}` (`PatchCable`, `Polarity`), `patch_cable_set.{h,cpp}`
  (`PatchCableSet`, `Destination`, `CableGroup`, `getParamId`/`dissectParamId`).
- Params: `modulation/params/param.h` (`Kind`, `ParamType`, `Local`/`Global`/`Unpatched*`,
  `kNumParams`), `param_descriptor.h`, `param_set.{h,cpp}`, `param_manager.{h,cpp}`,
  `param_collection.{h,cpp}`, `param_node{,_vector}.{h,cpp}`.
- Sources: `modulation/lfo.{h,cpp}` (`LFO`, `LFOConfig`), `modulation/envelope.{h,cpp}`
  (`Envelope`, `EnvelopeStage`), `modulation/sidechain/sidechain.{h,cpp}`.
- Macros / knobs: `modulation/knob.h` (`Knob`/`MIDIKnob`/`ModKnob`),
  `modulation/midi/midi_knob_array.{h,cpp}`.
- Automation / MIDI / expression: `modulation/automation/auto_param.{h,cpp}`,
  `copied_param_automation.h`, `modulation/midi/midi_param*.{h,cpp}`.
- Constants (`src/definitions_cxx.hpp`): `kNumModButtons:86`, `kNumEnvelopes:268`,
  `kNumLFOs:269`, `kMaxNumVoicesUnison:272`, `kNumUnsignedIntegersToRepPatchCables:276`,
  `kMaxNumPatchCables:277` (=32), `EnvelopeStage:279`, `PatchSource:298`,
  `kLastPatchSource:320`, `kNumPatchSources:321` (=15), `kFirstLocalSource:324`,
  `LFO_ID/LFO_COUNT:407-420` (=4), `LFOType:422` (7 shapes), `kNumPhysicalModKnobs:477`,
  `kNumGoldKnobIndicatorLEDs`, `kNumSources:533` (=2 oscillators), `kNumExpressionDimensions:929`.
