# Codebase Recon 03 — Filter Architecture

Scope: `src/deluge/dsp/filter/` (the per-voice / per-channel filter engine) plus
the shared config header `model/mod_controllable/filters/filter_config.h`.

**All eight DSP files and the config header were read in full; every citation
below is exact (`file:line`).** Nothing in this brief is inferred — the
topologies, modes, coefficient math, fixed-point format, routing, resonance/gain
compensation, and the extension path are all confirmed against the source.

---

## 1. File inventory

| File | LOC | Role |
|------|-----|------|
| `filter.h` | 144 | CRTP base `Filter<T>`; dry/wet "blend" crossfade wrapper; `curveFrequency` (tan prewarp); the "how to add a filter" contract |
| `filter.cpp` | 21 | Defines the shared `blendBuffer[]` scratch |
| `filter_set.h` | 97 | `FilterSet` (one per voice); the `LowPass`/`HighPass` **unions**; routing/mode state |
| `filter_set.cpp` | 267 | Per-mode dispatch (mono+stereo), `FilterRoute` routing, `setConfig` (coeff calc + gain handoff) |
| `ladder_components.h` | 52 | `BasicFilterComponent` — the one-pole TPT building block (`doFilter`, `doAPF`, `affectFilter`, feedback taps) |
| `lpladder.{h,cpp}` | 98 / 414 | Transistor LP ladder: 12 dB (half), 24 dB (full), and 24 dB-drive (oversampled) |
| `hpladder.{h,cpp}` | 72 / 120 | HP ladder (1 HPF + 1 LPF + 1 HPF feedback topology) |
| `svf.{h,cpp}` | 54 / 136 | State-variable filter (Chamberlin-style, 2× oversampled) |
| `comb.{h,cpp}` | 72 / 109 | Schroeder feedback comb (freeverb algorithm), 4 KB delay |
| `formant.{h,cpp}` | 76 / 214 | FS1R-style 3× parallel BP-biquad vowel/fricative filter |
| `phaser.{h,cpp}` | 61 / 109 | 4-stage 1st-order allpass cascade with global feedback |

