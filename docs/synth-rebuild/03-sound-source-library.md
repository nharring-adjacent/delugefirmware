# 03 — Sound-Source Library

> Part of the [Synth Rebuild Plan](README.md). Back to [00 — Vision](00-vision-and-scope.md) · [01 — Platform Constraints](01-platform-constraints.md) · [02 — Voice & Modulation](02-voice-and-modulation-architecture.md) · Forward to [04 — Filters & FX](04-filters-and-fx.md) · [08 — Roadmap & Phasing](08-roadmap-and-phasing.md)
>
> Research inputs: [codebase-02-oscillators](research/codebase-02-oscillators.md) · [external-01-virus-ti2](research/external-01-virus-ti2.md) · [external-03-classic-osc](research/external-03-classic-osc.md) · [external-04-physical-west-experimental](research/external-04-physical-west-experimental.md) · [external-05-eurorack-mi-plaits](research/external-05-eurorack-mi-plaits.md) · [external-06-dsp-resources-embedded](research/external-06-dsp-resources-embedded.md)

---

## What this document is

This is the **catalog**: every oscillator / sound-source model we intend to implement, grouped by family, each grounded in a citable DSP reference, each costed against the single-core ~400MHz Cortex-A9 / Q1.31 budget from [01](01-platform-constraints.md). It is the marquee deliverable — the thing that makes this firmware a synth with "the broadest sound-source palette in hardware" ([00](00-vision-and-scope.md) pillar 2).

For each model you get: **what it is** (and which classic instrument/module it comes from), the **key DSP technique**, a **reference**, a **CPU cost class**, an **anti-aliasing approach**, and **how it maps onto the Deluge** (extend `OscType`, add a macro sub-model, use the explicit voice routing graph, or reuse existing PolyBLEP / wavetable / DX7 / granular / wavefolder machinery).

Product rule: breadth is intentional. This is allowed to be a flexible, expert-facing instrument with
more voice options than a simplified commercial synth. But a model is not "shipped" just because the
DSP compiles: it needs a stable `OscType`/sub-model identity, a 7-seg-safe name, patch/preset
round-trip, cost-class measurement, and a usable pad-grid/editor path. That keeps the catalogue broad
without turning the instrument into an unplayable list of algorithms.

Two things to read first, because everything below leans on them:

**1. The two render universes ([codebase-02](research/codebase-02-oscillators.md) §2–§3).** There is *no single switch*. Generation splits in two:
- **Cheap stateless table/character oscillators** go through `deluge::dsp::Oscillator::renderOsc(...)` (`src/deluge/dsp/oscillators/oscillator.cpp:30`): phase in → mono Q1.31 buffer out. Handles `SINE, TRIANGLE, SQUARE, ANALOG_SQUARE, SAW, ANALOG_SAW_2, WAVETABLE`, plus the character oscs `PHASE_DISTORTION` and `WAVEFOLDER` (which early-delegate to `dsp::renderPhaseDistortion` / `dsp::renderWavefolder`).
- **Stateful / stereo / engine / streaming sources** (`SAMPLE`, `INPUT_L/R/STEREO`, `DX7`, `HYPERSAW`, `SUPERSAW`) are dispatched in **`Voice::renderBasicSource`** (`src/deluge/model/voice/voice.cpp:1945`) by an `if/else if` ladder on `oscType`, *before/instead of* `renderOsc`. Per-voice state lives on `unisonParts[u].sources[s]` (cf. `sawStackPhases[9]` at `voice.h:147`, `dxVoice`); allocated in `model/voice/voice_unison_part_source.cpp`.

The current `OscType` enum (`src/definitions_cxx.hpp:367`) is exactly: `SINE, TRIANGLE, SQUARE, ANALOG_SQUARE, SAW, ANALOG_SAW_2, PHASE_DISTORTION, WAVEFOLDER, WAVETABLE, HYPERSAW, SUPERSAW, VOSIM, WALSH, SAMPLE, DX7, INPUT_L, INPUT_R, INPUT_STEREO`. Casio-CZ shapes are **not** separate `OscType` values — they are a `CzShape czShape` sub-selector on the `Source`, used only when `oscType == PHASE_DISTORTION` (`CzShape` enum at `definitions_cxx.hpp:391`). Enum order is **positional for ring-mod** (`kLastRingmoddableOscType = WAVETABLE` at `:386`; everything `<= WAVETABLE` is ring-mod-able), but presets are **string-keyed** via `oscTypeToString`/`stringToOscType` (`util/functions.cpp:733`/`788`). Rule: **append** new types and add their string cases; update `kNumOscTypes` (`:388`) and the ringmod constants (`:386`/`:387`) only if ringmoddable.

**2. The cost-class budget.** ~9,000 cycles/sample for *everything* (voices + FX + UI + I/O); the engine floats polyphony with load via `AudioEngine::cpuDireness` and voice culling ([01](01-platform-constraints.md) §2, §4). There is **no fixed voice-count target** — each source declares a relative cost class and polyphony floats:

| Class | Rough polyphony | Existing exemplars |
|-------|-----------------|--------------------|
| **cheap** | full poly (the engine already does this) | sine, VA BLEP saw/square/tri, noise, KS string, 2-op FM, PWM, sub |
| **moderate** | comfortable poly (~8–16) | wavetable, CZ phase distortion, formant, sample, low-density granular |
| **heavy** | reduced poly (~2–6) | supersaw/hypersaw, 6-op DX7, modal (few modes), speech, swarm |
| **solo-ish** | mono/duo "feature" patches | full modal banks, Elements, dense granular, large additive |

Cost classes are hypotheses until the P0 profiling harness ([08](08-roadmap-and-phasing.md)) measures them on hardware (calibrate with `DO_AUDIO_LOG` / `cpuDireness`). Source: [external-06](research/external-06-dsp-resources-embedded.md).

---

## The structural decision: flat `OscType` vs. a "macro-oscillator" Source kind

> **Ratified ([ADR-001](decisions.md)):** the slot model tag is `OscType`, extended in place — there is
> **no** separate `SourceModel` type. [Doc 02 §2.2](02-voice-and-modulation-architecture.md) uses this same
> approach. Both tiers below are `OscType` values. (`OscType` is its own `uint8_t` enum, separate from the
> `ParamType` budget — which itself widens to `uint16_t` per [ADR-002](decisions.md).)

We cannot put 60+ models into a flat `OscType` enum on a 4-digit 7-segment display — the menu would be unusable, and every type needs a ≤4-char 7-seg name ([codebase-02](research/codebase-02-oscillators.md) §10). The plan uses **two tiers**:

- **Tier 1 — first-class `OscType` entries** for the bread-and-butter models a player reaches for constantly (the existing VA/wavetable/sample/CZ/supersaw set, plus hard-sync and sub). One enum value, one render arm, direct menu entry.
- **Tier 2 — a `MACRO` Source kind** (one or a few new `OscType` values such as `OscType::MACRO`, `OscType::RESONATOR`, `OscType::PHYSICAL`) that own a **model sub-selector** (a `czShape`-style sub-enum on `Source`) plus three normalized macro params — **Harmonics / Timbre / Morph** — mirroring Plaits' own UX ([external-05](research/external-05-eurorack-mi-plaits.md)). This is how the Mutable port and the exotic/heavy families land without exploding the top-level menu.

