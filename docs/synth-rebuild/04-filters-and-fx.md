# 04 — Filters & FX

> Part of the [Synth Rebuild Plan](README.md). Prev: [03 Oscillators & Sound Sources](03-oscillators-and-sound-sources.md) · Next: [05 Performance UX](05-performance-ux-7segment-grid.md)
> Siblings: [01 Platform Constraints](01-platform-constraints.md) · [02 Voice & Modulation](02-voice-and-modulation-architecture.md) · [07 Modulation Sources Detail](07-modulation-sources-detail.md)

The filter and FX sections are where a virtual-analog *sounds* like an instrument rather than a wave generator. The good news, verified against the source: the Deluge filter section is **already richer than the Virus on filter *types*** — two generic per-voice slots, a Moog ladder (12/24 dB + drive), a TPT/ZDF state-variable morph filter, an HP ladder, **plus comb, formant, and phaser as first-class voice filter modes** (`model/mod_controllable/filters/filter_config.h:25-40`). What it lacks is the Virus's *ergonomics around* two filters: a balance/crossfade, true symmetric F1/F2, a 4th routing (Split), an independent saturation stage, and clean self-oscillation. So this doc is mostly about **routing, balance, and exposure** of DSP we already own, not writing new filters.

The north star is the Access Virus Ti2: two independent multimode filters (LP/HP/BP/notch, 12/24 dB), a saturation/shaper stage, a filter-balance crossfade, four routing modes (Serial 4 / Serial 6 / Parallel 4 / Split), and a deep FX rack incl. vocoder ([external-01-virus-ti2.md](research/external-01-virus-ti2.md) §3, §8; Access *Virus TI Operation Manual*; [Sound on Sound review](https://www.soundonsound.com/reviews/access-virus-ti)).

---

## 1. Current filter section (recap — verified)

All filter code lives under `src/deluge/dsp/filter/`. The per-voice container is `FilterSet` (one per voice; `filter_set.h:90`). Full teardown in [codebase-03-filters.md](research/codebase-03-filters.md).

| File (LOC) | Role |
|---|---|
| `filter.h` (144) | CRTP base `Filter<T>`; dry→wet "blend" fade; `curveFrequency` TPT prewarp; the "how to add a filter" contract (`:29-41`) |
| `filter.cpp` (21) | shared `blendBuffer[]` scratch |
| `filter_set.h` (97) | `FilterSet`; the `LowPass`/`HighPass` **unions** (`:35-56`); mode/route state |
| `filter_set.cpp` (267) | per-mode dispatch (mono+stereo, LPF+HPF), `FilterRoute` routing (`:104-167`), `setConfig` coeff calc + gain handoff (`:169-261`) |
| `ladder_components.h` (52) | `BasicFilterComponent` one-pole TPT building block |
| `lpladder.{h,cpp}` (98/414) | transistor LP ladder: 12 dB (half), 24 dB (full), 24 dB-drive (oversampled) |
| `hpladder.{h,cpp}` (72/120) | HP ladder (HPF + LPF + HPF-feedback), MORPH = filter-FM |
| `svf.{h,cpp}` (54/136) | Chamberlin state-variable, 2× oversampled, LP→BP→HP/notch morph |
| `comb.{h,cpp}` (72/109) | Schroeder feedback comb (freeverb algorithm), 4 KB delay |
| `formant.{h,cpp}` (76/214) | FS1R-style 3× parallel BP-biquad vowel/fricative filter, 12 presets |
| `phaser.{h,cpp}` (61/109) | 4-stage 1st-order allpass cascade with global feedback |

### Modes that already exist

`FilterMode` (`filter_config.h:25-40`) — these are *all* shipping today:

```
enum class FilterMode {
  TRANSISTOR_12DB,        // Moog ladder, 12 dB  ─┐
  TRANSISTOR_24DB,        // Moog ladder, 24 dB   │ ladders FIRST + CONTIGUOUS
  TRANSISTOR_24DB_DRIVE,  // 24 dB + drive       ─┘  (isLadder() depends on this)
  FORMANT,                // 3× BP vowel filter
  COMB,                   // feedback comb (LPF-slot only)
  PHASER,                 // 4-stage allpass
  SVF_BAND,               // SVF, BP axis of morph
  SVF_NOTCH,              // SVF, notch axis of morph
  HPLADDER,               // HP ladder (HPF-slot)
  OFF,
  NUM_FILTER_MODES = OFF,
};
```

> **Load-bearing ordering:** the comment at `filter_config.h:22-24` warns the order is significant — *ladders must be first and contiguous* (the `isLadder()` check is a range test), and FORMANT/PHASER sit at fixed enum positions for patch compatibility. **Any new mode must append safely or carry a migration** (see [06 Preset IO](06-preset-io-and-compatibility.md)).

### The two slots (and the asymmetry)

`FilterSet` exposes **two filter slots**, both optional, held in two size-saving unions (`filter_set.h:35-56`; the union "cuts 250 bytes… every voice has a filterset", `:87-90`):

- **LPF slot** (`union LowPass`) can host: LP ladder, SVF, formant, **comb**, phaser.
- **HPF slot** (`union HighPass`) can host: HP ladder, SVF, formant, phaser — **comb excluded** because its 4 KB delay would double per-voice filter RAM (`filter_set.h:50-52`).

`kHpfModes[]` (`filter_config.h:46-48`) is the authoritative list of HPF-slot-eligible modes. So the slots are **almost** generic — the only real asymmetry is comb (LPF-only) and the HP ladder (HPF-only), plus the SVF morph is *inverted* in the HPF slot so it sweeps high→low (`filter_set.cpp:247-249`).

### Routing

```
enum class FilterRoute { HIGH_TO_LOW, LOW_TO_HIGH, PARALLEL };  // filter_config.h:50-54
```

Dispatched in `renderLong`/`renderLongStereo` (`filter_set.cpp:104-167`): HPF→LPF serial, LPF→HPF serial, or parallel **fixed 50/50 sum** (`startSample[i] += tempRenderBuffer[i]`, `:130`). 3 of the Virus's 4 routings.

### Signal-path facts (verified)

- **Per-family MORPH:** one `lpfMorph`/`hpfMorph` knob per slot means a different thing per family (`SpecificFilter::getMorphName`, `filter_config.h:149-167`): ladder = **drive**; HP ladder = **filter FM**; SVF = **LP/BP/HP morph**; formant = **vowel index**; comb = **damping**; phaser = **feedback**.
- **Drive / saturation:** bolted onto the ladder only. DRIVE-mode ladder saturates feedback (`getTanHUnknown(...,7)`, `lpladder.cpp:399`) + output (`:226,236`) with optional 2× oversample (`:69-92`); cold ladders treat MORPH>0 as drive (`lpladder.h:54-60`). SVF only `tanh`-saturates band feedback (`svf.cpp:103,126`). **No saturation stage independent of filter type/resonance exists.**
- **TPT / ZDF core:** `curveFrequency` computes the trapezoidal "moveability" `g = tan/(1+tan/2)` (`filter.h:128-136`) feeding `BasicFilterComponent` (`ladder_components.h:27`) — a true zero-delay-feedback one-pole, not a naive IIR.
- **Oversampling:** SVF runs the integrator loop **twice per sample** (`svf.cpp:108-117`); the ladder DRIVE path 2× oversamples at high freq/res (`lpladder.cpp:201`). This is the largest per-voice cost lever in the section.
- **Filter FM:** cutoff is patchable at audio rate; HP ladder additionally injects MORPH as per-sample filter-FM (`temp_fc = fc + morph·input`, `hpladder.cpp:93`).
- **Gain compensation composes across both filters in series:** a single `q31_t filterGain` is threaded LPF→(global correction)→HPF and returned to the voice as overall amplitude (`filter.h:46`; `filter_set.cpp:190,221-223,228-260`; ladder makeup `lpladder.cpp:158-169`; HP cut `hpladder.cpp:60-66`). This is exactly the property a richer dual section needs — but each topology bakes makeup differently (ladder multiplicative, SVF input-scale, HP subtractive), so composing two *arbitrary* topologies may need a unified makeup model.
- **Click-free switching:** a filter is `reset()` with a 500-sample dry→wet fade only when the **family** changes (`filter_set.cpp:187-251`); same-family changes (SVF band↔notch, ladder 12↔24) keep state.
- **Stereo:** `renderLongStereo` handles interleaved LRLR; mono path uses a `sampleIncrement` stride (`filter_set.h:65-68`).
- **Per-block reconfigure** is flagged as a possible bottleneck (`filter_set.cpp:173-176`); only formant caches its coeffs (`formant.h:66-73`) — a dual, independently-modulated section doubles this coeff work.

### Patcher hooks (current)

| Param | Patchable | Notes |
|---|---|---|
| LPF cutoff / resonance | yes | per-voice, audio-rate |
| HPF cutoff / resonance | yes | (HPF res quantized to top 11 bits to stop "rustling", `filter_set.cpp:183`) |
| LPF morph / HPF morph | yes | family-dependent meaning (above) |
| (drive lives inside ladder morph) | yes | no standalone drive param |

---

## 2. Gap analysis vs a Virus/Hydrasynth-class dual-filter section

We start *ahead* on filter types (comb/formant/phaser already ship — things the Virus does only as FX or osc modes). The gaps are about treating the two slots as a real F1/F2 pair (Virus brief §3; [codebase-03-filters.md](research/codebase-03-filters.md) §6):

| Capability | Virus Ti2 (target) | Deluge today | Gap |
|---|---|---|---|
| Two **independent** filters, any type | LP/BP/HP/notch, 12/24 dB each | LPF slot + HPF slot, both nearly generic | **Near-symmetric already.** Comb is LPF-only (RAM), HP ladder HPF-only, SVF morph inverted in HPF slot. Make F1/F2 truly symmetric. |
| **Filter balance / blend** | crossfade knob F1↔F2 | parallel is fixed **50/50 sum** (`filter_set.cpp:130`); no per-filter level | **No balance, no per-filter output level.** Highest-value, cheapest add. |
| **4 routings** | Serial 4, Serial 6, Parallel 4, Split | HIGH_TO_LOW, LOW_TO_HIGH, PARALLEL (3) | Missing **Split** (per-source / stereo / key split); no continuous serial↔parallel morph. |
| **Saturation/shaper stage** w/ curves | soft/hard/digital/rectifier/bit/rate reduce | drive bolted onto ladder/SVF only | **No type-independent saturation stage.** Can't saturate the HP/comb/formant path. |
| Self-oscillation | resonance self-oscillates | resonance hard-capped to avoid runaway (`lpladder.cpp:102`, `hpladder.cpp:28`) | **No deliberate self-oscillating sine-at-cutoff mode.** |
| Bipolar **key follow** per filter | dedicated amount + Cutoff Link | via `NOTE` patch cable only | No first-class per-filter key-track amount; no F2-tracks-F1 "Cutoff Link". |
| Exposed taps | LP/BP/HP/notch selectable | SVF computes `notch`/`high` internally but `notch` is commented out (`svf.cpp:87,100,114`) | **Cheap unused outputs** (notch/peak/allpass) not surfaced. |
| Reconfigure cost at scale | (dedicated DSPs) | per-block recompute, only formant cached | Generalize change-detection caching before doubling modulated filters. |

### What to add (priority order)

1. **Filter balance + per-filter level.** Replace the fixed 50/50 parallel sum with a continuous F1↔F2 balance (`FILTER_BALANCE`) plus optional per-slot output level. New param + a multiply-add at `filter_set.cpp:120-132`. **cheap**, biggest perceptual win.
2. **Type-independent saturation stage** (`FILTER_SAT` + curve select). One shared waveshaper between/after the filters, reusing `dsp/saturation.h` and the rectifier/bitcrush/decimation curves we already own from the distortion path. Lets you saturate *any* filter type, matching the Virus saturation block. **cheap–moderate** (one pass).
3. **Symmetric F1/F2.** Make both slots host the same type set where RAM allows: move comb's 4 KB delay to SDRAM (it tolerates latency) so comb works in either slot, and resolve the HPF-slot SVF morph inversion into an explicit per-slot "morph polarity" rather than a hardcoded flip. **moderate** (RAM relocation + dispatch symmetry; the dispatch is already 8 hand-maintained sites — see friction note below).
4. **A 4th routing: Split** (`FilterRoute::SPLIT`). Per-source split (osc1→F1, osc2→F2), stereo split (F1=L, F2=R), or key/frequency split. **cheap** in DSP, **moderate** in UX. Plus optionally a continuous serial↔parallel morph for "Serial 6"-style stacking.
5. **Per-filter key-follow amount + Cutoff Link.** A dedicated `*_KEY_TRACK` (bipolar) that scales cutoff by note via an internal fixed cable (no user patch cable burned), and a "link F2 cutoff to F1 + offset" mode. **cheap.**
6. **Self-oscillation mode.** A per-filter toggle that lifts the resonance cap into clean sine-at-cutoff (carefully, the caps exist to stop runaway). **cheap–moderate** (needs amplitude management at the limit).
7. **Expose SVF notch/peak/allpass taps.** The SVF already computes them; surface as discrete modes alongside the existing band/notch morph. **cheap.**

> **Friction to budget (from [codebase-03 §5](research/codebase-03-filters.md)):** adding/relocating a filter touches the union(s) + **up to 8 dispatch sites** (`renderLPFLong`/`renderHPFLong` × mono/stereo) + the reset/configure ladder in `setConfig` — ~6 files, easy to get a stereo/HPF branch wrong. Symmetric F1/F2 is a good moment to collapse the duplicated dispatch into a single slot-render path (a small vtable or visitor), accepting the per-call cost the current code avoids on perf grounds (`filter.h:38-41`).

---

## 3. Proposed target filter architecture

### 3.1 Two symmetric slots (F1 / F2)

Rename the conceptual **LPF/HPF slots → F1/F2**, each hosting any `FilterMode` (subject to RAM). The DSP already exists for every type; this is a slot-identity refactor in `FilterSet` + making comb dual-slot (SDRAM delay) + de-hardcoding the HPF SVF morph flip.

| Mode | Backed by | Slot today | Cost | Status |
|---|---|---|---|---|
| Ladder LP 12 / 24 / 24-drive | `LpLadderFilter` | LPF | cheap | exists |
| SVF LP / BP / HP / notch (+ peak/AP) | `SVFilter` morph | LPF+HPF | moderate (2× OS) | exists; **expose notch/peak/AP taps** |
| HP ladder | `HpLadderFilter` | HPF | cheap | exists |
| Comb | `CombFilter` | **LPF only** | moderate | exists; **make dual-slot via SDRAM delay** |
| Formant (vowel) | `FormantFilter` (3× BP) | LPF+HPF | moderate | exists (12 presets) |
| Phaser | `PhaserFilter` (4× AP) | LPF+HPF | moderate | exists |
| OFF | — | — | — | exists |

> Keep `FilterSet` owning the union instances (no per-voice malloc — rule from [01](01-platform-constraints.md)). Comb is the only RAM tension; relocating its 4 KB delay to the SDRAM allocator (large stealable store, [01 §3](01-platform-constraints.md)) lets it live in both slots without doubling internal per-voice RAM.

### 3.2 Routing + balance + saturation

```
                ┌──────────┐                  ┌──────────────┐
   voice ─────► │   F1     │ ───────────────► │   routing    │
        ├─────► │ (mode 1) │              ┌──► │  + BALANCE   │ ──► [ SATURATION ] ──► out
        │       └──────────┘              │    │  crossfade   │      (type-indep,
        │       ┌──────────┐              │    │  + per-slot  │       curve select)
        └─────► │   F2     │ ─────────────┘    │    level     │
                │ (mode 2) │   (serial / par   └──────────────┘
                └──────────┘    / split / morph)
```

- **Routing** extends `FilterRoute` to `{ F1_TO_F2, F2_TO_F1, PARALLEL, SPLIT }` — rename HIGH_TO_LOW/LOW_TO_HIGH to slot-relative names with a value-preserving migration so existing presets keep their exact sound ([06](06-preset-io-and-compatibility.md)). Optionally a continuous serial↔parallel morph covers the Virus "Serial 6" feel.
- **Balance** (`FILTER_BALANCE`, patchable): crossfade F1↔F2 in PARALLEL/SPLIT; in serial it blends post-F2 vs post-F1. Replaces the fixed 50/50 add at `filter_set.cpp:130`.
- **Saturation** (`FILTER_SAT` + curve enum, patchable): a *single, type-independent* shaper after the routing, reusing `dsp/saturation.h` + the distortion curves. This is the Virus saturation stage; it works for any filter type, unlike today's ladder-only drive.

### 3.3 Reuse vs add (engineering ledger)

| Piece | Reuse | Add new |
|---|---|---|
| All filter topologies (ladder/SVF/HP/comb/formant/phaser), TPT/ZDF, 2× OS, gain-compensation threading | ✅ all exist (`dsp/filter/*`) | — |
| Symmetric F1/F2 | ✅ DSP exists | slot-identity refactor; comb→SDRAM delay; de-hardcode HPF morph flip (`filter_set.cpp:247-249`); collapse 8 dispatch sites |
| Filter balance + per-slot level | — | 1–3 params + crossfade math replacing the 50/50 sum |
| Type-independent saturation | ✅ `dsp/saturation.h` + distortion curves | 1 param + curve enum + one post-routing pass |
| Per-filter key-follow / Cutoff Link | ✅ `NOTE` patch path | params + internal fixed cable + link mode |
| Split routing (+ serial/parallel morph) | — | `FilterRoute::SPLIT` + dispatch branch |
| Self-oscillation | ✅ resonance machinery | per-filter toggle + amplitude management at the cap |
| Expose SVF notch/peak/AP | ✅ SVF already computes them (`svf.cpp:87`) | uncomment + new mode entries |

### 3.4 CPU cost summary (filters)

| Configuration | Per-voice cost | Notes |
|---|---|---|
| Single ladder (12/24 dB) | **cheap** | cheapest analog-style path |
| Single SVF (2× OS) | **moderate** | the oversample loop dominates |
| Dual slot, both ladder | **cheap–moderate** | two cheap filters |
| Dual slot, both SVF @2× OS | **heavy** | the Virus-parity worst case; watch polyphony |
| Comb (per-voice delay) | **moderate** | delay + interpolation; 4 KB buffer |
| Formant (3× BP biquad) | **moderate** | three passes; coeffs already cached |
| Phaser (4× allpass) | **moderate** | |
| + Type-independent saturation | adds **cheap–moderate** | one extra pass per block |
| + Audio-rate filter-FM | adds **moderate** | more per-sample cutoff work |

**Adaptive levers** that fit the `cpuDireness` model ([01 §2,§4](01-platform-constraints.md)): drop SVF/ladder oversampling to 1× under load; let voice culling shed dual-SVF voices first; skip the per-block reconfigure when nothing changed (generalize the formant cache, `formant.h:66-73`). These should be automatic so "a patch never dies mid-set" ([00](00-vision-and-scope.md)).

---

## 4. FX architecture

### 4.1 Keep the structure: per-Sound insert chain + master bus

The existing arrangement is close to the Virus model and aligns with "reuse before rewrite" ([00](00-vision-and-scope.md)). The Deluge already implements both an insert FX chain on `ModControllableAudio` (per-Sound) and global processing on `GlobalEffectable` (`model/mod_controllable/`, `model/global_effectable/`). Keep two tiers:

- **Per-patch (per-Sound) insert FX** — travel with the preset, modulatable by the patcher:
  - **EQ** (bass/treble shelves + parametric)
  - **Distortion / character**: saturation, decimation, bitcrush, **wavefold** (`LOCAL_FOLD` is already a patchable param + `dsp/oscillators/wavefolder.{h,cpp}`; reuse `dsp/saturation.h` curves)
  - **Mod-FX**: flanger, chorus, phaser, stereo-chorus, warble, grain (`model/mod_controllable/ModFXProcessor.{h,cpp}`)
  - **Stutter** (`modulation/stutter`)
  - **Delay** (digital/analog, ping-pong, tempo-sync — `dsp/delay/`)
- **Master bus FX** — global polish, not per-note-modulated:
  - **Reverb** (Freeverb + a `deluge::dsp::Reverb`, `dsp/reverb/` — any **Mutable Instruments**-derived code is **MIT**; preserve attribution per [00](00-vision-and-scope.md))
  - **Master compressor / sidechain** (`dsp/compressor/`, `dsp/master_compressor/`)

This covers the Virus brief's FX list for distortion, chorus/flanger, phaser, delay, reverb, and EQ ([external-01-virus-ti2.md](research/external-01-virus-ti2.md) §8).

### 4.2 Per-patch vs master — the arrangement decision

For a **focused performance synth** (not a multitimbral groovebox), the simplest mental model wins:

| Tier | Lives where | Modulatable? | Rationale |
|---|---|---|---|
| Insert FX (EQ → distortion/fold → mod-fx → stutter → delay) | per-Sound, part of the patch | **yes** (patcher) | These define the *sound*; the player automates them live. |
| Reverb + master comp | one master bus | global params only | Glue + level; one shared tail saves CPU/RAM vs per-voice. |

> Because the rebuild sheds multitimbral/track framing ([00 non-goals](00-vision-and-scope.md)), there is effectively **one instrument** — so "per-Sound insert" and "the instrument's insert chain" collapse to the same thing, and a *single shared master reverb* is the right call (no per-track send routing to design). Keep a per-patch **reverb send amount** so presets recall their wetness even though the engine is shared. Distortion/fold living *before the filters* is what gives the Peak/Summit "oscillator → distortion → filter" character ([00 guiding stars](00-vision-and-scope.md)); keep wavefold/saturation reachable **pre-filter**, not only post.

### 4.3 Fixed insert order (and the one place to make it flexible)

Propose a **fixed, legible insert order** rather than a free routing matrix — a matrix is unreadable on 4 digits ([05](05-performance-ux-7segment-grid.md)):

```
osc/voice → [pre-filter drive/fold] → FILTERS (+ saturation) → EQ → distortion/character → mod-fx → stutter → delay → (send) → MASTER reverb + comp → out
```

The single useful flexibility: a **pre/post-filter switch for distortion/fold** (one bit) — filter-the-distortion vs distort-the-filtered — covering the two classic flavors without a full matrix.

### 4.4 Additions for Virus parity

| Addition | Why (Virus brief §8) | Reuse | Cost |
|---|---|---|---|
| **Vocoder** | dedicated Virus vocoder (up to 32 bands, carrier/modulator) — **missing** | analysis + synthesis banks = the **formant/SVF-BP bank we already own** (`formant.cpp`); modulator from the `Input` osc type; envelope followers from `dsp/envelope_follower/` | **heavy** (two N-band banks + followers); low-poly / solo-ish |
| **Character / "Analog Boost"** | Virus low-end tilt + analog-feel macro — "partial via distortion/EQ" today | `tilt_filter.h` already exists + gentle saturation, wrapped in one "Character" macro | **cheap** |
| **Frequency shifter** | Virus has it — missing candidate | needs a Hilbert/SSB pair (new `dsp/` block); single stream | **moderate–heavy** |
| **Richer chorus / ensemble** | Virus rich multi-voice chorus; we have chorus/stereo-chorus | extend `ModFXProcessor` chorus to a 3–4 voice ensemble (more taps, detuned LFOs) | **moderate** |
| **More distortion curves (rectifier)** | Virus "many curves + rectifier/bit/rate reduce" | add rectifier + tube/diode curves to `dsp/saturation.h` (also feed the new filter saturation §3.2) | **cheap** |

> The **vocoder is the headline FX add** and it *reuses* the formant/band-pass DSP — it is largely a routing exercise (carrier bank gain-controlled by modulator-bank followers) once the bank exists. It is **solo-ish** on this chip; gate behind low polyphony and surface a clear CPU posture ([01](01-platform-constraints.md)).

### 4.5 FX cost summary

| FX | Cost class | Tier |
|---|---|---|
| EQ, tilt/character | cheap | insert |
| Saturation / bitcrush / decimation / wavefold | cheap–moderate | insert |
| Chorus / flanger / phaser / stereo-chorus | moderate | insert (mod-fx) |
| Ensemble (extended chorus) | moderate | insert |
| Stutter | moderate | insert |
| Delay (sync/ping-pong) | moderate | insert |
| Reverb (Freeverb / `deluge::dsp::Reverb`) | moderate (shared, once) | master |
| Master compressor | cheap–moderate | master |
| Frequency shifter | moderate–heavy | master or insert |
| **Vocoder** | heavy / solo-ish | special |

---

## 5. Open questions for later docs

- **Serialization:** renaming `FilterRoute` members (→ F1/F2-relative + SPLIT) and appending any new mode/saturation-curve enums touch preset compatibility — needs a value-preserving migration map in [06 Preset IO](06-preset-io-and-compatibility.md). The `FilterMode` contiguity constraint (ladders first; FORMANT/PHASER fixed positions, `filter_config.h:22-24`) must be preserved.
- **Param IDs:** new params (`FILTER_BALANCE`, per-slot level, `FILTER_SAT` + curve, `*_KEY_TRACK`, Cutoff Link, self-osc toggle, distortion pre/post bit, reverb send) must be allocated and frozen in the Phase 0 inventory ([08 Roadmap](08-roadmap-and-phasing.md)).
- **Dispatch refactor:** whether to collapse the 8 hand-maintained render sites into one slot-render path (vtable/visitor) — perf vs maintainability trade-off ([codebase-03 §5](research/codebase-03-filters.md)).
- **UX:** how filter balance, F1/F2 mode select, saturation, and Split map onto gold-knob twists + the pad grid is owned by [05 Performance UX](05-performance-ux-7segment-grid.md).
- **Phasing:** balance + saturation + Split + key-follow are a natural early phase (high reuse, low risk); symmetric-comb (SDRAM), self-oscillation, and the vocoder are a later, CPU/RAM-gated phase ([08 Roadmap](08-roadmap-and-phasing.md)).

---

## Provenance

- Filter code (Synthstrom Deluge firmware, **GPL-3.0**): `src/deluge/dsp/filter/` — `filter.h` (CRTP base, prewarp, add-a-filter contract `:29-41,128-136`), `filter_set.h`/`.cpp` (`FilterSet`, unions `:35-56`, routing `:104-167`, gain threading `:190,221-223,228-260`, HPF morph flip `:247-249`, HPF res quantize `:183`), `ladder_components.h`, `lpladder.cpp` (drive/oversample/res caps), `svf.cpp` (oversample, commented notch `:87`), `hpladder.cpp` (filter-FM morph `:93`, HPF res cut `:60-66`), `comb.cpp`, `formant.cpp` (12 presets, coeff cache), `phaser.cpp`. Mode/family/route enums: `model/mod_controllable/filters/filter_config.h:25-64`.
- FX code: `src/deluge/model/mod_controllable/` (insert chain, `ModFXProcessor.{h,cpp}`), `src/deluge/model/global_effectable/` (global), `dsp/delay/`, `dsp/reverb/` (incl. **Mutable Instruments, MIT** — preserve attribution), `dsp/compressor/`, `dsp/master_compressor/`, `dsp/oscillators/wavefolder.{h,cpp}` (+ `LOCAL_FOLD` param), `dsp/saturation.h`, `dsp/envelope_follower/`, `dsp/filter/tilt_filter.h`.
- Virus Ti2 target: Access *Virus TI Operation Manual*; [Sound on Sound — Access Virus TI](https://www.soundonsound.com/reviews/access-virus-ti); [Wikipedia — Access Virus](https://en.wikipedia.org/wiki/Access_Virus). Per research briefs [external-01-virus-ti2.md](research/external-01-virus-ti2.md) (§3 filters, §8 FX) and [codebase-03-filters.md](research/codebase-03-filters.md).

---

*Next: [05 — Performance UX on 7-segment + grid](05-performance-ux-7segment-grid.md)*
