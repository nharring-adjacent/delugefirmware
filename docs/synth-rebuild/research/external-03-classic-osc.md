# External Research 03 — Classic / Vintage Oscillator & Synthesis Architectures

Scope: concrete DSP implementation references for the classic sound-source architectures we want in the
performance-synth rebuild. Each section gives (a) how it works, (b) the key DSP technique, (c) CPU cost class
on our ~400 MHz Cortex-A9 (single core, NEON SIMD, fixed-point Q1.31, 44.1 kHz, ≤128-sample blocks), and
(d) a citation/URL the implementer can use directly in doc 03.

CPU cost classes used below: **cheap** (a few mul/add per sample, fine for 24 voices), **moderate** (per-sample
branch + a handful of polynomial terms, or 2–4× oversampling, OK for ~16–24 voices), **heavy** (FFT/IFFT,
many partials, or large table reads per sample — budget-limited, expect <8–12 voices or block-rate updates).

Existing assets in this repo to reuse (verified to exist — these are the primary build-on points for doc 03):
- `src/deluge/dsp/oscillators/poly_blep.h` — a real **single-sided** PolyBLEP + **PolyBLAMP** + Q31-saturate
  helper set (`polyBlepPost`, `polyBlampPost`, `satQ31AfterAdd`), Q32 phase convention, float-division hoisted
  out of the hot loop. Comment in-file explains the deliberate single-sided tradeoff (kills ~half the alias
  energy at a fraction of the 2-point cost).
- `src/deluge/dsp/oscillators/band_limited_saw.h` — band-limited saw using the above.
- `src/deluge/dsp/oscillators/supersaw.{h,cpp}` + `hypersaw.{h,cpp}` — 7-saw supersaw: `renderSupersaw()`
  takes 7 Q32 phase accumulators (centre at index 3, ±3 side steps), a nonlinear detune curve, a side-mix,
  and renders mono or interleaved stereo. Already wired through `processing/source.cpp` and
  `model/voice/voice_unison_part_source.cpp`.
- `src/deluge/dsp/oscillators/sine_osc.{h,cpp}`, `oscillator.{h,cpp}` — sine table + dispatch.
- `src/deluge/storage/wave_table/` — a full **mip-mapped band-limited WAVETABLE** engine: `WaveTable::render()`
  supports per-pitch band selection (`WaveTableBand::maxPhaseIncrement`), wave-index morph
  (`waveIndex`/`waveIndexIncrement`), **and osc-sync** (`doOscSync`, `resetterPhase`,
  `resetterDivideByPhaseIncrement`). See `wave_table.h:42-78`, `wave_table_band_data.cpp`.
- `src/deluge/dsp/dx/` — complete 6-operator DX7/FM engine. `src/deluge/dsp/fft/` — FFT (for additive/IFFT).
The current synth already ships these (see recent commits `60213091 [Super|Hyper]Saw fixes`,
`16593992 Flatten Arp`). doc 03 should treat them as the existing substrate to extend, not reinvent.

---

## 1. Analog VCO modeling — band-limited saw / square / tri / PWM + HARD SYNC

The naive way to make a saw is `phase += inc; out = 2*phase-1; wrap`. The discontinuity at wrap aliases badly
(a 1 kHz saw at 44.1 kHz folds dozens of inharmonic partials back into the audible band). Every technique below
is a way to *band-limit the discontinuity* so the spectrum stops at Nyquist.

### 1a. PolyBLEP (Polynomial Band-Limited Step) — the workhorse
- **How**: render the trivial (aliased) waveform, then at each discontinuity add a small correction polynomial
  spanning ±1 sample around the wrap point. For a unit step the 2-point residual is:
  `t<dt: out -= t/dt - t²/(2dt²) - 0.5` for the leading sample and a mirrored term for the trailing one,
  where `dt = phaseInc` (normalized 0..1 per sample). Square = two BLEPs (up + down) per period; PWM = move
  the second BLEP by the duty cycle; triangle = integrate a band-limited square (leaky integrator) or use
  PolyBLAMP (band-limited *ramp*) on the slope discontinuities.