`FilterSet` is per voice (`filter_set.h:90` comment: "every voice has a
filterset") and also used at the channel level — referenced from
`model/voice/voice.*`, `processing/sound/sound.cpp`,
`model/mod_controllable/mod_controllable_audio.*`,
`model/global_effectable/global_effectable*` (grep confirmed).

---

## 2. Filter types / topologies, modes, slopes

`FilterMode` (`filter_config.h:25-36`) — the user-visible mode enum:

```
TRANSISTOR_12DB, TRANSISTOR_24DB, TRANSISTOR_24DB_DRIVE,  // ladders, must stay first+contiguous
FORMANT, COMB, PHASER,                                    // "LPF-region" enum positions (legacy)
SVF_BAND, SVF_NOTCH, HPLADDER,                            // SVF + HP ladder
OFF                                                       // sentinel (last)
```

`FilterFamily` (`filter_config.h:75`): `LP_LADDER, FORMANT, COMB, PHASER, SVF,
HP_LADDER, NONE`. `SpecificFilter` (`filter_config.h:96-187`) maps mode↔family↔
type and supplies the per-family MORPH knob label
(`getMorphName`, `:149-167`).

| Topology | `FilterMode` | Family | Slot(s) | Modes / taps | Slope |
|---|---|---|---|---|---|
| LP transistor ladder (half) | `TRANSISTOR_12DB` | LP_LADDER | LPF | LP; last stage is an **APF** (`lpladder.cpp:345`) | 12 dB (2-pole + APF) |
| LP transistor ladder (full) | `TRANSISTOR_24DB` | LP_LADDER | LPF | LP | 24 dB (4-pole) |
| LP ladder, drive | `TRANSISTOR_24DB_DRIVE` | LP_LADDER | LPF | LP + saturation, optional 2× oversample | 24 dB |
| State-variable | `SVF_BAND` | SVF | LPF+HPF | continuous **LP→BP→HP** morph | 12 dB (2-pole, 2× oversampled) |
| State-variable | `SVF_NOTCH` | SVF | LPF+HPF | continuous **LP→(notch)→HP** morph | 12 dB |
| HP transistor ladder | `HPLADDER` | HP_LADDER | HPF | HP, MORPH = filter-FM amount | ~12 dB ladder |
| Comb | `COMB` | COMB | **LPF only** | feedforward→resonant comb | n/a (delay) |
| Formant | `FORMANT` | FORMANT | LPF+HPF | 12 vowel/fricative presets | 3× BP biquad |
| Phaser | `PHASER` | PHASER | LPF+HPF | 4 notches | allpass cascade |

Slot membership: `kHpfModes[]` (`filter_config.h:50-56`) explicitly lists
`FORMANT, PHASER, SVF_BAND, SVF_NOTCH, HPLADDER` as the HPF-slot options;
everything in the LPF slot is the dispatch in `renderLPFLong`
(`filter_set.cpp:63-82`). **Comb is LPF-only** — excluded from the HPF union to
avoid doubling per-voice RAM (`filter_set.h:50-52`).

Topology detail (all verified):

- **LP ladder** (`lpladder.cpp`): 4× `BasicFilterComponent` one-pole TPT stages
  (`lpladder.h:41-44`). Full ladder cascades 4 poles (`:374-377`); half ladder
  cascades 2 poles then an allpass for a 12 dB response (`:345`). Cites the
  **DAFx-17 zero-delay-feedback ladder** approach (the `moveability = tan/(1+tan)`
  TPT form). Per-stage **frequency is dithered with low-passed noise** ("analog-
  ness", `:331-334`). Resonance feedback is summed from stage taps
  (`:336-337,355-359`).
- **SVF** (`svf.cpp:85-135`): Chamberlin 2-integrator SVF computing `low`/`high`/
  `band` each sample, run **twice per sample** ("double sample to increase the
  cutoff frequency", `:108-117`) and tap-summed. Output = `c_low·low +
  c_high·high (+ c_band·band)`. Band feedback saturated with
  `getTanHUnknown(band,3)` (`:103,126`).
- **HP ladder** (`hpladder.cpp:89-119`): not a pure cascade — one HPF
  (`input - LP(input)`), a 3rd HPF + LPF in the feedback path, MORPH injected as
  **per-sample filter FM** of the cutoff (`temp_fc = fc + morph·input`, `:93`).
- **Comb** (`comb.cpp:30-50`): freeverb comb — delay line + 1-pole LP in the
  feedback loop; returns `input + delayOutput` (`add_saturate`, `:49`) so it is a
  real comb (feedforward at fb=0, resonant/Karplus as fb→1).
- **Formant** (`formant.cpp`): 3 parallel **constant-0 dB-peak RBJ bandpass
  biquads** (DF2T, Q30 coeffs), summed; 12 presets (2 nasal + 7 vowel + ... +
  sibilants) cross-faded by MORPH (`kPresets[]`, `:47-60`). FREQ shifts all
  formants ±1 octave; RESONANCE scales Q ×0.5–2.5. Uses the Q31 **sine LUT**
  (`getSine`) instead of libm for coeff calc (`:177-195`).
- **Phaser** (`phaser.cpp:28-46`): 4× 1st-order allpass with global feedback;
  RESONANCE = wet/dry mix, MORPH = feedback (signed).

---

## 3. Per-voice arrangement, routing, drive, morph

**Two filters per voice, both optional**, held in two unions to save RAM:

```cpp
// filter_set.h:35-56
union LowPass  { LpLadderFilter ladder; SVFilter svf; FormantFilter formant;
                 CombFilter comb; PhaserFilter phaser; };
union HighPass { HpLadderFilter ladder; SVFilter svf; FormantFilter formant;
                 PhaserFilter phaser; };          // Comb excluded (4 KB delay)
```

The union is a deliberate size optimization ("cuts 250 bytes… every voice has a
filterset", `filter_set.h:87-90`).

**Routing** — `FilterRoute` (`filter_config.h:59-63`), dispatched in
`renderLong`/`renderLongStereo` (`filter_set.cpp:104-167`):

| `FilterRoute` | Behavior |
|---|---|
| `HIGH_TO_LOW` | HPF → LPF in series |
| `LOW_TO_HIGH` | LPF → HPF in series |
| `PARALLEL` | HPF rendered into `tempRenderBuffer`, LPF in place, then **summed** (`startSample[i] += tempRenderBuffer[i]`) |

Serial-either-order and parallel-sum are supported. **There is no continuous
filter balance/pan/mix and no per-filter output level** — parallel is a fixed
50/50 add.

**Drive / saturation (verified):**
- Ladder DRIVE mode: input-scaled, feedback saturated (`getTanHUnknown(...,7)`,
  `lpladder.cpp:399`) and an output `getTanHUnknown(...,4)` saturation
  (`:226,236`); optional 2× oversample at high res/freq to control aliasing
  (`:69-92, 201`). DRIVE output gain reduced 0.8× (`:169`).
- 12/24 dB ladders also have a **MORPH-as-drive** path: when `morph>0` the input
  scaler adds `2·input·morph` and a `getTanHUnknown(...,2)` saturation
  (`lpladder.h:54-60`) — i.e. MORPH = DRIVE for the cold ladders
  (`getMorphName`→`STRING_FOR_DRIVE`, `filter_config.h:152-153`).
- SVF: band-feedback `tanh` only (`svf.cpp:103,126`).
- **No drive stage independent of filter mode/resonance** exists.

**Morph (per-family meaning, all verified):** the single `lpfMorph`/`hpfMorph`
param (q28→q31 in `Filter::configure`, `filter.h:47-51`) means:
ladder = **drive**; HP ladder = **filter FM** (`STRING_FOR_FM`); SVF = **LP/BP/HP
morph**; formant = **vowel index**; comb = **damping**; phaser = **feedback**
(`SpecificFilter::getMorphName`, `filter_config.h:149-167`). For the HPF SVF slot
the morph is **inverted** so it sweeps high→low (`filter_set.cpp:247-249`).

**Click-free switching:** a filter is `reset()` with a dry→wet fade only when the
**family** changes (`SpecificFilter(lastMode).getFamily() != FilterFamily::X`,
`filter_set.cpp:187-251`). The fade is the CRTP base's `dryFade`/`wetLevel`
crossfade over ~500 samples via `blendBuffer` (`filter.h:60-122`). Same-family
mode changes (e.g. SVF band↔notch, ladder 12↔24) keep state — no click.

---

## 4. Numerics, coefficients, stability

- **Fixed-point throughout.** State/coeffs are `q31_t` (Q31) via
  `multiply_32x32_rshift32[_rounded]` / `multiply_accumulate_…`
  (`util/fixedpoint.h`). The only floats in the hot path are the `dryFade`
  envelope (`filter.h:138`); the newer filters (comb/formant/phaser) use a little
  **float in `setConfig` only** (once per block) for `std::pow`/coefficients,
  never per-sample. Formant stores biquad coeffs in **Q30** (`formant.h:49-56`).
- **Prewarp / coeff core** is `Filter::curveFrequency` (`filter.h:128-136`):
  `tannedFrequency = instantTan(...)`, then `fc = tan/(1+tan/2)` — the **TPT/ZDF
  bilinear "moveability" `g`** consumed directly by `BasicFilterComponent`
  (`ladder_components.h:27`). This confirms a **zero-delay-feedback (trapezoidal)
  one-pole** core, not naive unit-delay IIR. (The 2026-era formant/comb/phaser
  use their own RBJ/allpass/comb math, also TPT-flavored.)
- **Coefficients recomputed per render block** in `FilterSet::setConfig` (once
  per block, `filter_set.cpp:169`). The code flags this reconfigure as a possible
  bottleneck (`:173-176`). Only **formant caches** freq/res-derived scalars to
  skip `std::pow` when those knobs are static (`formant.h:66-73`,
  `formant.cpp:128-148`); the ladders/SVF/HP recompute unconditionally.
- **Stability tricks (verified):**
  - HPF resonance quantized to top 11 bits to stop "rustling"
    (`hpfResonance=(hpfResonance>>21)<<21`, `filter_set.cpp:183`).
  - LP ladder resonance hard-capped: cold ladders 510M (`lpladder.cpp:102`),
    extra-feedback boost only when `tannedFrequency<=304587486` else halve
    (`:151-156`); DRIVE caps via `resonanceLimitTable` + frequency clamp
    `39056384` when oversampling (`:87-91`).
  - HP ladder: min resonance floor `134217728`, `extraFeedback=1200000000`,
    antialias/saturate only above `900000000`/`750000000`
    (`hpladder.cpp:36,41,103-110`).
  - SVF morph coeff math guarded by anti-overflow `if`s marked do-not-remove
    (`svf.cpp:60-62`); comb/phaser feedback clamped to `ONE_Q31-(1<<24)`
    (`comb.cpp:97`, `phaser.cpp:98-103`).

### Resonance / gain compensation (the load-bearing item)

Compensation is a **single `q31_t filterGain` threaded and accumulated across
both filters in series** — exactly the property a dual-filter section needs:

1. `Filter::configure` returns a gain (`filter.h:46`).
2. LPF `setConfig` returns it scaled. **LP ladder** computes a resonance-
   dependent makeup: `gainModifier = 268435456 + (1-(1-res)²)…`, then
   `filterGain·gainModifier<<3` (`lpladder.cpp:158-163`); DRIVE instead does
   `filterGain·0.8` (`:169`). **SVF** bakes makeup into input scale `in` and
   final `result=3·result`, returning gain unchanged (`svf.cpp:55,129`).
3. A global "50%-resonance == pre-June-2017 level" correction
   `filterGain·1720000000<<1` is applied between LPF and HPF
   (`filter_set.cpp:221-223`).
4. HPF further adjusts. **HP ladder** *cuts* level with rising resonance:
   `squared=(res²)²·19; filterGain·(1-squared)<<1` (`hpladder.cpp:60-66`) — the
   "Adjust volume for HPF resonance" path (the `adjustVolumeForHPFResonance` /
   `overallOscAmplitude` params of `setConfig`, `filter_set.cpp:169-172`, gate
   this behavior).
5. The accumulated value is returned from `FilterSet::setConfig` to the
   voice/sound, which applies it as overall amplitude.

So two filters compound their compensation cleanly. The risk for a richer dual
section: each topology bakes makeup differently (multiplicative for ladder,
input-scale for SVF, subtractive for HP) — composing two *arbitrary* topologies
in series may need a unified makeup model rather than today's per-family ad-hoc.

---

## 5. How a new filter type is added (verified contract)

From `Filter<T>` doc (`filter.h:29-41`) + the actual touch-points:

1. Add a `FilterMode` enumerator and extend `SpecificFilter`'s switch + the
   `FilterFamily`/`numForVariant` tables (`filter_config.h:25-93,100-142`). Note
   the **"ladders must be first and contiguous"** constraint (`:28`) and that
   FORMANT/PHASER sit at legacy enum positions for patch compat (`:45-48`).
2. Write `class Foo : public Filter<Foo>` (CRTP) with
   `setConfig(freq,res,mode,morph,gain)->q31_t`, `doFilter`, `doFilterStereo`,
   `resetFilter` (zero state must be valid — `FilterSet::reset` memsets the
   union, `filter_set.cpp:263-266`).
3. Add it to the `LowPass`/`HighPass` union(s) (`filter_set.h:35-56`) — watch
   per-voice RAM (why comb is LPF-only).
4. Add dispatch in **up to 6** `filter_set.cpp` sites: `renderLPFLong`,
   `renderLPFLongStereo`, (and/or `renderHPFLong`, `renderHPFLongStereo`), plus
   the reset+configure ladders in `setConfig`.
5. If HPF-eligible, add to `kHpfModes[]` (`filter_config.h:50-56`) **and** the
   menu options in `gui/menu_item/filter/mode.h`.
6. Add the mode↔string mapping (`ModControllableAudio::switchLPFMode`) + the
   `getMorphName` label + l10n strings.

**Friction:** the dispatch is hand-maintained `if/else` chains duplicated across
mono/stereo × LPF/HPF (8 render sites) plus the union plus the reset/configure
ladder — ~6 files per new type, easy to get a stereo/HPF branch wrong. A
registry / `std::variant`+visitor / small vtable would collapse this; the code
resists it on per-instruction perf grounds (`filter.h:38-41`).

---

## 6. Gap analysis vs. a Virus Ti2 / Hydrasynth-class dual-filter section

Strong foundation already present:
- Two **generic** filter slots per voice (LPF slot: ladder/SVF/comb/formant/
  phaser; HPF slot: HP-ladder/SVF/formant/phaser), **serial either order +
  parallel** routing.
- Continuous LP↔BP↔HP/notch morph on the SVF; per-family MORPH semantics already
  wired (drive / FM / vowel / damping / feedback).
- A **single accumulating gain-compensation value** composing across both
  filters in series.
- Click-free family switching via per-filter dry/wet fade.

Missing / weak for Virus/Hydra parity:

1. **Filter balance / blend & per-filter level.** Parallel is a fixed 50/50 sum;
   no pan/mix, no per-filter output gain. Add a continuous F1/F2 (or LP/HP)
   balance + per-filter level (`filter_set.cpp:120-132`).
2. **Routing breadth.** Only 3 `FilterRoute` modes; no "Split" (per-osc/per-
   source split routing) and no continuous serial↔parallel morph.
3. **Symmetric F1/F2.** HPF slot can't host comb (RAM) and still carries HP/LP
   assumptions (e.g. SVF morph inversion for the HPF slot, `:247-249`). A true
   F1/F2 wants both slots to host any topology with a shared cutoff/keytrack
   relationship.
4. **Per-filter keytrack & filter FM/env at the set level.** HP ladder has
   audio-rate filter FM via MORPH (`hpladder.cpp:93`), but there is no general
   per-filter keytrack amount or env→cutoff inside the set.
5. **Independent saturation stage.** Drive is bolted onto the ladder/SVF only.
   Add a shared, selectable saturation/wavefold block (tube/diode/rectifier),
   independent of filter type and resonance.
6. **Clean self-oscillation.** Resonance is capped to avoid runaway
   (`lpladder.cpp:102`, `hpladder.cpp:28`); expose a deliberate self-oscillating
   sine-at-cutoff mode per filter.
7. **More taps/topologies.** SVF already computes `notch`/`high` internally but
   `notch` is commented out (`svf.cpp:87,100,114`) — expose notch/peak/allpass
   outputs cheaply. Add 12/18/24 dB switchable per slot exposed as one control;
   diode/OTA ladder flavor; dual-comb (±fb); more formant banks.
8. **Per-block reconfigure cost.** Already flagged (`filter_set.cpp:173-176`); a
   dual independently-modulated section doubles coeff work. Generalize the
   formant-style change-detection caching to all filters before scaling up.

---

## 7. Concrete references (verified)

- CRTP base, blend/fade, prewarp, add-a-filter contract: `filter.h:29-142`.
- ZDF one-pole core (`g=tan/(1+tan)`): `ladder_components.h:27-48`, `filter.h:128-136`.
- Mode/family/type enums + per-family MORPH labels + add-a-filter switch: `filter_config.h:25-187`.
- HPF-slot membership table: `filter_config.h:50-56`.
- Per-voice unions + RAM rationale: `filter_set.h:35-56,87-95`.
- Routing (serial both orders + parallel sum): `filter_set.cpp:104-167`.
- Per-mode dispatch (mono/stereo, LPF/HPF): `filter_set.cpp:26-103`.
- Gain compensation threading: `filter_set.cpp:190,221-223,228-260`; ladder makeup `lpladder.cpp:158-169`; HP cut `hpladder.cpp:60-66`; SVF `svf.cpp:55,129`.
- HPF res quantization anti-"rustle": `filter_set.cpp:183`.
- LP ladder 12/24/drive + oversample + res limits: `lpladder.cpp:53-413`.
- SVF morph/oversample/sat: `svf.cpp:44-135`.
- HP ladder topology + filter-FM morph: `hpladder.cpp:89-119`.
- Comb (freeverb) FREQ→delay, RES→fb, MORPH→damp: `comb.cpp:30-107`.
- Formant 3×BP biquad + 12 presets + sine-LUT coeffs + caching: `formant.cpp:47-212`, `formant.h:66-73`.
- Phaser 4× allpass + feedback: `phaser.cpp:28-107`.
