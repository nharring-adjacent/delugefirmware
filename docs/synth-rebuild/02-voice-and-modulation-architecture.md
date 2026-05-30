# 02 — Voice & Modulation Architecture

> *The skeleton everything else hangs on. Sound sources ([doc 03](03-sound-source-library.md)) plug
> into the voice slots defined here; the performance UX ([doc 05](05-performance-ux-7seg.md)) drives
> the macros and mod matrix defined here; the SysEx/OSC surface ([doc 06](06-programming-surface-sysex-osc.md))
> addresses the param IDs defined here. Get this right and the rest is "fill in the slots."*
>
> Grounding: [`research/codebase-01-voice-engine.md`](research/codebase-01-voice-engine.md),
> [`research/codebase-04-modulation.md`](research/codebase-04-modulation.md),
> [`research/external-01-virus-ti2.md`](research/external-01-virus-ti2.md),
> [`research/external-02-hydra-peak-iridium.md`](research/external-02-hydra-peak-iridium.md).
> Platform reality check: [`01-platform-constraints.md`](01-platform-constraints.md).

---

## 0. The thesis in one paragraph

Keep the Deluge's proven runtime (dynamic voice pool, per-block-interpolated fixed-point render,
`cpuDireness` culling) and **deepen the static shape it renders into**. Concretely: generalize a
`Source` into a **model-tagged oscillator slot** (Iridium's killer idea), **add a third source slot**
so we can be honestly "3 oscillators + sub + noise + ring", **break the "exactly 2 sources" ring/FM
assumption** into an explicit per-voice mix/route graph, **widen the mod matrix** to a flat
Hydrasynth-style route list with **macros** and **animate** gestures as first-class sources, and let
**polyphony float** against per-voice cost on the existing 24-voice global pool. None of this is a
rewrite of the render loop; it is renegotiating compile-time ceilings and adding a thin routing layer.

---

## 1. Current architecture recap & the hard ceilings

### 1.1 The containment tree (what renders today)

```
SoundInstrument                      (preset/patch; one per synth track)
 └─ Sound  (= ModControllableAudio)  (timbre + global mod + insert FX)
      ├─ Source sources[kNumSources=2]        (the 2 oscillator/sample slots — CONFIG)
      ├─ Patcher ×2 (local + global), globalLFO, globalLFO2, paramManager
      └─ Voice ×N  (from the GLOBAL 24-voice pool)
           ├─ Envelope envelopes[kNumEnvelopes]      (per-note)
           ├─ LFO lfo (local), FilterSet filterSets[2]  (L/R)
           ├─ int32_t sourceValues[kNumPatchSources]    (resolved mod sources)
           └─ VoiceUnisonPart unisonParts[kMaxNumVoicesUnison=8]
                └─ VoiceUnisonPartSource sources[kNumSources=2]
                     └─ oscPhase / WaveTable* / DX7Voice* / VoiceSample*
```

`Source` means **oscillator/sound-source**, not modulation source (that is `PatchSource`) — the most
confusing naming in the codebase (codebase-01 §1). `Sound` owns *configuration*; `Voice` owns *per-note
runtime*; `VoiceUnisonPartSource` is where phase/wavetable/DX7-operator/sample state actually lives,
one per (unison × osc) (codebase-01 §1, `voice_unison_part_source.h:36`).

### 1.2 How a note becomes audio (the render contract new sources must honor)

1. note → `MelodicInstrument` → arpeggiator → `Sound::noteOnPostArpeggiator` (`sound.cpp:1850`).
2. reuse (mono/legato) or cull-within-sound or `AudioEngine::solicitVoice` (`sound.cpp:1903-1905`,
   `audio_engine.cpp:1623`) — O(1) pop from the intrusive free list, else steal by
   `getPriorityRating()`.
3. each block, `Sound::render` (`sound.cpp:2789`) iterates `activeVoices` → `Voice::render`
   (`voice.cpp:1296`): `Patcher::performInitialPatching/performNeatly` resolves the matrix into
   `sourceAmplitudes[2]` / cutoff / res → `renderBasicSource` per osc (`voice.cpp:~1697`, marked
   *"the expensive bit"*) → `FilterSet` (marked *"also costly"*) → VCA → mix.
4. **Per-block vs per-sample (the iron law, [doc 01](01-platform-constraints.md) §2):** envelope-stage
   transitions and LFO/mod-matrix resolution happen at block start; amplitude/cutoff/wave-index/FM-amount
   are **linearly interpolated per-sample** via `*Increment` fields. Pitch and resonance step (inaudible).
   **Any new source or mod target that would zipper must be made per-block-interpolatable, exactly like
   the engine already does.**

### 1.3 The hard ceilings (compile-time, wired into fixed-size arrays)

| Ceiling | Const | Value | Where it bites |
|---|---|---|---|
| Oscillators / voice | `kNumSources` | **2** | `Source sources[2]`, `phaseIncrements[2]`, `sourceAmplitudes[2]`, `VoiceUnisonPartSource sources[2]` — dozens of arrays (codebase-01 §3) |
| FM modulators | `kNumModulators` | **2** | `modulatorTranspose[2]={0,-12}` (`sound.h`) |
| Unison / note | `kMaxNumVoicesUnison` | **8** | `unisonParts[8]` always allocated (codebase-01 §4) |
| **Global** voice pool | `kNumVoicesStatic` | **24** | `std::array<Voice,24>` — hard polyphony ceiling for the *whole instrument*, not per-track (codebase-01 §2) |
| Envelopes / voice | `kNumEnvelopes` | **4** | AHDSR (+HOLD, FAST_RELEASE); all 4 are patch sources (codebase-04 §4) |
| LFOs | `kNumLFOs` / `LFO_COUNT` | **2 per scope / 4** | 2 global + 2 local (codebase-04 §3) |
| Patch cables | `kMaxNumPatchCables` | **32** | `kNumUnsignedIntegersToRepPatchCables=1`×32 (codebase-04 §1) |
| Patch sources | `kNumPatchSources` | **15** | bitmask `Destination::sources` is one `uint32_t` (codebase-04 §2) |
| Param IDs | `ParamType` | **`uint8_t` → `uint16_t`** | **DECIDED ([ADR-002](decisions.md)):** widen to `uint16_t` — the ~190-of-256 space can't hold doc 03's breadth (§4.3). Preset/SysEx-safe (string-keyed). |
| Expression dims | `kNumExpressionDimensions` | **3** | MPE X/Y/Z (codebase-04 §6) |

> **Key insight (codebase-01 §2, §6):** bumping `kNumVoicesStatic` linearly multiplies a large static
> `sizeof(Voice)` array *and* the per-block `activeVoices` scan. Adding per-voice mod sources (LFOs,
> envelopes) costs per-voice state ×24. The cheapest expansions are **per-preset** (cables, macros),
> not **per-voice** (oscillators, LFOs).

---

## 2. Target voice structure

### 2.1 Decision: extend to **3 source slots** (`kNumSources = 2 → 3`)

**Verdict: go to 3.** Justification:

- The north star is explicit: "3 oscillators + sub + noise + ring mod" (external-01 §0,1; vision doc
  §"north-star"). Hydrasynth, Peak/Summit, and Iridium are *all* 3-oscillator (external-02 §1,2,3).
  Two slots cannot be a Virus without faking it.
- The third slot is **per-voice cost ×24** — the expensive kind of expansion (§1.3). We mitigate by
  making slot 3 (a) **optional per patch** (an `OscType::NONE`/disabled model costs ~nothing in
  `renderBasicSource`) and (b) the natural home for the cheap models (sub/sine), so the *common* patch
  is still 2 active sources.
- **Cost class: moderate.** Roughly +50 % oscillator render in fully-3-osc patches → polyphony floats
  down accordingly via `cpuDireness` ([doc 01](01-platform-constraints.md) §4). We never promise a
  voice count; we promise "3 osc patches are heavier, the pool drains faster," which is already how the
  engine behaves.

**The cost of the change is breadth, not depth:** `kNumSources` is referenced across `Source[]`,
`phaseIncrements[]`, `sourceAmplitudes[]`/`Increments[]`, `VoiceUnisonPartSource[]`, and the
SUBTRACTIVE-sum / RINGMOD-multiply / FM dispatch in `renderBasicSource` (codebase-01 §3). Every one of
these is a mechanical `[2] → [kNumSources]` widening **except** the topology code in §2.3, which assumes
exactly two. That assumption is the real work.

> **Do NOT make `kNumSources` patch-configurable beyond a fixed compile-time max.** Variable per-patch
> array sizes would force dynamic allocation in the hot `Voice` object (no per-note heap alloc today,
> codebase-01 §2). Fix the ceiling at 3 (or 4 — see open decisions); disable unused slots at runtime.

### 2.2 The model-tagged source slot (Iridium's pluggable-model idea)

Generalize `Source` from "an `OscType`" into a **model-tagged slot** behind one uniform interface
(external-02 §3,5 — *the single most important borrow*). **Decision ([ADR-001](decisions.md)): the slot's
model tag stays `OscType` — we *extend* the existing enum, we do not add a parallel `SourceModel` type.**
`OscType` is already threaded through dozens of sites (render dispatch, serialization strings, menus,
ringmod ordering) and is the term synth players expect; a second enum would duplicate all of that for no
user-visible gain. Today `OscType` (`definitions_cxx.hpp:367`) is exactly `SINE, TRIANGLE, SQUARE,
ANALOG_SQUARE, SAW, ANALOG_SAW_2, PHASE_DISTORTION, WAVEFOLDER, WAVETABLE, HYPERSAW, SUPERSAW, SAMPLE, DX7,
INPUT_L, INPUT_R, INPUT_STEREO` (codebase-01 §3) — already a mix of true models. We formalize the slot so
each one picks an `OscType` and exposes a **small, model-specific param set** rendered through the same
`renderBasicSource` dispatch.

The model catalogue and *how it scales without exploding a 4-digit menu* live in
[doc 03](03-sound-source-library.md), which uses a **two-tier** scheme over the same `OscType`:

- **Tier 1 — first-class `OscType` entries** for the everyday palette: the list above, plus appended
  `NOISE` and `NONE` (disabled slot — slot 3's default; ~free in `renderBasicSource`), a hard-sync flag,
  and the sub. One enum value, one render arm, a direct menu entry.
- **Tier 2 — a few *macro* `OscType` values** (`MACRO`/`RESONATOR`/`PHYSICAL`) that each own a
  `czShape`-style **model sub-selector** plus three normalized macros (Harmonics/Timbre/Morph). This is how
  the dozens of Mutable-port and exotic models land behind one menu entry — Plaits' own UX.

So "add a model" means **append an `OscType`** (Tier 1) or **register a sub-model under a macro `OscType`**
(Tier 2) — the recipe in [doc 03](03-sound-source-library.md). `OscType` is its own `uint8_t` enum (~16
values today; dozens is fine) and does **not** share the `ParamType` budget of §4.3.

Each model declares a **CPU cost class** (cheap/moderate/heavy/solo-ish, [doc 01](01-platform-constraints.md)
§4); the per-voice render sums declared costs and `cpuDireness` does the rest. The 7-seg UX
([doc 05](05-performance-ux-7seg.md)) recolours the encoder LEDs per model — "the encoders' meanings
change with the chosen model" (external-02 §3). This doc only fixes the
**slot contract**: `{ OscType model; int32_t transpose, cents; small param block; mix level; pan; }`.

### 2.3 Breaking the "exactly 2 sources" ring/FM assumption — explicit mix/route graph

Today `SynthMode {SUBTRACTIVE, RINGMOD, FM}` (codebase-01 §3) hard-codes two operations on exactly two
sources: SUBTRACTIVE = `s0+s1`, RINGMOD = `s0*s1`, FM = `s0` phase-modulates `s1`. With three slots this
2-operand model collapses. Replace the global `SynthMode` with a **small fixed per-voice combine graph**
— the Virus model of "many cheap hardwired paths + a sub/noise/ring block" (external-01 §1.4–2;
external-02 §2 "topology matters"):

```
per-source:  level, pan, [enable]                       → all feed the MIX BUS
ring block:  RING_AB = src[A] * src[B]   (level)         (Virus Osc1×Osc2, ext-01 §2)
ring block:  RING_BC = src[B] * src[C]   (level)         (generalized; optional)
FM graph:    a small fixed routing — see below
sub osc:     square/tri, -1/-2 oct, own level            (Virus sub, ext-01 §1.3)
noise:       white + COLOR tilt, own level               (Virus noise, ext-01 §2)
```

**FM topology — keep it bounded, not a free N-op matrix.** A fully general operator matrix is *new
architecture, not an extension of `SynthMode::FM`* (codebase-01 §7.5). Three escalating options:

| Option | What | Cost | Verdict |
|---|---|---|---|
| **A. 2-op pairs** | keep osc→osc PM between adjacent slots (A→B, B→C), each with FM_AMOUNT (the Hydrasynth "FM-Lin mutator" shape, ext-02 §1) | cheap/moderate | **v1 default** — generalizes the existing 2-op path |
| **B. fixed 3-op chain + feedback** | A→B→C linear chain, optional self-feedback (the existing `renderFMWithFeedback` already does feedback, codebase-01 §3) | moderate | **v2**, small superset |
| **C. free N-op algorithm** | a routable operator matrix with selectable algorithms | heavy / large per-voice state | **defer** — the **DX7 slot model (§2.4) already gives 6-op** for patches that want it |

The "exactly 2" assumption is thus replaced by an **explicit, fixed-size route record** in `Sound`
config (per-source level/pan + ring-enable bits + a 2- or 3-entry FM-amount table), resolved per-block
like everything else. This is data, not new render kernels for option A — we reuse `renderBasicSource`
and the existing PM/ring math, just driven by an explicit table instead of a 3-way enum.

> **Borrow — Hydrasynth mutators (ext-02 §1):** rather than bolt sync/PW/FM onto the topology, model
> them as a per-source **2-stage mutator chain** (mode + depth + one mode-param): `FM-Lin, Wavestack
> (=our supersaw generalized), HardSync, PW/PW-Squeeze, Harmonic, PhazDiff`. Each is "1 depth + 1
> mode-param" → trivially two encoders, and it keeps the *slot* interface clean while delivering
> sync/PWM/FM. **Recommend mutators as the v2 home for osc-sync and PWM** (currently only implicit in
> ANALOG_SQUARE / pulse width). Doc 03 details the mutator DSP.

### 2.4 The 6-op DX7 engine's role

The DX7 engine (`dsp/dx/`, `DX7Voice`/`DxPatch`, already integrated, codebase-01 §3) stays as a **slot
model** (`OscType::DX7`), not as a parallel synth mode. Rationale:

- It is *already* per-`VoiceUnisonPartSource` state (`DX7Voice* dxVoice`), so it composes with unison
  and the voice pool for free.
- Treating it as one slot means a patch can be **DX7 in slot A + VA in slot B + sub** — exactly the
  kind of hybrid the Iridium "Kernels" model enables (external-02 §3.5) but without us building a new
  operator matrix.
- **Cost class: heavy.** Six operators per unison-part; polyphony floats hard when DX7 is the model.
  Keep `DX7`/`DX7_2` cartridge SysEx import (existing) as the patch-data path.

So we get general N-op FM *for the patches that ask for it* via the DX7 slot, while the everyday FM
(option A/B, §2.3) covers metallic/bell flavor on top of VA without the DX7 cost. This is the
deliberate split codebase-01 §7.5 calls for.

### 2.5 Sub-oscillator

Add a dedicated **sub block** (not a stolen source slot): square or triangle, −1/−2 octave below
slot A, own mix level (external-01 §1.3). Cheapest possible source (one band-limited phasor). Two
implementation choices:

- **As part of the mix bus** (recommended): a lightweight phasor in `Voice` outside the `Source[]`
  array, summed pre-filter. Keeps all three model slots free for "real" oscillators.
- *Not* as a 4th `Source` slot — that would pay full slot machinery for a fixed cheap waveform.

### 2.6 Noise & ring mod

- **Noise:** white generator + **COLOR** tilt control (dark→bright one-pole tilt = cheap filtered
  noise, external-01 §2), own level into the mix bus. Expose as both a mix-bus block *and* a
  `OscType::NOISE` so it can occupy a full slot when used as an excitation source for Karplus /
  modal (doc 03).
- **Ring mod:** generalize the existing RINGMOD multiply into the **ring block** (§2.3): `RING_AB`
  (Virus parity) plus optional `RING_BC` with three slots. Level-balanced into the mix (external-01
  §2). The current `kLastRingmoddableOscType = ANALOG_SAW_2` subset constraint (codebase-01 §3) should
  be re-examined — with explicit ring blocks, any band-limited model should be ring-able.

### 2.7 Per-voice signal path (target)

```
  [slot A model]──┐
  [slot B model]──┼─▶ MUTATORS (per-source) ─▶ ┐
  [slot C model]──┘                            │
  [sub osc]──────────────────────────────────▶ ├─▶ MIX BUS ─▶ DUAL FILTER ─▶ SATURATION ─▶ VCA ─▶ pan
  [noise (COLOR)]────────────────────────────▶ │     (FilterSet ×2, routings)  (per-voice    (amp env)
  [ring AB / ring BC]────────────────────────▶ ┘      doc 03 detail            shaper, ext-02 §2.7)
       ▲ FM graph (A→B→C, §2.3)
```

- **Dual filter:** the existing `FilterSet` (Moog ladder 12/24 dB +drive, SVF band/notch/morph, HP
  ladder) with `FilterRoute {HIGH_TO_LOW, LOW_TO_HIGH, PARALLEL}` is already Iridium-class topology
  (external-02 §3; codebase-01 §3). [doc 03](03-sound-source-library.md) owns adding comb/formant
  models and the Virus "Serial 4 / Serial 6 / Parallel 4 / Split" routing names (external-01 §3.2).
- **Saturation as a first-class voice stage** (Peak/Summit borrow, external-02 §2.7; Virus saturation
  curves, external-01 §3.3): the engine already has `clippingAmount` + `LOCAL_FOLD` (wavefolder) as a
  *patchable* param (codebase-01 §3, codebase-04 §5). Foreground it as a routable per-voice stage with
  pre/post-filter placement and curve-type selection. **This is config + routing, not new DSP.**

### 2.8 Unison (up to 8 — repurpose, don't rebuild)

The existing unison machinery is a **free stacked-oscillator engine**: each `Voice` always holds
`unisonParts[8]`, each with its own `VoiceUnisonPartSource sources[kNumSources]`; only the first
`numUnison` are active; detune + stereo-spread are per-part pitch/pan offsets (codebase-01 §4). With
`kNumSources=3` a fully-unison'd note is up to **8 × 3 = 24 oscillators per voice** (was 16) — bounded
hard by `cpuDireness` and the 24-voice pool. Borrows to layer on top of the existing machinery:

- **Unison LFO phase offset** between parts (Virus, external-01 §7) — cheap, big movement payoff.
- **Wavestack-as-mutator** (Hydrasynth, external-02 §1) — supersaw generalized so unison-style stacking
  works on *any* model, not just SUPERSAW's internal 7-saw spread.
- Keep `unisonDetune` (default 8) and `unisonStereoSpread`; expose pan-spread as the Virus "pan spread
  in unison" (external-01 §4.2).

---

## 3. Polyphony philosophy — let it FLOAT

**Do not pick a target voice count.** The engine is *built* to float polyphony with load:
`AudioEngine::allowedToStartVoice()`, `cpuDireness` (0–14), `cullVoice` by `getPriorityRating()`, and
the variable 1–128-sample render window that lengthens under load (codebase-01 §2,5;
[doc 01](01-platform-constraints.md) §2,4). We adopt this wholesale: **each source model + mutator +
filter + saturation declares a relative cost class; the per-voice cost is the sum; the 24-voice global
pool drains as deep as the patch allows.** A 3-osc DX7-in-a-slot unison-8 patch is mono-ish; a single
VA saw is many-voice. That is the correct behavior, not a bug to hide.

### 3.1 The 24-voice global pool: keep it, but renegotiate the cap thoughtfully

`kNumVoicesStatic = 24` is the *whole-instrument* ceiling, shared by all sounds (codebase-01 §2).
For a single-patch performance synth (we trade multitimbrality for one deep patch, [doc 08](08-roadmap-and-phasing.md))
24 voices to **one** patch is far more than the Virus-removed multitimbral split assumed. Trade-offs:

| Lever | Effect | Cost |
|---|---|---|
| Keep 24 | one patch can use all 24 | `sizeof(Voice)` grows with `kNumSources=3` (more `VoiceUnisonPartSource`), so the static array grows even at 24 |
| Raise (e.g. 32) | more headroom for cheap patches | linear `sizeof(Voice)`×N static RAM + per-block `activeVoices` scan; risky given §1 memory map (1 MB internal) |
| **Lower the static cap, raise effective use** | smaller static array; rely on float-down | safest given the bigger `Voice` |

**Recommendation:** hold `kNumVoicesStatic` at 24 initially, **measure `sizeof(Voice)` after the
`kNumSources=3` widening** (the dominant fixed cost, codebase-01 §6), and only then decide. Bumping it
is a one-line const but multiplies the largest static allocation in the engine — defer until profiled.

### 3.2 One global pool vs per-engine arenas

The briefs surface a real tension: heavy models (granular, DX7, modal banks) have very different
per-voice footprints than cheap VA. Two designs:

- **One global pool (status quo, recommended for v1).** Simplest; the priority-rating stealer and
  `cpuDireness` already arbitrate fairly. A single `Voice` object is **model-agnostic** (it dispatches
  on `SourceModel` inside `renderBasicSource`), so one pool naturally hosts any mix of models.
- **Per-engine arenas (defer).** Separate pools for "cheap VA" vs "heavy granular/DX7" would bound the
  worst case and let heavy models pre-allocate large per-voice buffers without bloating every `Voice`.
  But it fragments the steal logic and the free list, and our single-patch focus means contention is
  low. **Only revisit if a heavy model's per-voice state (e.g. granular grain tables, modal banks)
  makes a uniform `Voice` object wastefully large** — at which point the answer is likely
  *SDRAM-backed, `Stealable` side-buffers* (codebase-01 §6, the existing sample-cache mechanism) rather
  than separate pools.

> **Open decision → roadmap:** if `sizeof(Voice)` after widening forces a smaller pool than 24, prefer
> **heavy-model side-state in SDRAM via `Stealable`** over per-engine arenas. (Feeds
> [doc 08](08-roadmap-and-phasing.md) Phase 1/3.)

---

## 4. Modulation matrix — to a Virus/Hydrasynth-class matrix

### 4.1 What we have (codebase-04 §1)

A real but small matrix: `Patcher` (per-block evaluator, local + global instances) + `PatchCableSet`
(`PatchCable patchCables[kMaxNumPatchCables=32]`) + `PatchCable` (`from` source, `Polarity`,
`destinationParamDescriptor`, **an `AutoParam` depth** — so cable depth is itself automatable, and
`rangeAdjustmentPointer` for source-to-source). Combination math is **per-param-Kind**
(Linear / Volume / Hybrid / Exp), encoded as contiguous boundaries in `Patcher::Config`
(`firstNonVolume/firstHybrid/firstExp`). **This per-Kind contiguity is the most important structural
fact:** adding a destination means slotting it into the right contiguous block (codebase-04 §1,5).

We are *already at 32 cables* — at raw parity with Hydrasynth's 32 routes (codebase-04 §1). The gap is
**sources, fan-out ergonomics, and UI**, not slot count.

### 4.2 Target sources (`PatchSource` today = 15; codebase-04 §2)

Current: `LFO_GLOBAL_1, LFO_GLOBAL_2, SIDECHAIN` (global) · `ENVELOPE_0..3, LFO_LOCAL_1, LFO_LOCAL_2,
X, Y, AFTERTOUCH, VELOCITY, NOTE, RANDOM` (local). Target additions, with placement cost:

| Source | Borrow | Add cost |
|---|---|---|
| **MACRO_0..7** | Hydrasynth 8 macros (ext-02 §1,5) | **8 global** sources → 8×`int32_t` per-Sound state. Highest leverage. |
| **ANIMATE_0..1(+)** | Peak/Summit Animate pads (ext-02 §2) | global momentary sources; ~free |
| **KEY_FOLLOW** | Virus bipolar keyfollow (ext-01 §3.1) | derivable from NOTE; cheap (may already be expressible via NOTE) |
| **LFO 5+** | Hydrasynth 5 LFOs (ext-02 §1) | **per-voice** if local → state ×24; prefer more *global* LFOs first (§5) |
| **MOD_WHEEL / breath / CC** | Virus matrix sources (ext-01 §6) | route via MIDI→param; may not need dedicated `PatchSource` |
| **audio-rate source?** | (experimental) | **defer** — audio-rate modulation breaks the per-block model (§1.2); only the FM graph (§2.3) does audio-rate, and it lives in render, not the matrix |

**The bitmask ceiling is the gate (codebase-04 §2,8):** `Destination::sources` and
`sourcesPatchedToAnything[2]` are single `uint32_t`s. We have 15 sources; **15 + 8 macros + 2 animate +
key-follow = ~26, still < 32** → safe without widening. Adding LFO 5+ as *local* sources is what
finally pushes past 32 and forces `uint64_t`/array masks — **budget that explicitly; defer it.**

### 4.3 Target destinations (every continuous param; codebase-04 §5,8)

Destinations are the `Local`/`Global` param enums (per-Voice / per-Sound), one ID space, `kNumParams =
GLOBAL_NONE`. New oscillator-model params (wave index, scan, density/spread, grain pos, FM amount, sub
level, noise color, saturation amount) each become a **new `Local` entry placed in the correct
combination block** (`FIRST_LOCAL_NON_VOLUME` / `_HYBRID` / `_EXP`) and reflected in `Patcher::Config`
boundaries + display names + serialization (heed the *"ANY TIME YOU UPDATE THIS LIST"* notes,
`param.h:130,175`). **The cap — and the decision:** `ParamType` is `uint8_t` today; total
patched+unpatched+static+placeholder must stay < 256, and the space already runs to ~190+ (codebase-04 §8)
— doc 03's breadth (new oscillator-model params + filter-model params + FX-as-destination) would blow it.
**Decided ([ADR-002](decisions.md)): widen `ParamType` to `uint16_t`. Mandatory and scheduled early
([doc 08](08-roadmap-and-phasing.md) Phase 1), *before* the breadth lands — not deferred to a ~230
threshold.** The migration is a fair amount of work (every `ParamType`-typed array, `switch`, and binary
packer) but **not a preset/SysEx break**: presets and the SysEx/OSC surface address params by *file-string*,
not raw index ([doc 06 §1.3](06-programming-surface-sysex-osc.md)), so on-disk and on-wire formats are
insulated. It is an internal-representation change.

Make **FX and (kept) arp params destinations too** (Hydrasynth routes ~191 dests incl. FX/arp,
ext-02 §1) — most already exist as `UnpatchedGlobal`/`UnpatchedShared` params (codebase-04 §5).

### 4.4 Depth / scaling / curves / source-to-source

- **Depth & polarity:** per-cable signed `int32_t`, UI ±50 (`kMaxMenuPatchCableValue=5000`), UNIPOLAR/
  BIPOLAR via `toPolarity()` (codebase-04 §1). Keep.
- **Curves:** combination is per-Kind (Linear/Volume/Hybrid/Exp). For Hydrasynth-style **per-route
  curve shaping** (lin/exp/log/S), add an optional curve LUT applied to the source value before combine
  — a small per-cable field, applied in `cableToLinearParam`/`cableToExpParam`. **Moderate; defer to
  after the flat-matrix UI.**
- **Source-to-source / mod-of-mod:** already present **one level deep** via `rangeAdjustmentPointer` +
  `combineCablesLinearForRangeParam` + `Kind::PATCH_CABLE` (codebase-04 §1,8 — Virus parity). Hydrasynth
  wants **mod-slots-as-destinations generally** (LFO→LFO-rate, ENV→LFO-depth, route→route-depth,
  ext-02 §1). LFO-rate and env-time are *already* patchable destinations (`LOCAL_LFO_LOCAL_FREQ_1/2`,
  env attack/decay/release, codebase-04 §3,4) so **mod-of-mod is already expressible — only the UI to
  pick "a cable's depth" as a target is missing** (codebase-04 §8).

### 4.5 Sizing the bigger matrix (the concrete plan, codebase-04 §8)

Three independent levers, cheapest first:

1. **More slots:** bump `kNumUnsignedIntegersToRepPatchCables` (1→2 = 64 cables, →3 = 96). Cost = a few
   mask words + `sizeof(PatchCable)` per slot, **per ParamManager (preset), not per voice** → modest
   RAM. Also do the `patchCables[]` array → dynamic-memory TODO (`patch_cable_set.h:110`). **32→64 is
   easy.**
2. **More sources:** §4.2 — stay under the 32-source `uint32_t` bitmask as long as possible.
3. **More destinations:** §4.3 — stay under the 256-ID `uint8_t` `ParamType` cap as long as possible.

**Recommended order (mirrors codebase-04 §8):** (1) raise cable cap 32→64 + **build a flat 32/64-row
matrix browser** (the slots already exist; only the per-source menu UI needs a flat `source → dest →
depth` view — Hydrasynth's killer UX, ext-02 §1); (2) add `MACRO_0..7` bound to the gold-knob grid;
(3) add `ANIMATE_0..1`; (4) selectively add high-value destinations per new model into the right
combination block. **Defer** widening the source bitmask past 32 and `ParamType` past uint8 until
actually hit.

---

## 5. LFOs, envelopes, macros

### 5.1 LFOs — beyond 2 (toward Virus 3 / Hydrasynth 5)

Current: 4 slots (2 global `LFO1/LFO3`, 2 local `LFO2/LFO4`), `LFOType {SINE, TRIANGLE, SQUARE, SAW,
SAMPLE_AND_HOLD, RANDOM_WALK, WARBLER}` (7 shapes, incl. smooth-random), `LFOConfig {waveType, syncType,
syncLevel}` with free or tempo-locked sync; the `LFO` class is a phase accumulator + shape lookup,
header-inlined `render()` (codebase-04 §3). Targets:

| Feature | Borrow | Plan |
|---|---|---|
| **More LFOs** | Virus 3 / Hydra 5 (ext-01 §5, ext-02 §1) | add **global** LFOs first (per-Sound state, cheap); add local LFOs only when willing to pay state ×24 and the 32-source bitmask (§4.2) |
| **Mono vs Poly** | Virus per-LFO mono/poly (ext-01 §5) | the global/local split *is* mono/poly today (global = shared phase, local = per-voice retrig, codebase-04 §3); expose as an explicit per-LFO toggle |
| **Env mode (one-shot)** | Virus, Hydra (ext-01 §5, ext-02 §1) | a phase-clamp: stop the accumulator after one cycle. Cheap. |
| **Key-trigger / start phase** | Virus (ext-01 §5) | local LFOs already retrigger; add adjustable start phase |
| **Fade-in / delay** | Virus (ext-01 §5) | a per-LFO amount ramp at note-on; cheap |
| **Wavetable / step LFO** | Virus ~68 shapes; Hydra draw-your-own (ext-01 §5, ext-02 §1,10) | add `LFOType::WAVETABLE` (reuse wavetable read) + `LFOType::STEP` (draw on the pad grid — maps to [doc 05](05-performance-ux-7seg.md)) |

### 5.2 Envelopes — keep 4, consider DAHDSR / loop

Current: `kNumEnvelopes = 4`, all four are **patch sources** and all stages are **destinations**
(attack/decay/release times + sustain level patchable); stages are `ATTACK, HOLD, DECAY, SUSTAIN,
RELEASE, FAST_RELEASE, OFF` — effectively **AHDSR + cull path** (codebase-04 §4). This already **exceeds
the Virus's 3 envelopes** (external-01 §4.1). Targets:

- **Keep 4.** Pre-wire env 0→amp, env 1→filter (convention), leave 2/3 freely assignable
  (Hydrasynth model: only ENV1/2 pre-wired, ext-02 §1).
- **DAHDSR:** add a leading **Delay** stage (Hydra DAHDSR, ext-02 §1) — one stage, cheap; the engine
  already has HOLD.
- **Virus "Sustain Time / Slope"** (decaying sustain toward a 2nd level, the signature Virus envelope,
  ext-01 §4.1) — a second decay segment; **moderate** (extra stage + level). High-value, port it.
- **Loop / re-trigger** (Hydra loopable envelopes, ext-02 §1) — loop a sub-range as a quasi-LFO; gated
  behind a per-env mode flag.

### 5.3 Macros — the gold-knob ModKnob system → assignable macros

Current: `ModKnob` (gold-encoder binding, relative 7-bit) points at exactly **one** `ParamDescriptor`;
sizing is `kNumModButtons=8 × kNumPhysicalModKnobs=2 = 16` knob "pages" + 4 indicator LEDs (codebase-04
§7). **This is pointer-assignment, not a value-blending macro engine** — there is no "macro = weighted
fan-out to N destinations" object today (codebase-04 §7).

**Plan (highest-leverage feature for the 7-seg goal, codebase-04 §8; ext-02 §1,5):** add **`MACRO_0..7`
as global `PatchSource`s**. A macro's *value* is set by a gold knob / pad; it fans out through **ordinary
patch cables** to many destinations. This:

- **reuses the entire matrix** (macro → cable → dest) — no change to combine math;
- needs only 8 enum values + 8×`int32_t` per-Sound state + binding into the existing
  `kNumModButtons × kNumPhysicalModKnobs` ModKnob grid;
- stays under the 32-source bitmask (15 + 8 = 23, safe, §4.2);
- maps onto the **8 pad-grid columns = 8 macros** UX (colour = which, intensity = value, blink =
  at-limit, ext-02 §5; [doc 05](05-performance-ux-7seg.md)).

**Animate (Peak/Summit, ext-02 §2):** add `ANIMATE_0..1` as **momentary** global sources bound to RGB
pads (armed = lit, active = bright pulse). Macros = sustained control; Animate = gestural/momentary.
Cheapest possible "performance gesture" feature for a button-grid instrument.

---

## 6. MPE / expression

`kNumExpressionDimensions = 3` (`Expression {X_PITCH_BEND, Y_SLIDE_TIMBRE, Z_PRESSURE}`) surfaced as
patch sources `X`, `Y`, `AFTERTOUCH` via an `ExpressionParamSet`; values are **smoothed**
(`localExpressionSourceValuesBeforeSmoothing`, codebase-04 §6, codebase-01 §3). MPE per-note pitch/
slide/pressure is already wired. Targets:

- **Keep 3 dims**; ensure all three are first-class matrix sources (they are).
- **Poly-aftertouch** (Hydra, ext-02 §1) flows through Z/`AFTERTOUCH` per-voice already; verify the MPE
  Z path delivers true poly-AT, not channel-AT, to `sourceValues[]`.
- **Ribbon** (Hydra, ext-02 §1) → map a pad-row swipe to an expression-like source (absolute/relative
  with hold) — [doc 05](05-performance-ux-7seg.md). Can ride the X or a new source.
- **Note:** `PatchCable::toPolarity()` has an MPE-Y/mod-wheel-sharing wrinkle (Y shares the mod-wheel
  source so can't be bipolar-converted, codebase-04 §1) — preserve this quirk or untangle it when
  adding mod-wheel as a distinct source (§4.2).

---

## 7. Proposed data model & open decisions

### 7.1 Data-model sketch (config in `Sound`; runtime in `Voice` — both fixed-size, no per-note heap)

```cpp
// ---- compile-time ceilings (definitions_cxx.hpp) ----
constexpr int kNumSources = 3;          // was 2  (§2.1)
constexpr int kNumMacros  = 8;          // new    (§5.3)
constexpr int kNumAnimate = 2;          // new    (§5.3)
constexpr int kMaxNumPatchCables = 64;  // kNumUnsignedIntegersToRepPatchCables=2  (§4.5)
using ParamType = uint16_t;             // was uint8_t — DECIDED (ADR-002, §4.3)
// kNumEnvelopes=4, kNumLFOs/global+local, kMaxNumVoicesUnison=8, kNumVoicesStatic=24 unchanged for v1

// ---- per-source slot (Sound config; one per source) ----
struct SourceSlot {
  OscType model;                // §2.2 (extended OscType, NOT a new enum — ADR-001)
  int32_t transpose, cents;
  int32_t mixLevel, pan;        // → MIX BUS  (patchable: Local linear/hybrid)
  ModelParams params;           // small model-specific block (doc 03)
  Mutator mutators[2];          // {mode, depth, modeParam}  §2.3 (v2)
};

// ---- per-voice combine graph (Sound config) ----
struct VoiceGraph {
  bool   ringEnable[ /*AB, BC*/ 2 ];      // §2.6
  int32_t ringLevel[2];
  int32_t fmAmount[ /*A->B, B->C*/ 2 ];   // §2.3 option A/B
  SubOsc  sub;    NoiseGen noise;          // §2.5, §2.6 (mix-bus blocks)
  Saturation sat; // {curveType, amount, prePost}  §2.7
};

// ---- modulation (ParamManager / per preset) ----
PatchCable patchCables[kMaxNumPatchCables];   // flat 64-row matrix  §4.5
int32_t    macroValues[kNumMacros];           // global PatchSources §5.3
bool       animateHeld[kNumAnimate];          // momentary sources   §5.3
// LFOConfig lfos[...]; Envelope/EnvConfig envs[4] (DAHDSR + sustain-slope) §5

// ---- per-voice runtime (Voice; ×kNumVoicesStatic) ----
int32_t  sourceValues[kNumPatchSources];      // GROWS with new sources §4.2
int32_t  sourceAmplitudes[kNumSources], sourceAmplitudesIncrements[kNumSources];  // §2.1 widening
LFO      localLFOs[/* local count */];        // per-voice state ×24 — the expensive lever §5.1
```

### 7.2 What changes vs. what stays

| Stays (reuse) | Changes (this doc) |
|---|---|
| Dynamic voice pool, free list, `cullVoice`, `cpuDireness`, floating polyphony | `kNumSources 2→3`; widen all `[2]` source arrays (§2.1) |
| Per-block-interpolated fixed-point render contract (§1.2) | `SynthMode` enum → explicit `VoiceGraph` (§2.3) |
| `Patcher`/`PatchCableSet`/`PatchCable`, per-Kind combine math | cable cap 32→64; flat-matrix browser; `MACRO_*`/`ANIMATE_*` sources (§4,5) |
| 4 envelopes (AHDSR), `FilterSet` ×2 + routings, DX7 engine | DX7 becomes a slot model; saturation foregrounded; DAHDSR + sustain-slope (§2.4,2.7,5.2) |
| Unison machinery (8 parts), MPE 3-dim expression | unison LFO-phase, wavestack-as-mutator; ribbon source (§2.8,6) |

### 7.3 Open decisions (feed [doc 08](08-roadmap-and-phasing.md))

1. **3 vs 4 source slots?** Doc recommends **3** (Virus/Hydra/Iridium parity, §2.1). A 4th would buy
   Quantum-style density but at per-voice cost ×24. *Decide before the `kNumSources` widening lands —
   it is painful to change twice.*
2. **FM topology v1:** option **A (2-op pairs)** vs **B (3-op chain + feedback)** (§2.3). Recommend A
   for v1, B for v2; DX7 slot covers full 6-op (§2.4).
3. **`kNumVoicesStatic`:** hold at 24, **measure `sizeof(Voice)` after widening**, then decide
   raise/hold/lower (§3.1). Gates the static-RAM budget.
4. **One pool vs per-engine arenas:** one pool for v1; revisit only if a heavy model bloats `Voice` —
   prefer SDRAM `Stealable` side-state over arenas (§3.2).
5. **Mutators in v1 or v2?** Sync/PWM currently implicit; mutators are the clean home (§2.3). Likely
   **v2** to keep Phase-1 scope bounded.
6. **Matrix UI:** flat 64-row browser is the long pole on a 7-seg unit (§4.5; [doc 05](05-performance-ux-7seg.md)).
7. **`ParamType` uint8 → uint16: DECIDED ([ADR-002](decisions.md))** — mandatory, done early in Phase 1
   before the destination breadth lands; insulated from presets/SysEx by file-string addressing (§4.3).
8. **Local-LFO count vs 32-source bitmask:** adding local LFOs as sources is what forces `uint64_t`
   masks; prefer more *global* LFOs first; budget the widening explicitly (§4.2, §5.1).
9. **Multitimbral?** Out of scope per [doc 00](00-vision-and-scope.md) — one deep patch, all 24 voices.
   Splits/layers (Virus, ext-01 §9) are a *later* performance consideration, not v1.

### 7.4 Phase-1 minimal slice (always-playable, per [doc 08](08-roadmap-and-phasing.md) Phase 1)

1. Widen `kNumSources 2→3`; add sub + noise(COLOR) + ring blocks; replace `SynthMode` with `VoiceGraph`
   (FM option A). 2. Raise cable cap 32→64 + flat-matrix browser. 3. Add `MACRO_0..7` (gold-knob grid)
   + `ANIMATE_0..1` (pads). 4. DAHDSR delay stage + Virus sustain-slope on the 4 envelopes; env-mode +
   fade-in on LFOs; one more global LFO. 5. DX7 reframed as a slot model. **Done when** the deepened
   voice/mod engine is patchable end-to-end and presets round-trip (versioned serializer).

---

## 8. Borrow ledger (provenance)

| Idea | From | Source |
|---|---|---|
| Pluggable per-oscillator MODEL slot | Waldorf Iridium/Quantum | external-02 §3, MusicRadar oscillator-modes |
| 3 osc + sub + noise + ring; osc sync; inter-osc FM; saturation curves; ADSTR sustain-slope; 4 filter routings; per-LFO mono/poly + env-mode + fade | Access Virus Ti2 | external-01 §1–5; Virus TI Operation Manual; SOS Virus TI review |
| Mutator chain; WaveScan; flat 32-route matrix; mod-of-mod; 8 macros; 5 ENV(DAHDSR)/5 LFO; ribbon/poly-AT; step LFO | ASM Hydrasynth | external-02 §1; Hydrasynth Wiki mod-matrix; Owner's Manual |
| Continuous SHAPE knob; antialiased NCO quality bar; distortion as routable voice stage; **Animate** momentary pads | Novation Peak/Summit | external-02 §2; SOS Summit/Peak review |
| Reference enum/param names (clean-room) | rs2000/HydrasynthEditor (GPL-3.0) | external-02 §4 — read for reference, do not copy verbatim |

Engine claims are first-hand from the codebase recon briefs (codebase-01, codebase-04) with file:line
citations; DSP-model provenance and licenses (incl. Mutable Instruments MIT) live in
[doc 03](03-sound-source-library.md).