- **Key technique**: 1st/2nd-order polynomial residual added in-place; no tables, no oversampling.
- **CPU**: **cheap**. ~4–8 extra mul/add only on the 1–2 samples near a discontinuity. Best default for our
  primary VCOs across all 24 voices.
- **Cite**: Martin Finke, "Audio Plugins Part 9: PolyBLEP Oscillator,"
  http://www.martin-finke.de/articles/audio-plugins-009-polyblep-oscillator/ ; KVR thread w/ reference code
  (Tale, public domain) https://www.kvraudio.com/forum/viewtopic.php?t=375517 . PolyBLAMP for tri:
  Esqueda/Välimäki/Bilbao, "Rounding Corners with BLAMP," DAFx-15,
  https://www.dafx.de/paper-archive/2016/dafxpapers/18-DAFx-16_paper_33-PN.pdf

### 1b. minBLEP (minimum-phase BLEP) — higher quality, table-based
- **How**: precompute a minimum-phase band-limited step (windowed-sinc integrated, then min-phase
  transformed) as a short table. On each discontinuity, splice a scaled copy of that table into the output
  via fractional-delay interpolation. Minimum-phase = no pre-ringing (causal), unlike linear-phase BLEP.
- **Key technique**: offline-generated BLEP table + runtime convolution of the splice (a few taps).
- **CPU**: **moderate** (table read + interpolation per discontinuity; more accurate than PolyBLEP). Good for
  hard-sync where discontinuities are large/frequent.