Trade-off: Tier 1 is maximally discoverable but doesn't scale; Tier 2 scales to dozens of models behind one menu entry but hides them one level down. The Virus TI resolves the same tension with per-osc **modes** (Classic / HyperSaw / WaveTable / Grain / Formant) ([external-01](research/external-01-virus-ti2.md) §1.2) — Tier 2 is our equivalent of those modes. The 7-seg+RGB UX answer is to colour-code the model on the pad grid (green=pitched, red=percussion/noise, blue=physical/resonant, amber=granular; intensity=morph) ([external-05](research/external-05-eurorack-mi-plaits.md); [05](05-performance-ux-7seg.md)).

Doc 02 raises the fixed voice-source ceiling from 2 to 3, but the macro tier still follows the
important product/engineering rule: **a self-contained model occupies one source slot**. Ring mod and
2-op FM move from the old two-source `SynthMode` shape into the explicit `VoiceGraph` routing in doc 02.
Self-contained models (Plaits VA, modal, granular) render independently inside one slot; pair-coupled
models (sync, ring, 2-op FM) use the voice routing graph. Any model that internally needs more than
three oscillators (chord engine, supersaw's 7 saws, modal banks) packs them inside a single source's
render — it does not consume extra voice sources. `DX7`/`DxEngine` is the proven template for this: a
large self-contained engine behind one `OscType` + a per-voice runtime object pooled by a global engine
([codebase-02](research/codebase-02-oscillators.md) §9).

---

## Family A — Virtual analog (band-limited classic waveforms)

The foundation. The story of every model here is **how it band-limits** a discontinuous waveform so harmonics above 22.05kHz don't fold back ([external-03](research/external-03-classic-osc.md) §1). The Deluge already ships PolyBLEP (`poly_blep.h`), `bandLimitedSawQ27` (`band_limited_saw.h`), and pitch-keyed mip tables (`render_wave.cpp`); we standardize on these and add BLEP-at-arbitrary-offset for sync.

| Model | What it is / origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------------------|--------------|-----------|-----|--------------|----------------|
| Band-limited saw | The universal subtractive waveform | naive ramp `2t-1` minus PolyBLEP residual at wrap | Finke PolyBLEP; Välimäki 2007 | cheap | PolyBLEP, or mip `sawTables[]` | existing `OscType::SAW` (crude fallback under cpuDireness) |
| Band-limited square | Hollow/woody base | two PolyBLEPs (rising+falling) or mip `squareTables[]` | Finke; EarLevel BLEP | cheap | 2× PolyBLEP | existing `OscType::SQUARE` |
| Band-limited triangle | Soft, flute-ish | integrate band-limited square; or AA mip ladder | Välimäki 2007 | cheap | PolyBLAMP / mip | existing `OscType::TRIANGLE` |
| **PWM** | Variable-duty pulse; "fat strings" | square with movable falling edge; LFO→width | [external-03](research/external-03-classic-osc.md) §8 | cheap | 2× PolyBLEP, edges move independently | extend `SQUARE`; the `renderPulseWave` path already exists; width as a patch destination |
| Analog saw/square | "Dirtied"/detuned variants | base mip waveform with analog character tables | [codebase-02](research/codebase-02-oscillators.md) §3 | moderate | `analogSawTables[]`/`analogSquareTables[]` | existing `ANALOG_SAW_2`, `ANALOG_SQUARE` |
| **DPW saw** | Differentiated parabolic waveform | square the trivial saw, first-difference, scale | Välimäki DPW, IEEE SPL 2005 | cheap | parabola smoothness + diff; branch-free → SIMD | alt saw impl behind a quality toggle; cheap cpuDireness fallback |
| **Hard sync** | Slave resets on master wrap (classic lead sweep) | BLEP/minBLEP at the *sub-sample* sync instant | Brandt ICMC 2001; Välimäki 2007 §IV | moderate | BLEP/BLAMP at fractional offset | **flag on source 2** ("sync to source 1"); wavetable engine already plumbs `doOscSync`/`resetterPhase` — extend the analog path the same way |
| **Sub-oscillator** | Square/sine 1–2 oct below; bass thickener (Virus has one) | divide main phase by 2/4, band-limit edges | [external-03](research/external-03-classic-osc.md) §8; [external-01](research/external-01-virus-ti2.md) §1.3 | cheap | naive (low freq → little aliasing) | per-source **sub** option or dedicated cheap mix-in |
| Supersaw | JP-8000 "Super Saw"; Virus "HyperSaw" | 7 detuned saws, empirical detune+side-mix curves | Szabo thesis | heavy | per-saw `bandLimitedSawQ27` | shipping `OscType::SUPERSAW` (`renderSupersaw`, `supersaw.cpp:123`); stereo + level fixes in git log |
| Hypersaw | Deluge's 9-saw Virus-style stack | as above; **enhanced with analog drift**; degrades to 3-saw core under cpuDireness | Szabo; [external-01](research/external-01-virus-ti2.md) | heavy | per-saw `bandLimitedSawQ27` | shipping `OscType::HYPERSAW` (`renderHypersaw`, `hypersaw.h:36`); **Drift implemented** via `DRFT` param |

**PolyBLEP residual** (discontinuity at phase `t`, `dt = phaseInc` normalized 0..1 per sample):

```c
float poly_blep(float t, float dt) {
  if (t < dt)        { t /= dt;       return t+t - t*t - 1.0f; }   // leading sample
  else if (t > 1-dt) { t = (t-1)/dt;  return t*t + t+t + 1.0f; }   // trailing sample
  else return 0.0f;
}
```

The in-tree `poly_blep.h` is **single-sided** (`polyBlepPost` value-step, `polyBlampPost` slope-step, `satQ31AfterAdd`) — it cuts ~half the alias energy at a fraction of the 2-point cost, and is the reusable AA primitive for new analog oscs. Sources: Finke — http://www.martin-finke.de/blog/articles/audio-plugins-018-polyblep-oscillator/ ; Tale/KVR reference code — https://www.kvraudio.com/forum/viewtopic.php?t=375517 ; EarLevel BLEP — https://www.earlevel.com/main/2019/04/26/oscillators-the-blep/ ; Välimäki & Huovilainen, "Antialiasing Oscillators in Subtractive Synthesis," IEEE SP Mag 2007 (the rosetta stone tying BLIT/BLEP/minBLEP/DPW together) — https://www.dafx.de/ . Hard sync / minBLEP — Brandt, "Hard Sync Without Aliasing," ICMC 2001, https://www.cs.cmu.edu/~eli/papers/icmc01-hardsync.pdf . DPW — Nam et al. TASLP 2010, https://ccrma.stanford.edu/~jnam/publications/2010_TASLP_diff_poly.pdf . Supersaw — Szabo, https://www.adamszabo.com/internet/adam_szabo_how_to_emulate_the_super_saw.pdf . Production fixed/float references (GPL): Surge XT oscillators — https://github.com/surge-synthesizer/surge ; or the MIT re-release **sst-oscillators** — https://github.com/surge-synthesizer/sst-oscillators-mit . VCV Rack `dsp/minblep.hpp` (BSD) — https://github.com/VCVRack/Rack .

**Ring mod** (the old `SynthMode::RINGMOD`, generalized in doc 02 as explicit ring blocks such as
`RING_AB` / `RING_BC`) is cheap but the product creates sum/diff frequencies that can exceed Nyquist
when both inputs are bright — prefer band-limited inputs ([external-03](research/external-03-classic-osc.md)).

---

## Family B — Wavetable (scanning / morphing)

Single-cycle frames stored in a table; the oscillator scans/interpolates across frames for evolving timbre. PPG Wave / Waldorf Microwave / Serum lineage; Virus has ~64+ factory tables ([external-01](research/external-01-virus-ti2.md) §1.2). **The Deluge already has a full Serum/Waldorf-class engine** — `storage/wave_table/`, with per-band (per-octave) AA, native osc-sync, and wave-index morph ([codebase-02](research/codebase-02-oscillators.md) §5).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| Mip-mapped wavetable | PPG/Microwave/Serum | phase-accumulator indexes table; `waveIndex` picks/crossfades frames; `WaveTableBand::maxPhaseIncrement` selects octave | [external-03](research/external-03-classic-osc.md) §3; [codebase-02](research/codebase-02-oscillators.md) §5 | moderate | **per-band band-limiting** — table whose top harmonic < Nyquist | existing `OscType::WAVETABLE` (`WaveTable::render`, `wave_table.h:47`) |
| Wavetable morph/scan-as-mod | Serum-style | scan position (`waveIndex`/`waveIndexIncrement`) becomes a patch-cable destination (LFO/env/MPE) | [external-01](research/external-01-virus-ti2.md) §1.2 | moderate | as above | wire scan into the patcher ([02](02-voice-and-modulation-architecture.md)) — already reachable as the Wave-Index param |
| User wavetable import | Serum `.wt` etc. | load frames from SD/SysEx; build per-band pyramid on load (`cloneFromSample`) | [external-06](research/external-06-dsp-resources-embedded.md) (c) | moderate | build bands at import | new file format + smsysex loader; bands live in SDRAM via `MultiWaveTableRange` |

**Memory.** Per-band data ~doubles table size; tables live in **SDRAM** (64MB, stealable) ([01](01-platform-constraints.md) §3). Higher-order frame interpolation (Hermite/Catmull-Rom) is an optional quality upgrade — Niemitalo, "Polynomial Interpolators for High-Quality Resampling," http://yehar.com/blog/wp-content/uploads/2009/08/deip.pdf . Free CC0 wavetable content to ship: WaveEditOnline — https://waveeditonline.com/ . Reference engines: Vital (GPL) — https://github.com/mtytel/vital ; earlevel mip tutorial — https://www.earlevel.com/main/2012/05/04/a-wavetable-oscillator-part-1/ .

---

## Family C — FM / phase modulation

Two **distinct** facilities already exist and stay distinct — do not conflate ([codebase-02](research/codebase-02-oscillators.md) §9): **everyday 2-op FM/PM**, currently expressed through `SynthMode::FM` and moved by doc 02 into the explicit `VoiceGraph` FM routes, and the **separate 6-op DX7 engine** reached via `OscType::DX7` (the msfa/Dexed lineage in `dsp/dx/`, **Apache-2.0**, with a hand-written NEON kernel `neon_fm_kernel.s`).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| 2-op FM / PM | Classic 2-operator | source1 phase-modulates source2; carriers + sine modulators + feedback | [codebase-02](research/codebase-02-oscillators.md) §9a | cheap | keep ratios moderate; oversample at extreme index | retire `SynthMode::FM` as a global mode; expose as `VoiceGraph` FM routes (doc 02) |
| 6-op DX7 | Yamaha DX7 | 6 sine operators, **32 algorithms** (`fm_core.h`), per-op envelopes, op feedback; selectable mkI vs modern core | Chowning JAES 1973; Dexed/msfa | heavy | sines inherently band-limited; feedback path needs care | existing `OscType::DX7` (`DxPatch`/`DxVoice`/`DxEngine`); expose all 32 algorithms |
| DX7 cartridge import | DX7 sysex | parse 32-voice `.syx` banks → patch (`storage/DX7Cartridge`) | [codebase-02](research/codebase-02-oscillators.md) §9 | n/a (load-time) | n/a | extend the existing DX7 sysex path |
| **Feedback FM** | DX op feedback; chaos | operator feeds its own (delayed) output into its phase — controllable noise/chaos | [external-04](research/external-04-physical-west-experimental.md) §5b | cheap | 1-sample delay in loop; clamp index | a feedback-depth param; the DX engine already implements op feedback — expose 1-op feedback as a primitive mode |

**Anti-aliasing for FM** is mostly index discipline: very high modulation index spreads energy past Nyquist. Oversample 2× only at extreme index, or limit index vs. carrier frequency ([external-06](research/external-06-dsp-resources-embedded.md) (d)). The "log-domain gain + single sine LUT" trick is what makes 6-op affordable at polyphony (msfa `sin.cc`/`exp2.cc`). MiniDexed proves the engine runs polyphonically on bare-metal ARM — https://github.com/probonopd/MiniDexed . MI's Plaits ships a clean-room **MIT** 6-op core (`plaits/dsp/fm/`) worth diffing against ours ([external-05](research/external-05-eurorack-mi-plaits.md) engine 19). UX open question: whether to present 2-op `VoiceGraph` FM and 6-op `OscType::DX7` under one FM page.

---

## Family D — Phase distortion (Casio CZ)

Warp the phase ramp before a sine lookup → resonant/formant-like spectra without a filter. **Already implemented**: `OscType::PHASE_DISTORTION` delegates from `renderOsc` (`oscillator.cpp:47`) to `dsp::renderPhaseDistortion(czShape, …)` (`phase_distortion.cpp`, ~610 lines), with the shape chosen by the `CzShape czShape` sub-selector on the `Source` — `CzShape` is `{SAW, SQUARE, PULSE, SINE_PULSE, RESO_SAW, RESO_TRI, RESO_TRAP}` (`definitions_cxx.hpp:391`). The engine repurposes the `pulseWidth` arg as the **DCW** (Distortion Controlled Wave) amount — the char-osc param hack ([codebase-02](research/codebase-02-oscillators.md) §3).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| CZ phase distortion | Casio CZ-101 | master phase run through per-`CzShape` warp (resonant shapes window a faster slave osc) then looked up in the band-limited sine LUT | Wikipedia PD synthesis; SOS phase distortion | moderate | inherent (sine LUT is band-limited; the knee is far gentler than a raw saw); mild oversample / PolyBLAMP on the steep segment | shipping `PHASE_DISTORTION` + `CzShape`; **polish** the resonant shapes + add a continuous DCW envelope/mod target (`pulseWidth`→DCW already wired) |

Reference: https://en.wikipedia.org/wiki/Phase_distortion_synthesis ; https://www.soundonsound.com/techniques/phase-distortion-synthesis . The classic CZ "DCW" envelope is the headline modulation; route it through the patcher. MI's Plaits Bank-2 has a comparable `phase_distortion_engine.cc` (MIT) worth diffing ([external-05](research/external-05-eurorack-mi-plaits.md) engine 18).

---

## Family E — Vector synthesis

Blend **four** sound sources via an X-Y position you can record/animate. Prophet VS / Korg Wavestation. The Deluge has 2 voice sources, so vector synthesis is implemented **inside a single Source kind** that owns four sub-waveforms and a 2-D mixer — not as four voice sources.

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| Vector mix (4-corner) | Prophet VS, Wavestation | 4 oscillators/wavetable-corners mixed by bilinear weights `wA=(1-x)(1-y), wB=x(1-y), wC=(1-x)y, wD=xy`; a vector envelope animates X/Y | [external-03](research/external-03-classic-osc.md) §4 | moderate | inherits AA of the four sources (use band-limited corners) | new `OscType::VECTOR` Source kind; X-Y → two patch destinations (joystick / MPE X-Y / vector env) |

The X-Y position maps naturally onto the **pad grid + encoders** UX ([00](00-vision-and-scope.md)) and onto MPE X/Y (`kNumExpressionDimensions=3`): a 2-D pad region as a literal joystick, corner pads = A/B/C/D source select, intensity = current weight. A **vector envelope** (multi-segment position automation, the signature feature) builds from the segment/Stages-style generator noted in [02](02-voice-and-modulation-architecture.md). Wavestation **wave sequencing** (step through single-cycle waves with per-step duration + crossfade) is a stretch variant. Background: Gordon Reid, "Synth Secrets," https://www.soundonsound.com/techniques/synth-secrets-all-63-parts .

---

## Family F — Additive (bounded partials)

Sum sinusoidal harmonics directly. Exact and alias-free (drop partials above Nyquist), but cost scales with partial count, so we **bound** it. Two routes: an oscillator-bank (flexible, ~N table reads/sample) or shared **IFFT/overlap-add** (cheaper for many partials, at block latency) — the Deluge has an FFT in `dsp/fft/` ([external-03](research/external-03-classic-osc.md) §7).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| **Walsh** | Sequency-ordered additive | sum of square-wave basis functions; bit-reversal + popcount | Wikipedia Walsh function | cheap | **dynamic index capping** — max sequency < Nyquist | shipping `OscType::WALSH`; PW=index |
| Bounded additive | Organ/Kawai K5; Plaits "harmonic" | sum N sine partials (8–32) with per-partial amplitudes; spectral macro controls (tilt, comb, formant) | [external-05](research/external-05-eurorack-mi-plaits.md) engine 5 (`additive_engine.cc`, 24 partials) | moderate (osc-bank) / heavy (large N) | **inherent** — never synthesize a partial above Nyquist | Tier-2 `MACRO` model ("harmonic"); or `OscType::ADDITIVE` with a partial budget; large-N route uses `dsp/fft/` |

Drop the partial count as fundamental rises (fewer partials fit under Nyquist) — this self-throttles CPU. NEON sums 4 partials per instruction. Realistic plan: cap partials (16–32) or reserve large additive for mono/duo modes. Reference: Smith & Serra, PARSHL/SMS — https://ccrma.stanford.edu/~jos/parshl/ ; IFFT additive in JOS "Spectral Audio Signal Processing" — https://ccrma.stanford.edu/~jos/sasp/ .

---

## Family G — Physical modeling

Strings, mallets, resonant bodies. Ranges from the cheapest-convincing model (Karplus-Strong) to solo-ish modal banks. The dominant per-voice cost is **delay-line / state memory** — long lines go in SDRAM, loop-filter state in internal RAM for cache locality ([external-04](research/external-04-physical-west-experimental.md) cross-cutting notes).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| **Karplus-Strong** | Karplus & Strong 1983 | delay line (len ≈ `fs/f0`) filled with noise burst, fed back through a 2-tap LP: `y[n]=exc+ρ·LP(y[n-L])` | KS, CMJ 7(2) 1983 | **cheap** | excitation noise is the only broadband content; loop filter band-limits | new **Source kind** with a per-voice delay buffer (SDRAM); pitch sets length |
| Jaffe-Smith string | Jaffe & Smith 1983 (CCRMA) | KS + fractional-delay all-pass (accurate tuning), pick-position comb `(1-z^-pN)`, decay-stretch ρ, dynamics filter, sympathetic coupling | https://ccrma.stanford.edu/~jos/pasp/Extended_Karplus_Strong_Algorithm.html | cheap | all-pass fractional delay; loop LP | extensions on the KS source; watch all-pass coeff quantization at short `N` (use Lagrange/Thiran) |
| Digital waveguide (string) | JOS / CCRMA | bidirectional delay-line pair (L/R traveling waves) + reflection/loss filter | JOS PASP — https://ccrma.stanford.edu/~jos/pasp/ | moderate | reflection filter band-limits; excitation band-limited | `PHYSICAL` Source kind |
| Digital waveguide (wind) | JOS; STK Clarinet/Flute | bore delay + **reed/jet nonlinearity** in the loop | JOS waveguides; STK `Clarinet.cpp` — https://github.com/thestk/stk | heavy | **oversample the nonlinear junction** or band-limit the reed table (Q-format LUT + interp) | `PHYSICAL` model variant; keep loop-gain < 1 in fixed point |
| Digital waveguide (bowed) | JOS; STK `Bowed.cpp` | string waveguide + bow-friction nonlinearity | JOS PASP | heavy | oversample friction curve | `PHYSICAL` model variant |
| **Modal / resonator** | Mutable Rings/Elements | N parallel 2-pole band-pass resonators (modes): freq, Q=decay, gain; inharmonic→bells, harmonic→strings; macros structure/brightness/damping/position | Rings (MIT) `resonator.cc` — https://github.com/pichenettes/eurorack/tree/master/rings ; CCRMA modal — https://ccrma.stanford.edu/~jos/pasp/ | heavy → solo-ish | resonators band-limited by nature; band-limit the exciter | `RESONATOR` Source kind; NEON runs 4 biquads/instruction |
| Elements (full PM voice) | Mutable Elements | exciter (mallet/noise/bow) → 64-mode resonator (modal/string/membrane) + tube | Elements (MIT) — https://github.com/pichenettes/eurorack/tree/master/elements | solo-ish | exciter band-limiting | heaviest physical model; 1–2 voices |
| **Banded waveguides** | Essl/Serafin/Cook/Smith 2004 | a few band-pass-filtered waveguides in parallel, one per mode (bowed bars/bowls, glass) | Banded WG, CMJ 28(1) 2004; STK `BandedWG.cpp` | moderate–heavy | band-pass per band | stretch `PHYSICAL` model |
| Comb/feedback KS drums | KS 1983 (drum extension) | noise burst in a comb loop with a sign-randomizing blend filter → inharmonic membranes/808-ish bodies | KS 1983; STK `Drummer` | cheap | loop filter + RNG | cheap percussion source; pairs with folder + modal |

**Reality check.** Rings runs ~24–48 modes on a Cortex-M4 @168MHz for 1–4 voices; on the A9 budget that's solo-ish to low-poly, with headroom for a few voices ([external-04](research/external-04-physical-west-experimental.md) §1d). KS is the standout value — a delay line + 2-tap filter per voice is cheap enough for full poly, and fixed-point is its native idiom (the 1983 paper ran on an integer micro). **Port the modal `resonator.cc` once** — Rings/Elements/Plaits-modal all share it ([external-05](research/external-05-eurorack-mi-plaits.md)). STK is permissive (MIT-style) — port the algorithms, not the classes — https://github.com/thestk/stk . The complementary **Low-Pass Gate** (Vactrol-modeled VCF+VCA "bonk") belongs in the voice/FX path, not here — Parker & D'Angelo, DAFx 2013, https://www.dafx.de/paper-archive/2013/papers/40.dafx2013_submission_56.pdf ([04](04-filters-and-fx.md)).

---

## Family H — West Coast (Buchla-style complex osc + wavefolding)

Shape timbre by **folding** and **FM** instead of subtractive filtering. The Deluge already has a wavefolder: `OscType::WAVEFOLDER` delegates from `renderOsc` (`oscillator.cpp:52`) to `dsp::renderWavefolder(phase, phaseIncrement, fold, dcOffset, …)` (`wavefolder.cpp`, ~150 lines) — sine × (1+fold) + DC bias, triangle-folded back into [-1,1]; nonzero DC adds even harmonics; it repurposes `pulseWidth`→fold and `sourceWaveIndexLastTime`→DC ([codebase-02](research/codebase-02-oscillators.md) §3). This family is mostly wiring the folder into a complex-osc topology and getting the **anti-aliasing right**, because folding generates strong high harmonics.

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| **Complex oscillator** | Buchla 259; Music Easel; Make Noise DPO | principal osc whose timbre = **fold amount** + through-zero FM/AM from a modulation osc | Buchla 259; Lazzarini & Timoney, "Distortion Synthesis for VA Oscillators," CMJ 34(1) 2010 | moderate (+ oversample) | ADAA or 2–4× oversample on the folder; TZFM keeps pitch stable under deep mod | wire source2 as linear-TZFM/AM into source1, then through the wavefolder — mostly routing over existing infra |
| **Antialiased wavefolder** | Lockhart / Esqueda diode-pair model | map signal through a folding function (triangle/sine fold) with timbre/symmetry pre-stage | Esqueda/Bilbao/Välimäki VA wavefolder (DAFx); "Rounding Corners with BLAMP," DAFx-16 — https://www.dafx.de/paper-archive/2016/dafxpapers/18-DAFx-16_paper_33-PN.pdf | moderate | **ADAA** (antiderivative AA) preferred — cheaper than oversampling for folders; else 2–4× oversample + BLAMP | upgrade the existing `renderWavefolder` with 1st-order ADAA |
| Waveshaping (Plaits) | Plaits "waveshaping" | asymmetric triangle → variable wavefolder + waveshaper LUT | [external-05](research/external-05-eurorack-mi-plaits.md) engine 2 (`waveshaping_engine.cc`) | cheap–mod | ADAA | Tier-2 `MACRO` model |

ADAA reference: Parker, Zavalishin, Le Bivic, "Reducing the Aliasing of Nonlinear Waveshaping Using Continuous-Time Convolution," DAFx-16 — https://www.dafx.de/paper-archive/2016/dafx2016_submission_41.pdf . 1st-order ADAA needs only the previous sample + one guarded divide; carry extra integer headroom (folders exceed unity). Where oversampling is unavoidable, HIIR polyphase half-bands — http://ldesoras.free.fr/prod.html#src_hiir . MI's **Warps** is a ready 2-input cross-mod/folder/vocoder block designed to sit *between two oscillators* — exactly our 2-source Sound ([external-05](research/external-05-eurorack-mi-plaits.md)). This is the **highest-impact, lowest-cost** west-coast addition ([external-04](research/external-04-physical-west-experimental.md) ROI ranking #1).

---

## Family I — Formant / vocal

Vowel and voice timbres. Cheap-to-moderate; gives the synth a vocal character the Virus markets as "Formant" mode ([external-01](research/external-01-virus-ti2.md) §1.2).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| **VOSIM** | Kaegi & Tempelaars 1978 | train of decaying `sin²` pulses (windowed HF sine) gated at f0 → formant peak at sine freq | VOSIM, JAES 26(6) 1978 — https://www.aes.org/e-lib/browse.cfm?elib=3387 | cheap | windowed pulses band-limited | shipping `OscType::VOSIM`; PW=formant, waveIndex=pulses/decay |
| **FOF / FOG** | IRCAM CHANT (Rodet 1984) | each formant = excitation-triggered damped-sine grain (attack/decay-shaped); sum 3–5 formants per vowel | Rodet et al., "The CHANT Project," CMJ 8(3) 1984; Csound `fof` — https://csound.com/docs/manual/fof.html | moderate | grain windowing band-limits | Tier-2 formant macro; cheaper via the resonator/impulse equivalence (5 biquads pinged each f0) → reuses biquads; FOG = granular variant (reuse `GranularProcessor`) |
| **PAF** | Puckette 1995 | carrier sine × phase-derived bell window; stack for multiple formants | Puckette, "Formant-based audio synthesis using nonlinear distortion," JAES 43(1) 1995 — https://msp.ucsd.edu/ | cheap–mod | inherent (nonlinear distortion of a sine) | efficient single-formant osc; stack 2–3; Pd `paf~` is the BSD-ish reference |
| **LPC speech** | SAM / TMS5220; Plaits/Braids speech | time-varying all-pole lattice excited by pulse(voiced)/noise(unvoiced); coeffs streamed from phoneme/word banks | Plaits speech (MIT) — https://github.com/pichenettes/eurorack/tree/master/plaits/dsp/speech | moderate | LPC filter band-limits | port Plaits `lpc_speech_synth.cc`/`sam_speech_synth.cc` as Tier-2 model; word tables cost ROM |
| Formant filter | — | bank of 3–5 fixed band-pass peaks (A/E/I/O/U tables) driven by any source; morph between vowels | classic Klatt/CSL vowel tables; musicdsp "formant filter" | cheap | band-pass | could live as a **filter** in the FilterSet path rather than a source ([04](04-filters-and-fx.md)) — cheapest "talkbox"; pairs with the folder source |

A **vocoder** is a natural adjacent feature (Virus has one, 32 bands; the Deluge does not) and relates directly to LPC/formant — note it as an FX/cross-mod candidate (MI Warps `vocoder.cc`), not a source ([external-01](research/external-01-virus-ti2.md) §8.4; [external-05](research/external-05-eurorack-mi-plaits.md)).

---

## Family J — Granular / particle

Reuse the existing Deluge granular engine — `dsp/granular/GranularProcessor` is a grain-cloud time-stretch/freeze processor (circular grain buffer, windowed grains: pitch/position/size), currently a *sample playback mode* rather than its own `OscType` ([codebase-02](research/codebase-02-oscillators.md) §7). A granular *source* wires like the sample player. The Virus's "Grain"/"Atomizer" modes are the commercial analog ([external-01](research/external-01-virus-ti2.md) §1.2).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| Granular source | Roads "Microsound"; Virus Grain | buffer (SDRAM); grains scheduled with random pos/pitch/size/window; density/spread controls | Curtis Roads, "Microsound" (MIT Press 2001) | moderate–heavy (density-scaled) | grain window (Hann/Tukey) band-limits each grain | reuse `GranularProcessor` as a Source kind |
| Clouds-style texture | Mutable Clouds (MIT) | richer grain model: pitch/position/size/texture/density + built-in reverb; pvoc/WSOLA modes | Clouds — https://github.com/pichenettes/eurorack/tree/master/clouds | heavy | grain windowing | optional Clouds port for a richer grain UX; `clouds/dsp/fx/reverb.h` is also a reusable Dattorro reverb ([04](04-filters-and-fx.md)) |
| Swarm / cloud | Plaits "swarm" | swarm of ~8 enveloped detuned grains | [external-05](research/external-05-eurorack-mi-plaits.md) engine 9 (`swarm_engine.cc`) | moderate–heavy | per-grain windowing | Tier-2 macro |
| Particle / dust | Plaits "particle" | random (Poisson) impulses through resonators; density = timbre | [external-05](research/external-05-eurorack-mi-plaits.md) engine 11 (`particle_engine.cc`) | moderate | resonator band-limits | Tier-2 macro |

CPU scales with grain density — it self-throttles under cpuDireness by reducing concurrent grains. SDRAM bandwidth for the audio buffer is the real limit ([external-04](research/external-04-physical-west-experimental.md) §4).

---

## Family K — Noise, chaos, nonlinear, scanned

Cheap building blocks (noise, chaos) plus the experimental fringe (scanned synthesis).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| White noise | — | LCG/xorshift PRNG | [external-04](research/external-04-physical-west-experimental.md) §5c | cheap | full-band by design | a `NOISE` source + **color** control (Virus has colored noise) |
| Pink / colored noise | Voss-McCartney | white → filter (tilt) | [external-04](research/external-04-physical-west-experimental.md) §5c | cheap | filter shapes band | color param on the noise source (reuse SVF) |
| Filtered/clocked noise | Plaits "noise" | white through a tunable resonant `Svf`; timbre=cutoff, morph=Q | [external-05](research/external-05-eurorack-mi-plaits.md) engine 10 (`noise_engine.cc`) | cheap | filter | Tier-2 macro |
| Chaos (Lorenz/Rössler/logistic/Chua) | Plaits dust; chaos modules | iterate a chaotic map/ODE at audio rate; read state as audio | Slater, "Chaotic Sound Synthesis," CMJ 22(2) 1998; Bilbao, *Numerical Sound Synthesis* | cheap (maps) / moderate (ODEs, small RK) | low-pass output; oversample ODEs | audio-rate source **and** mod source ([02](02-voice-and-modulation-architecture.md)); Q-format saturation + small dt for stability |
| Feedback FM (chaos) | DX op feedback | operator feeds back into its own phase | [external-04](research/external-04-physical-west-experimental.md) §5b | cheap | clamp index | see Family C (the DX engine already does op feedback) |
| Bytebeat / digital | Braids `QUESTION_MARK` | one-line integer expression as audio | [external-05](research/external-05-eurorack-mi-plaits.md) (Braids) | cheap | inherent quantization grit | Tier-2 macro from Braids fixed-point shapes |
| **Scanned synthesis** | Verplank/Mathews/Shaw | slow mass-spring network updated at sub-audio rate; a scanning trajectory reads the instantaneous shape at audio rate | Verplank/Mathews/Shaw, ICMC 2000 — https://ccrma.stanford.edu/~bilbao/ ; Csound `scanu`/`scans` | moderate | scan table is smooth/band-limited | stretch `MACRO` model; clamp damping for fixed-point stability |

---

## Family L — Sample playback (kept as a *source*, not a track)

Sample stays a first-class **source** — distinct from any groovebox/audio-track concept, which is out of scope ([00](00-vision-and-scope.md) non-goals). It already exists: `OscType::SAMPLE`, streamed from SDRAM in clusters, with audio-rate interpolating reads (`SampleLowLevelReader`), rendered in `Voice::renderBasicSource` (not through `renderOsc`); zones via `storage/multi_range/` ([codebase-02](research/codebase-02-oscillators.md) §6–§7).

| Model | Origin | DSP technique | Reference | CPU | Anti-aliasing | Deluge mapping |
|-------|--------|--------------|-----------|-----|--------------|----------------|
| Sample / multisample | romplers | streamed playback + pitch interpolation; key-tracked zones (`MultisampleRange`) | [codebase-02](research/codebase-02-oscillators.md) §7 | moderate | interpolation on playback (+ optional mip for big transposes) | existing `OscType::SAMPLE` |
| **Round-robin** | sample-library realism | rotate among alternate takes per note within a zone | HARD CONTEXT (multisample) | moderate | as sample | add RR layer selection to the `MultiRangeArray` zone |

---

## Family M — The Mutable Instruments port (MIT) — the fastest path to breadth

Émilie Gillet released all Mutable firmware under **MIT** ([external-05](research/external-05-eurorack-mi-plaits.md); license confirmed in repo headers). The code is clean, well-factored, and runs on Cortex-M4F @168MHz — the A9 @400MHz with NEON/VFPv3 is strictly more capable per core, so the work is (a) float-vs-fixed choices, (b) **48k/32k → 44.1k** re-tuning of rate-dependent tables/coeffs, and (c) block-render integration (MI uses 12–24-sample blocks; our ≤128 is *cheaper* per-sample). **Keep every MIT copyright header**; add a `THIRD_PARTY.md` + "about" screen crediting Gillet/Mutable. MIT→GPLv3 is one-directional and clean. This is the **single richest, most directly portable body of synth DSP** for our class of CPU ([external-06](research/external-06-dsp-resources-embedded.md) top recommendation #1).

We have **already done this once**: the in-tree DX7 engine (`dsp/dx/`, Apache-2.0 msfa + GPL glue + our own `neon_fm_kernel.s`) is the exact pattern — vendor third-party DSP under its own license header, wrap in GPL Deluge glue, add a NEON fast path. The MI port should live alongside it, e.g. `src/deluge/dsp/mi/`.

Repo: https://github.com/pichenettes/eurorack (MIT). Portable off-device fork (compiles on plain C++ — useful for host tests): https://github.com/VCVRack/eurorack . Port `stmlib/dsp` + `stmlib/utils` (fixed-point helpers, `ParameterInterpolator`, `Svf`/`OnePole`, `units.h`, `Random`, `interpolation.h`) **once**, then reuse; strip all STM32 HAL.

### Plaits (24 models in one well-factored voice) — the crown jewel

Each model is a class in `plaits/dsp/engine/` (Bank 1) or `engine2/` (Bank 2, Plaits 1.2), portable one at a time, all implementing `Render(const Parameters&, float* out, float* aux, n, bool*)`. The `aux` second output gives a free second timbre/variant per engine. Plaits manual: https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/manual/ .

| # | Plaits model (file) | Technique | Deluge family | CPU |
|---|--------------------|-----------|--------------|-----|
| 0 | Virtual analog (`virtual_analog_engine`) | 2 `VariableShapeOscillator` (saw↔square+PWM+sync), detuned | A (VA) | cheap |
| 1 | Waveshaping (`waveshaping_engine`) | asym triangle → folder + waveshaper LUT | H (west coast) | cheap–mod |
| 2 | FM (`fm_engine`) | 2-op + feedback | C (FM) | cheap |
| 3 | Grain/formant (`grain_engine`) | formant/grain oscillators | I (formant) | moderate |
| 4 | Harmonic/additive (`additive_engine`) | 24-partial bank | F (additive) | moderate |
| 5 | Wavetable (`wavetable_engine`) | scanning, differentiated band-limit | B (wavetable) | moderate |
| 6 | Chord (`chord_engine`) | 4-voice paraphonic | A (VA chords) | moderate |
| 7 | Speech (`speech_engine`) | LPC + SAM word banks + formant | I (vocal) | moderate |
| 8 | Swarm (`swarm_engine`) | ~8-grain detuned swarm | J (granular) | mod–heavy |
| 9 | Noise (`noise_engine`) | filtered/resonant noise | K (noise) | cheap |
| 10 | Particle (`particle_engine`) | random impulses + resonators | K (particle) | moderate |
| 11 | String (`string_engine`) | KS/waveguide + dispersion/inharmonicity | G (physical) | moderate |
| 12 | Modal (`modal_engine`) | struck modal bank | G (modal) | heavy |
| 13 | Bass drum (`bass_drum_engine`) | 808/909 analog kick model | perc/sub | cheap–mod |
| 14 | Snare (`snare_drum_engine`) | analog snare (tone+noise) | perc | cheap–mod |
| 15 | Hi-hat (`hi_hat_engine`) | 6-square ring-mod metallic | perc | cheap–mod |
| 17 | VA+VCF (`virtual_analog_vcf_engine`) | VA osc + resonant filter model | A (VA) | cheap–mod |
| 18 | Phase distortion (`phase_distortion_engine`) | CZ-style + resonant sync window | D (PD) | moderate |
| 19 | 6-op FM (`six_op_engine`) | DX7-compatible algorithms; loads DX7 banks (MIT core) | C (FM) | heavy |
| 20 | Wave terrain (`wave_terrain_engine`) | 2-D terrain traversed by an orbit | K (experimental) | moderate |
| 21 | String machine (`string_machine_engine`) | paraphonic Solina/ARP ensemble | A/B (ensemble) | moderate |
| 22 | Chiptune (`chiptune_engine`) | NES pulse + arp chord + LFSR noise | A/K (chiptune) | cheap |

Plaits source: https://github.com/pichenettes/eurorack/tree/master/plaits . **Recommended**: expose these as the Tier-2 `MACRO` Source kind with model sub-selector + Harmonics/Timbre/Morph — mirrors Plaits' own three-knob UX and keeps the osc menu sane. Plaits alone supplies ~20 macro-oscillator slots. Even on a no-groovebox synth, the drum engines are useful as *tuned* sub-bass/percussion instruments.

### Braids — predecessor macro-oscillator (~47 fixed-point shapes)

Older, mostly **fixed-point** (Q15/Q31 — *more directly compatible* with our Q1.31 path than Plaits' float), with several models *not* in Plaits: `BOWED`, `BLOWN`, `FLUTED`, `TWIN_PEAKS_NOISE`, `CLOCKED_NOISE`, `VOWEL_FOF`, `WAVE_MAP`/`WAVE_LINE`/`WAVE_PARABOLA`, `QUESTION_MARK` (bytebeat), `CHAOTIC_FEEDBACK_FM`. A mine for CPU-cheap variety once the macro framework is in. Source: https://github.com/pichenettes/eurorack/tree/master/braids ; manual: https://pichenettes.github.io/mutable-instruments-documentation/modules/braids/manual/ .

### Rings / Elements / Clouds / Tides / Warps (heavier / dual-use)

| Module | What it is | Deluge mapping | CPU |
|--------|-----------|----------------|-----|
| **Rings** | resonator: 6 `ResonatorModel`s — modal, sympathetic strings (+quantized), string (+reverb), 2-op FM voice | `RESONATOR` Source kind; or a *post* exciting from an osc/noise | heavy |
| **Elements** | full PM voice: exciter (bow/blow/strike) → 64-mode resonator (modal/string/membrane) + tube | heaviest `PHYSICAL` model | solo-ish |
| **Clouds** | granular texture (pos/size/pitch/density/texture + reverb; pvoc/WSOLA) | richer grain source/FX | heavy |
| **Warps** | 2-input cross-mod: ring-mod/xfade, **digital wavefolder**, comparator/XOR, **vocoder**, frequency-shifter | a **2-source interaction mode** or FX — fits the `osc1×osc2` slot exactly | moderate |
| **Tides** | slope generator: LFO *or* audio-rate osc (shape/slope/smoothness/shift); also a waveshaper | oscillator **and** complex LFO/env ([02](02-voice-and-modulation-architecture.md)) | cheap–mod |

Rings — https://github.com/pichenettes/eurorack/tree/master/rings ; Elements — https://github.com/pichenettes/eurorack/tree/master/elements ; Clouds — https://github.com/pichenettes/eurorack/tree/master/clouds ; Warps — https://github.com/pichenettes/eurorack/tree/master/warps ; Tides — https://github.com/pichenettes/eurorack/tree/master/tides2 . **Marbles** (random/Markov CV) and **Stages** (segment generator) are *mod* sources, not audio sources — they belong to [02](02-voice-and-modulation-architecture.md). The shared `resonator.cc` (Rings/Elements/Plaits-modal) should be ported once and reused; `reverb.cc` (Clouds/Rings/Elements) is a reusable high-quality reverb for [04](04-filters-and-fx.md).

### Porting strategy (one-time then incremental)

| Step | Action |
|------|--------|
| 1 | Vendor `stmlib/dsp` + `stmlib/utils` under `src/deluge/dsp/mi/stmlib/` with original MIT headers. One-time. Strip STM32 HAL. |
| 2 | Build an adapter: one `MISoundSource` wrapping `Render(params, out, aux, n, &done)`; convert MI `float[-1,1]` → Q1.31 at the block boundary (NEON `vcvt`). |
| 3 | Port the Plaits engine framework + VA model end-to-end as a proof; wire as the `MACRO` Source kind with model selector + Harmonics/Timbre/Morph. |
| 4 | Map macros (and `accent`/`trigger`) to the param/patch system as patch destinations; route `aux` → second voice path / stereo / sub ([02](02-voice-and-modulation-architecture.md)). |
| 5 | Re-tune rate-dependent tables/coeffs from 48k/32k → 44.1k (mostly trivial — engines are phase-increment-driven, not sample-playback). |
| 6 | Port remaining Plaits models incrementally (highest value first: VA, waveshaping, wavetable, chord, swarm, speech, modal, string; then Rings resonator, Warps); then Elements/Clouds/Tides; then Braids fixed-point shapes. |

CPU reality: Plaits runs *one* voice on an M4 @168MHz; the A9 also pays for FX/UI/**polyphony**. Cheap models (VA/FM/noise/drums/chiptune) → moderate poly; heavy (modal/swarm/speech/6-op) → low-poly/solo-ish ([external-05](research/external-05-eurorack-mi-plaits.md); [01](01-platform-constraints.md)).

---

## Prioritized grouping (feeds [08](08-roadmap-and-phasing.md))

Aligned to the roadmap phases (Wave 1 = Phase 2; Wave 2 = Phase 3; stretch = Phase 3/6). v1 = the Virus-class core; v2 = depth; stretch = exotic/heavy.

### v1 — ship-defining (Phase 2, cheap/moderate, high impact)
- **Virtual analog** (Family A): refine PolyBLEP saw/square/triangle, add **PWM**, **hard sync**, **sub-osc**; keep supersaw/hypersaw.
- **Wavetable** (Family B): expose scan-as-mod, user import, higher-order interp (engine already exists).
- **FM** (Family C): 2-op polish, 6-op DX7 all 32 algorithms, cartridge import, 1-op feedback.
- **Phase distortion** (Family D): polish shipping `PHASE_DISTORTION`/`CzShape` + continuous DCW mod target.
- **Sample** (Family L): keep + round-robin.
- **Karplus-Strong** (Family G): cheap plucked string — do early; near-free.
- **Noise** (Family K): proper noise source + color.

### v2 — depth (Phase 3, the marquee breadth)
- **Mutable port** (Family M): `stmlib` + Plaits framework + the cheap/moderate models (VA, waveshaping, additive, wavetable, chord, swarm, speech, noise, particle, string, drums, chiptune); Rings resonator; Warps folder+vocoder.
- **West Coast** (Family H): complex osc (route source2→TZFM→folder) + ADAA wavefolder upgrade.
- **Vector** (Family E): 4-corner mix + vector envelope.
- **Granular** (Family J): `GranularProcessor` as a source.
- **Formant/vocal** (Family I): VOSIM/PAF + formant filter + LPC speech (Plaits).
- **Physical** (Family G): Jaffe-Smith extensions; 1-D waveguide string; comb/feedback KS drums.

### Stretch — exotic/heavy (Phase 3/6, gated on profiling)
- **Modal / Rings / Elements** (Family G/M): solo-ish.
- **Banded waveguides**, **waveguide reeds/winds**, large **additive**, **scanned synthesis**, **chaos/wave-terrain** (Families F/G/K).
- **Clouds**, **Tides** ports (Family M).
- Full **Braids** fixed-point shape catalog (bowed/blown/fluted/bytebeat).

**Gating dependencies** ([08](08-roadmap-and-phasing.md)): preset format versioning + string round-trip cases **before** any new `OscType`; mod matrix solid **before** mod-heavy sources (wavetable scan, modal excitation, vector X-Y); P0 profiling harness **before** committing to modal/granular/elements polyphony; expose a "this patch is heavy" indicator for solo-ish models.

---

## Recipe — how to add a new source type

Grounded in the real extension points from [codebase-02](research/codebase-02-oscillators.md) §10. Two paths depending on tier.

### Path 1 — a first-class `OscType` (Tier 1)

1. **Append an `OscType` enum value** in `src/definitions_cxx.hpp:367` (**append only** — order is positional for ring-mod). Update `kNumOscTypes` (`:388`), and `kLastRingmoddableOscType`/`kNumOscTypesRingModdable` (`:386`/`:387`) **only if** the new osc should be ring-mod-compatible (it must then sit `<= WAVETABLE`). Add string cases in `oscTypeToString`/`stringToOscType` (`util/functions.cpp:733`/`788`) or it won't round-trip.
2. **Pick a render universe.** For a cheap mono table/character wave, add an arm in `Oscillator::renderOsc` (`oscillator.cpp`): either build a band-limited `table` + `goto callRenderWave;` (gets osc-sync + amplitude for free), or early-delegate to a new `dsp::renderXxx(...)` like `PHASE_DISTORTION`/`WAVEFOLDER` (`oscillator.cpp:47–56`), repurposing `pulseWidth` / `sourceWaveIndexLastTime` as custom params. For a stateful/stereo/engine/streaming source, add a safe no-op arm in `renderOsc` (mirror `oscillator.cpp:57–60`, for stray ringmod dispatch) **and** the real `else if (oscType == NEW)` branch in `Voice::renderBasicSource` (`voice.cpp:1945+`, beside `SAMPLE`/`DX7`/`SUPERSAW`/`HYPERSAW`).
3. **Implement the DSP** in `src/deluge/dsp/`. Follow the **phase-accumulator pattern** (`uint32 phase += phaseIncrement`; top bits index a table) to reuse the existing pitch plumbing ([external-06](research/external-06-dsp-resources-embedded.md)). Prefer Q1.31 + NEON 4-lane loops (`vqdmulhq_s32` for Q31 multiply); reuse `poly_blep.h`, `bandLimitedSawQ27`, or the mip interpolators in `render_wave.cpp`. Verify on godbolt that the cross-compiler emits NEON for armv7-a+neon.
4. **Per-voice state** (stateful sources only): hold it on `unisonParts[u].sources[s]` (`voice.h` — cf. `sawStackPhases[9]` at `:147`, `dxVoice`); allocate/reset in `model/voice/voice_unison_part_source.cpp` (cf. DxVoice solicit at `:67`, saw-stack reset at `:81`).
5. **Source config**: new per-source fields go on `processing/source.h/.cpp` (cf. `dxPatch`, `czShape`, `timeStretchAmount`) with their XML read/write.
6. **Menu / l10n**: add the type to `gui/menu_item/osc/type.*` (option list + `isRelevant`) and localized names in `gui/l10n/` (regenerated `g_english.cpp`, `g_seven_segment.cpp`, `gui/menu_item/generate/g_menus.inc`); the 7-seg path needs a ≤4-char name.
7. **Serialization**: round-trip through XML (Serializer/Deserializer) **and** JSON-over-SysEx (smsysex). Bump the preset schema version ([08](08-roadmap-and-phasing.md) P0) and add a migration shim.
8. **Params**: reuse an existing patched param (PW / Wave-Index / the `pulseWidth`+`sourceWaveIndex` char-osc hack) to avoid new `Param::Local::*` + patch-matrix + automation plumbing; expose anything genuinely new as patch-cable destinations ([02](02-voice-and-modulation-architecture.md)). Every param gets a menu entry ([00](00-vision-and-scope.md) UX principle).

### Path 2 — a model inside the `MACRO` / `RESONATOR` / `PHYSICAL` Source kind (Tier 2)

1. **One-time**: stand up the macro Source kind — a single `OscType::MACRO` value plus a **model sub-selector** param (a `czShape`-style sub-enum on `Source`) and three normalized macros (Harmonics / Timbre / Morph). Wire its dispatch case in `Voice::renderBasicSource` to delegate to the selected model, exactly as `DX7`/`DxEngine` hosts a large self-contained engine behind one `OscType` + a per-voice runtime object pooled by a global engine ([codebase-02](research/codebase-02-oscillators.md) §9).
2. **Per model**: add a class implementing the model's render (for Mutable ports, drop in the ported `plaits/dsp/engine/` class against the ported `stmlib`, behind the `MISoundSource` adapter). Register it in the sub-selector table.
3. **Macros → params**: map the three macros (+ `accent`/`trigger` and any extra per-model params) into the param/patch system once; new models reuse that plumbing for free. Route the engine's `aux` output to the second voice path / stereo / sub.
4. **Serialization**: the model index + macros serialize through XML/JSON like any param; version the format.
5. **Licensing** (Mutable): keep the MIT header in every ported file; list the model and its provenance in `THIRD_PARTY.md` + the "about" screen. Don't conflate MIT (MI) with Apache-2.0 (the in-tree DX engine).

This two-path recipe is what lets the catalog scale: a handful of Tier-1 entries for the everyday palette, and an open-ended Tier-2 bay for the long tail (the full Mutable port and the exotic families).

---

## Cross-references

- Engine, two render universes, existing sources, extension points: [codebase-02-oscillators](research/codebase-02-oscillators.md)
- Classic/VA DSP detail: [external-03-classic-osc](research/external-03-classic-osc.md)
- Physical / west-coast / formant / experimental: [external-04-physical-west-experimental](research/external-04-physical-west-experimental.md)
- Mutable port + Plaits model list + licensing: [external-05-eurorack-mi-plaits](research/external-05-eurorack-mi-plaits.md)
- Embedded optimization, AA toolbox, cost classes, vendor catalog: [external-06-dsp-resources-embedded](research/external-06-dsp-resources-embedded.md)
- North-star reference instrument: [external-01-virus-ti2](research/external-01-virus-ti2.md)
- Voice & modulation (where these sources plug in): [02-voice-and-modulation-architecture](02-voice-and-modulation-architecture.md)
- Filters/FX (LPG, vocoder, formant filter, reverb reuse): [04-filters-and-fx](04-filters-and-fx.md)
- Platform budget bounding all of the above: [01-platform-constraints](01-platform-constraints.md)
- Phasing into releases: [08-roadmap-and-phasing](08-roadmap-and-phasing.md)

---

*Cost classes are hypotheses until the P0 profiling harness ([08](08-roadmap-and-phasing.md)) measures them on hardware. Re-validate `file:line` citations against `src/definitions_cxx.hpp`, `dsp/oscillators/oscillator.cpp`, and `Voice::renderBasicSource` (`voice.cpp:1945`) as the codebase evolves.*