- **Cite**: Eli Brandt, "Hard Sync Without Aliasing," ICMC 2001 — the original minBLEP paper,
  https://www.cs.cmu.edu/~eli/papers/icmc01-hardsync.pdf ; code: minBLEP generators on github
  (e.g. https://github.com/cesaref/aleatoric-music — search "minblep"); also the canonical implementation
  in VCV Rack `dsp/minblep.hpp` (BSD/GPL), https://github.com/VCVRack/Rack

### 1c. BLIT (Band-Limited Impulse Train) + integration
- **How**: synthesize a sum-of-windowed-sincs impulse train (closed-form via the "Dirichlet kernel"/SincM),
  then leaky-integrate to get saw/square. Stilson & Smith's original method.
- **Key technique**: closed-form BLIT formula `sin(πNt)/(N·sin(πt))` per sample + DC-blocking integrator.
- **CPU**: **moderate** (a couple of trig/division per sample). We do NOT currently have a BLIT engine in-tree
  (the existing path is PolyBLEP via `poly_blep.h`, not BLIT). BLIT is mostly of interest as a quality
  reference; for production prefer the existing PolyBLEP/PolyBLAMP or the wavetable engine.
- **Cite**: Stilson & Smith, "Alias-Free Digital Synthesis of Classic Analog Waveforms," ICMC 1996,
  https://ccrma.stanford.edu/~stilti/papers/blit.pdf ; reusable fixed-point band-limited synth: Blargg
  Blip_Buffer (LGPL), https://www.slack.net/~ant/libs/audio.html — could be vendored if a true BLIT is wanted.

### 1d. DPW (Differentiated Parabolic Waveform) — cheapest alias reduction
- **How**: a saw squared is a parabola; differentiate it (first difference) and scale → an alias-suppressed
  saw with no tables and no per-discontinuity branch. Generalizes to higher orders for steeper rolloff.
- **Key technique**: `y[n] = (p[n]² - p[n-1]²) · c`, where `p` is the trivial saw and `c = fs/(4·f·(1-f/fs))`.
- **CPU**: **cheap** (one multiply, one subtract, one state var). Slightly worse HF aliasing than PolyBLEP
  but branch-free → SIMD-friendly across all voices.
- **Cite**: Välimäki, "Discrete-Time Synthesis of the Sawtooth Waveform with Reduced Aliasing," IEEE SPL 2005;
  Välimäki & Huovilainen, "Antialiasing Oscillators in Subtractive Synthesis," IEEE Signal Processing Mag.,
  Mar 2007 — **the master tutorial**, covers BLIT/BLEP/DPW/minBLEP side-by-side with cost analysis. PDF:
  http://www.acoustics.hut.fi/publications/papers/spmag-cm/ (search "Antialiasing Oscillators"); see also
  Pekonen, "Filter-Based Oscillator Algorithms," and Nam et al., "Alias-Suppressing Oscillators Based on
  Differentiated Polynomial Waveforms," IEEE TASLP 2010,
  https://ccrma.stanford.edu/~jnam/publications/2010_TASLP_diff_poly.pdf

### 1e. HARD SYNC
- **How**: a "slave" oscillator's phase is force-reset whenever a "master" oscillator wraps. The forced reset
  creates an extra, *arbitrary-position* discontinuity → the classic screaming sync timbre, and the worst
  aliasing offender. Must band-limit the reset edge.
- **Key technique**: detect master wrap → compute fractional sub-sample reset time → insert a BLEP/minBLEP at
  the slave's value-jump (size = pre-reset value minus post-reset value). minBLEP is the textbook choice here.
- **CPU**: **moderate**. PolyBLEP works and is cheaper but minBLEP is cleaner for the big jumps sync produces.
- **In-repo**: the wavetable engine `WaveTable::render()` (`wave_table.h:47-50`) ALREADY plumbs osc-sync via a
  resetter phase (`doOscSync`, `resetterPhase`, `resetterDivideByPhaseIncrement`). Use that as the existing
  model for how sync is wired, and extend the analog-VCO PolyBLEP path to band-limit the reset edge the same way.
- **Cite**: Brandt ICMC 2001 (1b); Välimäki/Huovilainen 2007 §IV (1d). Practical fixed-point notes: VCV Rack
  `VCO` source and Surge XT `oscillators/ClassicOscillator` (GPL),
  https://github.com/surge-synthesizer/surge

---

## 2. SUPERSAW (Roland JP-8000 / JP-8080)

- **How**: 7 detuned saws summed. Roland's secret sauce reverse-engineered by Szabo: (1) a non-linear DETUNE
  curve mapping the front-panel knob to the spread of the 6 side-saws around the center saw; (2) a MIX curve
  controlling side-saw vs center-saw level (the center stays ~constant, sides rise with mix); (3) a HIGH-PASS
  filter tracking the note pitch to thin the low end; (4) free-running, randomized initial phases so the
  saws never phase-lock.
- **Key technique**: 7 band-limited saws (PolyBLEP each) + Szabo's empirically-fit detune polynomial:
  `detune = 1 - 0.0218 + ... ` (5th-order curve in his thesis, Fig. table). Side gains from the mix curve;
  center gain `= -0.55·mix + 0.97`, side gain `= -0.74·mix² + 0.97·mix + 0.18`.
- **CPU**: **moderate→heavy**: 7× a cheap PolyBLEP saw per voice. Fine for a *lead* patch (few voices); to run
  many voices, consider a wavetable-baked supersaw or lower oversampling.
- **In-repo**: `renderSupersaw()` in `supersaw.cpp` already does exactly this — 7 Q32 phase accumulators
  (centre at index 3, ±3 side steps), a nonlinear detune curve mapped from the PULSE-WIDTH param, and a
  side-mix from the WAVE-INDEX param (see header comment in `supersaw.h:24-39`). Extend it (e.g. expose
  Szabo's exact mix/detune polynomials, add the pitch-tracking HPF) rather than rewriting.
- **Cite**: Adam Szabo, "How to Emulate the Super Saw" (KTH thesis), the definitive source —
  https://www.adamszabo.com/internet/adam_szabo_how_to_emulate_the_super_saw.pdf ; concise writeups:
  https://forum.cockos.com/showthread.php?t=159348 ; Surge "Super Wave"/"Classic" wide modes (GPL) for a
  working fixed/float reference.

---

## 3. WAVETABLE (PPG Wave / Waldorf Microwave / Serum-style)

- **How**: a bank of single-cycle waveforms ("frames"); the oscillator reads one frame and an index morphs
  (interpolates) between adjacent frames over time/modulation. PPG/Microwave used short 8-bit tables with
  hard frame switches and characteristic aliasing; Serum/modern uses long 2048-sample float frames with
  smooth crossfades and proper band-limiting.
- **Key technique (anti-aliasing)**: **mip-mapping** — store each frame pre-filtered at several octave bands
  (e.g. full bandwidth, then halved harmonics per octave up). At render time pick the mip whose highest
  partial stays below Nyquist for the current pitch (and crossfade between two mips to avoid zipper). Within
  a frame, use linear or cubic (Hermite/Catmull-Rom) interpolation between samples; across frames, linear
  crossfade. Generate mips offline via FFT band-limit-and-resynthesize.
- **CPU**: **cheap→moderate** *per oscillator*: 2 table reads (two mips) + 2 frame reads + interpolation. The
  cost is RAM/flash for the mip pyramid, which fits comfortably in our 64 MB SDRAM. This is the best
  "many timbres, low CPU" engine for us.
- **In-repo**: we ALREADY have this — `src/deluge/storage/wave_table/`. `WaveTableBand` holds per-band
  (per-octave) data with a `maxPhaseIncrement` selector = the mip pyramid; `WaveTable::render()` takes
  `waveIndex`/`waveIndexIncrement` for frame morph and supports osc-sync. The kernel-based interpolation lives
  in `doRenderingLoop()` (`wave_table.h:70-77`). For doc 03 the work is mostly *front-end* (more frame banks,
  Serum-style import, UI) plus possibly higher-order interpolation; the engine exists.
- **Cite**: "Wavetable Synthesis 101, A Fundamental Perspective," Bristow-Johnson, AES 1996 —
  https://www.musicdsp.org/files/Wavetable-101.pdf ; mip-mapping & band-limiting how-to: Surge wavetable
  oscillator (GPL) https://github.com/surge-synthesizer/surge and the Vital synth (GPL) wavetable engine
  https://github.com/mtytel/vital ; interpolation choices: Olli Niemitalo, "Polynomial Interpolators for
  High-Quality Resampling of Oversampled Audio," http://yehar.com/blog/wp-content/uploads/2009/08/deip.pdf

---

## 4. VECTOR synthesis (Prophet VS / Korg Wavestation)

- **How**: 4 oscillators placed at the corners of a square (A/B/C/D); a 2-D joystick (X,Y) crossfades a
  mix among the four. An envelope/LFO can *automate the joystick path* (the "vector envelope") to sweep the
  blend over time. Wavestation added "wave sequencing" (stepping through a list of single-cycle waves with
  per-step duration + crossfade) on top.
- **Key technique**: 4 source oscillators (any of §1/§3) summed with bilinear weights
  `wA=(1-x)(1-y), wB=x(1-y), wC=(1-x)y, wD=xy`; a vector envelope is just a 2-D breakpoint path driving X/Y at
  block rate. Wave sequencing = a small sequencer that re-points each oscillator's wavetable frame + crossfade.
- **CPU**: **moderate** (4 oscillators per voice + 4 mults). Maps perfectly to our 7-seg + pad UI: a 2-D pad
  region as a literal joystick, corner pads = A/B/C/D source select, intensity = current weight.
- **Cite**: Sequential Prophet VS / Korg Wavestation manuals (architecture); modern open implementations:
  VCV Rack vector-mix modules; Surge "Wavetable + Window" and scene morph. Background: Gordon Reid, "Synth
  Secrets" (Sound on Sound) part on vector synthesis,
  https://www.soundonsound.com/techniques/synth-secrets-all-63-parts

---

## 5. PHASE DISTORTION (Casio CZ)

- **How**: keep a sine read-table but *warp the phase ramp* before lookup. Instead of `phase` advancing
  linearly, pass it through a piecewise function that spends more/less time in regions of the sine → the
  output morphs sine→saw→square-ish. CZ used 8 selectable distortion shapes + an envelope on the distortion
  amount (the "DCW"). Resonant timbres come from a "window" that retriggers a high-frequency segment each
  master period.
- **Key technique**: phase-remap `φ' = f(φ)`; the canonical "saw-like" map is two-segment: for `φ<d`,
  `φ' = φ·(0.5/d)`; for `φ≥d`, `φ' = 0.5 + (φ-d)·(0.5/(1-d))` — a knee at fraction `d` set by the DCW.
  Output `= sin(2π·φ')`. Anti-alias by either mild oversampling or band-limiting the steep segment (the knee
  is a soft discontinuity, far gentler than a raw saw).
- **CPU**: **cheap** (one remap branch + one sine table read). Excellent CPU/character ratio; a great
  "vintage digital" engine for us.
- **Cite**: Casio CZ patents / "Phase Distortion Synthesis" overview, Wikipedia + Sound on Sound. Working DSP
  code: musicdsp.org "Casio CZ phase distortion" and the open "CZ" oscillator in Surge ("Sine" w/ FM/PM modes)
  and in the "Microtonal/CZ" VCV modules; tutorial https://en.wikipedia.org/wiki/Phase_distortion_synthesis

---

## 6. FM / PHASE-MODULATION (Yamaha DX7 / TX81Z)

- **How**: operators (sine oscillators each with their own envelope) modulate each other's *phase* (Yamaha's
  "FM" is really phase modulation). 6 operators (DX7) wired by one of 32 fixed "algorithms" (a DAG of
  carriers + modulators). Feedback on an operator self-modulates → saw/noise-like timbres. TX81Z added 8
  non-sine operator waveforms.
- **Key technique**: per operator `out = A·sin(2π·phase + modInput)`; carriers sum to output, modulators feed
  the next op's `modInput`. Feedback uses the averaged last 1–2 outputs to stay stable. Algorithm = a small
  routing table. Aliasing is usually acceptable (sines + bounded index) but extreme index/feedback aliases;
  optional 2× oversample on hot patches.
- **CPU**: **moderate→heavy** (6 sine reads + envelopes + routing per voice). **We already have a complete
  6-op engine in `src/deluge/dsp/dx/`** (DX7 path) — reuse it; this section is mainly to document operator
  count, the algorithm table, and exact phase-mod math for the unified-osc abstraction in doc 03.
- **Cite**: John Chowning, "The Synthesis of Complex Audio Spectra by Means of Frequency Modulation," JAES
  1973 (foundational) https://www.aes.org/e-lib/browse.cfm?elib=1954 ; the open **Dexed** DX7 emulation (GPL)
  https://github.com/asb2m10/dexed and its `msfa` core (the Music Synthesizer for Android engine, Apache-2.0)
  https://github.com/google/music-synthesizer-for-android — both are excellent fixed/float references and
  algorithm tables; in-repo `dsp/dx/` already adapts msfa-style code.

---

## 7. ADDITIVE synthesis

- **How**: sum N sine partials, each with independent amplitude (and optionally frequency/phase) envelopes.
  Inherently alias-free (just never add a partial above Nyquist). The "true" Fourier synth; expensive at
  scale but unmatched for evolving inharmonic/organ/bell tones.
- **Key technique**: two routes — (a) **oscillator-bank** (one phase accumulator + sine read per partial:
  flexible, ~N table reads/sample, heavy for large N); (b) **IFFT/overlap-add** (fill a spectrum buffer with
  partial amplitudes, inverse-FFT a block, overlap-add): far cheaper for *many* partials, at the cost of
  block latency and coarser per-partial frequency control. We have an FFT in `src/deluge/dsp/fft/`.
- **CPU**: **heavy** for osc-bank with >~16 partials × 24 voices; **moderate** via shared IFFT at low voice
  counts. Realistic plan: cap partials (e.g. 16–32) or reserve additive for mono/duo "lead/pad" modes.
- **Cite**: Smith & Serra, "PARSHL / Spectral Modeling Synthesis," CCRMA —
  https://ccrma.stanford.edu/~jos/parshl/ ; IFFT additive ("FFT⁻¹ synthesis") Rodet & Depalle, and JOS
  "Spectral Audio Signal Processing," https://ccrma.stanford.edu/~jos/sasp/ ; open code: Loris, and the
  additive engine in "Additive" VCV modules.

---

## 8. PWM & SUB-OSCILLATOR

- **PWM**: a band-limited square is two BLEP edges per period; pulse width = move the falling edge by the duty
  cycle `d ∈ (0,1)`. LFO-modulate `d` for the classic moving-pulse string sound. Watch the two edges never
  collide (`clamp d`).
  - **Technique**: `out = (φ<d ? +1 : -1)` trivial, then PolyBLEP at both the `0→` rising edge and the `φ=d`
    falling edge (second BLEP scaled the same, offset by `d`). **Cheap.**
- **SUB-OSC**: a square/sine one or two octaves below the main osc, phase-locked to it (reset sub phase on
  main wrap, or run sub at exactly inc/2, inc/4). Adds weight with negligible cost.
  - **Technique**: divide the main phase accumulator by 2/4 (frequency divider) → band-limit its edges with
    the same BLEP. **Cheap.**
- **Cite**: same PolyBLEP refs as §1a (Finke / Tale KVR); SOS "Synth Secrets" on pulse width modulation and
  sub-oscillators (parts on the oscillator), https://www.soundonsound.com/techniques/synth-secrets-all-63-parts

---

## Summary table — pick-list for doc 03

| Engine | Core DSP | Anti-alias method | CPU class | Reuse in repo |
|---|---|---|---|---|
| Analog VCO (saw/sq/tri/PWM) | trivial wave + correction | PolyBLEP (default), DPW (SIMD), minBLEP/BLIT (HQ) | cheap–moderate | `oscillators/poly_blep.h`, `band_limited_saw.h` |
| Hard sync | slave reset + edge BLEP | minBLEP / PolyBLEP | moderate | `wave_table.h` osc-sync; extend `poly_blep.h` |
| Supersaw | 7 detuned saws + curves | PolyBLEP ×7 | moderate–heavy | `oscillators/supersaw.cpp` (shipped) |
| Wavetable | frame interp + morph | mip-mapped band-limit | cheap–moderate | `storage/wave_table/` (shipped) |
| Vector | 4-osc bilinear blend | inherits source AA | moderate | reuse any osc |
| Phase distortion | phase remap + sine | mild oversample / PolyBLAMP | cheap | `sine_osc.h` + `poly_blep.h` (BLAMP) |
| FM/PM (6-op) | phase-mod operators + algos | sines + opt. 2× OS | moderate–heavy | **`dsp/dx/`** (shipped) |
| Additive | sine bank or IFFT | inherent | heavy / moderate(IFFT) | `dsp/fft/` |
| PWM / sub | 2-edge square / phase divide | PolyBLEP | cheap | `poly_blep.h` |

### Top-priority external code to vendor/reference (licenses noted)
- **Surge XT** oscillators (`src/common/dsp/oscillators/`), GPL-3 — production fixed/float reference for
  classic, wavetable, FM, sync, super-saw: https://github.com/surge-synthesizer/surge
- **Dexed / msfa**, GPL / Apache-2.0 — DX7 6-op (matches our `dsp/dx/`):
  https://github.com/asb2m10/dexed , https://github.com/google/music-synthesizer-for-android
- **Vital** (GPL-3) — modern wavetable + mip pyramid generation: https://github.com/mtytel/vital
- **VCV Rack** `dsp/minblep.hpp`, `dsp/blep` — BSD-friendly minBLEP/PolyBLEP primitives:
  https://github.com/VCVRack/Rack
- **Blargg Blip_Buffer** (LGPL), https://www.slack.net/~ant/libs/audio.html — NOT yet in-tree; vendor only if
  a true BLIT engine is wanted. Our existing alias-free path is PolyBLEP (`oscillators/poly_blep.h`), not BLIT.

Note for the implementer: many of these architectures are PARTLY OR FULLY BUILT already (PolyBLEP saw,
supersaw, mip-mapped wavetable with sync, 6-op FM). doc 03 should frame the work as (a) phase-distortion and
vector as NEW small engines composed from the existing sine/wavetable primitives, (b) additive as the one
genuinely heavy new build (lean on `dsp/fft/`), and (c) the rest as feature/UI extensions of shipped code.

### Single most important paper to read first
Välimäki & Huovilainen, **"Antialiasing Oscillators in Subtractive Synthesis,"** IEEE Signal Processing
Magazine, March 2007 — it is the rosetta stone tying BLIT, BLEP, minBLEP, and DPW together with quality vs.
CPU tradeoffs, exactly the decision we make in doc 03.
