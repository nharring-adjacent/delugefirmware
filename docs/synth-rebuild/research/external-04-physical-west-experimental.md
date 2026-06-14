# External Research 04 — Physical Modeling, West Coast & Experimental Sound Sources

Scope: concrete DSP references for synthesis families absent from the current Deluge engine.
Target platform reality check: Renesas RZ/A1L, ARM Cortex-A9 @ ~400 MHz (single core, has VFPv3/NEON
but firmware is fixed-point Q1.31), 1 MB tightly-coupled internal RAM + 64 MB external SDRAM,
44.1 kHz, rendered in <=128-sample blocks, global pool of `kNumVoicesStatic = 24` voices,
`kNumSources = 2` per `Sound`. A standalone 6-op FM engine already lives in `src/deluge/dsp/dx/`
and a granular path in `src/deluge/dsp/granular/` — both prove the codebase can host alternate
self-contained sound sources behind a source abstraction.

CPU cost classes used below (per voice, relative budget at 24-voice polyphony):
- **A (cheap)**: comparable to a wavetable/analog osc; full 24-voice poly safe.
- **B (moderate)**: a few delay lines / small filter banks; ~8-16 voice poly realistic.
- **C (heavy)**: large modal banks, oversampled nonlinearities, FFT/IFFT; mono–4 voice / paraphonic.
- **D (very heavy)**: granular clouds, large scanned strings; mono engine, time-shared.

---

## 1. Karplus-Strong, Digital Waveguides, Banded Waveguides, Modal

### 1a. Karplus-Strong (KS) + Jaffe-Smith extensions
- **Technique**: noise burst (or arbitrary excitation) into a delay line of length `N ≈ fs/f0`
  with a feedback loop containing a low-pass averaging filter `y[n] = 0.5*(x[n] + x[n-1])`.
  The simple 2-tap loop = the original KS pluck.
- **Jaffe-Smith extensions** add the controls that make it musical: tuning via a fractional-delay
  **all-pass interpolator** (sub-sample `N`), a **loop-gain / decay-stretch** factor `ρ`, a
  **dynamics filter** (pick hardness = one-pole on the excitation), **pick position** comb filtering
  `(1 - z^-pN)`, **string damping** frequency dependence, and **sympathetic/coupled strings**.
- **Reference**: Karplus & Strong, "Digital Synthesis of Plucked-String and Drum Timbres,"
  CMJ 7(2), 1983. Jaffe & Smith, "Extensions of the Karplus-Strong Plucked-String Algorithm,"
  CMJ 7(2), 1983 (reprinted in *The Music Machine*, MIT Press). Canonical online treatment:
  Julius O. Smith, *Physical Audio Signal Processing* (PASP),
  https://ccrma.stanford.edu/~jos/pasp/ — see the "Karplus-Strong Algorithm" and
  "Digital Waveguide Strings" chapters. STK reference impl: `Plucked.cpp`, `Twang.cpp`.
- **CPU**: **A**. One delay line (max ~`fs/lowest_note` ≈ 44100/27.5 ≈ 1600 samples for low A0,
  ~6.4 KB at int32), one 1–2 tap filter, one all-pass. Trivially poly to 24.
- **Embedded feasibility**: Excellent. Fixed-point is the *native* idiom here (the 1983 paper ran
  on an integer microprocessor). Delay buffers fit in SDRAM; the hot loop is one read, one write,
  one MAC. Watch fractional-delay all-pass coefficient quantization at high pitch (short `N`):
  use a Lagrange/Thiran all-pass and keep `N >= 2` integer samples + fractional all-pass.

### 1b. Digital Waveguide synthesis (Julius O. Smith)
- **Technique**: model a 1-D acoustic medium (string, bore, tube) as a **bidirectional delay line**
  pair (left/right travelling waves) with **scattering junctions** at terminations/bores and a
  single lumped **loop filter** that aggregates losses & dispersion. Bowed string adds a nonlinear
  friction junction; wind adds a reed/lip reflection nonlinearity + bell radiation filter.
- **Reference**: J.O. Smith, *Physical Audio Signal Processing*,
  https://ccrma.stanford.edu/~jos/pasp/ (waveguide chapters); foundational paper
  "Physical Modeling Using Digital Waveguides," CMJ 16(4), 1992,
  https://ccrma.stanford.edu/~jos/pmudw/. Open code: **STK** (Synthesis ToolKit, Cook/Scavone,
  permissive MIT-style license) — `Clarinet.cpp`, `Bowed.cpp`, `Flute.cpp`, `Brass.cpp`,
  https://github.com/thestk/stk . Faust `physmodels.lib` (GPL/LGPL) is a rich, readable source.
- **CPU**: **B** for single waveguide + one loop filter + one nonlinear junction. Bowed/reed needs
  a small lookup table for the friction/reflection curve.
- **Embedded feasibility**: Good. Cost ≈ 2 delay reads/writes + one biquad-ish loop filter + a
  table-lookup nonlinearity per sample. The nonlinear junction can be a precomputed Q-format LUT
  with linear interpolation. Stability needs loop-gain `< 1`; keep loop filter passive in fixed point
  (clamp coefficients). 8-voice realistic. Strong candidate for "physical reeds/strings" pads.

### 1c. Banded Waveguides
- **Technique**: for inharmonic/dispersive bars, bells, glasses, bowed cymbals — run **several
  band-limited waveguides in parallel**, each a band-pass filter + short delay tuned to one mode,
  summed. Bridges the gap between pure modal (no travelling-wave excitation feel) and full waveguide.
- **Reference**: Essl, Serafin, Cook, Smith, "Theory of Banded Waveguides," CMJ 28(1), 2004,
  https://ccrma.stanford.edu/~serafin/ . STK: `BandedWG.cpp` (tibetan bowl, glass, marimba presets).
- **CPU**: **B–C**. Cost scales linearly with number of modes (typ. 4–8 bands).
- **Embedded feasibility**: Moderate. Each band = 1 biquad + 1 short delay. 6 bands ≈ 6 biquads/sample,
  fine for a few voices. Good for metallic/percussive west-coast-adjacent timbres on the pads.

### 1d. Modal / resonator synthesis (Mutable Rings/Elements style)
- **Technique**: model the object as a **parallel bank of damped resonators** (each a 2-pole
  band-pass / complex one-pole), excited by an impulse, noise burst, or a *sustained* exciter
  (bowed friction, blown noise, granular). Rings exposes "Modal resonator," "Sympathetic strings"
  (=KS bank), and "Modal" with inharmonicity, brightness, position, structure macros.
- **Reference**: Mutable Instruments **Rings** (`resonator.cc`, `string.cc`) and **Elements**
  (`resonator.cc`, `exciter.cc`, `tube.cc`) — source is MIT-licensed, an exemplary fixed-point-friendly
  reference: https://github.com/pichenettes/eurorack (dirs `rings/`, `elements/`). The DSP is
  documented in Émilie Gillet's code comments; ports exist (e.g. `mi-UGens`, VCV `Audible Instruments`).
- **CPU**: **B** (Rings modal, ~24–64 partials with a cheap per-partial recurrence) to **C** (Elements
  full exciter+resonator+tube). Rings runs ~48 modes on an STM32F4 @168 MHz — Cortex-A9 @400 MHz has
  ample headroom for a few voices.
- **Embedded feasibility**: Very good, and the *single most directly portable reference* we have —
  Rings/Elements were written for a Cortex-M4 in 32-bit fixed/float; the math maps cleanly to Q1.31.
  The "position/brightness/structure/damping" macro mapping is also a great template for our
  encoder + RGB-pad control surface. Recommend this as the flagship physical-model source.

---

## 2. West Coast — Complex Oscillator + Wavefolding (Buchla / Serge)

### 2a. Wavefolding (the core west-coast timbre move)
- **Technique**: drive a sine/triangle through a **folding nonlinearity** (triangle-wave or
  `sin`-based transfer) with a gain/offset "timbre" + "symmetry" pre-stage. Folding generates rich,
  *level-dependent* odd/even harmonics — the Buchla 259/Serge wavefolder sound. Naive folding
  **aliases badly**; antialiasing is mandatory.
- **Antialiasing references** (the load-bearing papers):
  - F. Esqueda, H. Pöntynen, J.O. Smith, V. Välimäki, "Barberpole Phasing and Folding..." and
    especially **Esqueda, Välimäki, Bilbao, "Aliasing Reduction in Soft-Clipping Algorithms"**
    (EUSIPCO 2015) and **"Rounding Corners with BLAMP"** (DAFx-16),
    http://www.dafx16.vutbr.cz/dafxpapers/ — BLEP for steps, **BLAMP** for the corner discontinuities
    a folder produces (slope discontinuity → 2nd-order BLAMP correction).
  - Antiderivative AntiAliasing (ADAA): Parker, Zavalishin, Le Bivic, "Reducing the Aliasing of
    Nonlinear Waveshaping Using Continuous-Time Convolution," DAFx-16,
    http://www.dafx16.vutbr.cz/dafxpapers/20-DAFx-16_paper_41-PN.pdf — apply the antiderivative trick
    to the folding transfer function; 1st-order ADAA is cheap and very effective for folders.
  - **Lockhart wavefolder / diode model**: Macak & Lockhart-style physical diode-pair folder
    (Buchla 259 emulation), see Hélie/Esqueda model discussions and the
    "Virtual Analog Buchla 259 Wavefolder" line of work (Esqueda et al., JAES/DAFx).
- **CPU**: **A** (polynomial fold + 1st-order ADAA) to **B** (sin-fold with 2x–4x oversampling +
  BLAMP). ADAA needs to store the previous sample + one branch (divide by `x[n]-x[n-1]`, guarded).
- **Embedded feasibility**: Very good. A polynomial (e.g. 5th-order) triangle folder with 1st-order
  ADAA is a handful of MACs + one guarded divide per sample — fits fixed point if you carry extra
  headroom bits (fold output can exceed input range). Oversampling 2x is affordable for a few voices.
  This is the **highest-impact, lowest-cost** west-coast addition: a folder post-stage on the
  existing oscillators instantly yields Buchla-ish timbre.

### 2b. Complex Oscillator (two-oscillator + AM/FM cross-mod + folder)
- **Technique**: Buchla 259 "Complex Oscillator" = a **principal** oscillator (with the wavefolder/
  "timbre" section) + a **modulation** oscillator that does through-zero FM and AM into the principal.
  Through-zero FM keeps pitch stable under deep modulation (unlike classic exponential FM).
- **Reference**: Buchla 259 service docs; Make Noise **DPO** is the canonical modern reimplementation.
  Through-zero / TZFM DSP: V. Lazzarini & J. Timoney, "New Perspectives on Distortion Synthesis for
  Virtual Analog Oscillators," CMJ 34(1), 2010; and TZFM alias-reduction in the same VA literature.
- **CPU**: **A–B** (two oscillators + linear TZFM + folder). 
- **Embedded feasibility**: Good. We already have two `kNumSources` oscillators per Sound and FM
  modulators — a "complex osc" mode = wiring osc2 as linear-TZFM/AM into osc1 then through the folder.
  Largely a routing + folder feature rather than new DSP. Reuses existing infrastructure.

### 2c. Timbre / Bernoulli / random-gate logic (control-domain, mention only)
- **Technique**: Buchla "Source of Uncertainty," Bernoulli gate (Mutable Branches), random
  S&H, fluctuating randomness. Not a sound *source* but the modulation flavor that makes west-coast
  patches feel alive — implement as LFO/random modulators feeding the folder timbre + symmetry.
- **Reference**: Mutable **Marbles**/**Branches** (`eurorack/branches`, `eurorack/marbles`, MIT).
- **CPU**: **A** (control rate). Trivial.

---

## 3. Formant / Vocal — VOSIM, FOF, PAF, Formant Filtering, LPC

### 3a. VOSIM
- **Technique**: VOice SIMulation = a periodic train of N decaying `sin^2` pulses at a high
  "formant" rate, gated at the f0 period. Cheap, characterful vocal/formant tones.
- **Reference**: Kaegi & Tempelaars, "VOSIM — A New Sound Synthesis System," JAES 26(6), 1978.
  Summary in Roads, *Computer Music Tutorial*. musicdsp.org has VOSIM snippets.
- **CPU**: **A**. Table-lookup `sin^2` + two counters.
- **Embedded feasibility**: Excellent; integer counters + small LUT. Very old-school-friendly.

### 3b. FOF (Fonction d'Onde Formantique) — CHANT
- **Technique**: each formant = a granular stream of **enveloped sine grains** (excitation =
  damped sinusoid at formant freq, attack/decay envelope), one stream per formant, summed and
  triggered at f0. The basis of IRCAM CHANT singing synthesis. Equivalent to exciting parallel
  2-pole resonators with an impulse at f0, but the grain view gives independent formant shaping.
- **Reference**: Rodet, Potard, Barrière, "The CHANT Project," CMJ 8(3), 1984. Csound `fof`/`fof2`
  opcodes (and their source) are a clean reference implementation,
  https://csound.com/docs/manual/fof.html (Csound is LGPL).
- **CPU**: **B**. ~5 formants × (grain osc + envelope), grains overlap so a small voice-allocator
  per formant is needed; or use the resonator-impulse equivalent (5 biquads) which is cheaper = **A–B**.
- **Embedded feasibility**: Good via the **resonator/impulse equivalence** (5 band-pass biquads
  pinged each f0 period) — maps directly onto fixed-point biquads. Full grain-overlap FOF is more
  bookkeeping but still feasible mono. Great singing/vowel source.

### 3c. PAF (Phase-Aligned Formant)
- **Technique**: Puckette's efficient single-formant generator: a carrier sinusoid whose index is
  shaped so a movable spectral peak (formant) sits over a harmonic series — phase-aligned so
  formants of multiple PAF generators sum cleanly. Cheaper than FOF for a movable formant.
- **Reference**: Miller Puckette, "Formant-based audio synthesis using nonlinear distortion,"
  JAES 43(1), 1995, https://msp.ucsd.edu/ — Pd `paf~` is the reference (BSD-ish license).
- **CPU**: **A**. A couple of oscillators + a waveshaper per formant.
- **Embedded feasibility**: Excellent. Closed-form, no grain allocator. Good lightweight vowel source.

### 3d. Formant filtering (subtractive vowels)
- **Technique**: drive any rich source (saw, folded osc) through 3–5 **parallel band-pass
  resonators** at vowel formant frequencies (A/E/I/O/U tables), morph between vowel presets.
- **Reference**: classic formant tables (e.g. CSL/Klatt vowel data); musicdsp.org "formant filter."
- **CPU**: **A**. 3–5 biquads.
- **Embedded feasibility**: Trivial — reuses our existing SVF/biquad filter infra. Cheapest path to
  "talkbox/vowel" tones; pairs perfectly with the wavefolder source.

### 3e. Simple LPC speech (Mutable "speech" / SAM / TMS5220)
- **Technique**: LPC = time-varying all-pole lattice filter excited by pulse(voiced)/noise(unvoiced),
  coefficients streamed from pre-analyzed words. The retro "Speak & Spell" robot-voice.
- **Reference**: Mutable **Plaits** "speech" model and **Braids** "WTBL/VOWL/words" wrap the
  open **SAM** (Software Automatic Mouth) and a TMS5220-style LPC10 — see `eurorack/plaits/dsp/speech/`
  (`lpc_speech_synth.cc`, `sam_speech_synth.cc`, MIT). musicdsp / SAM source widely available.
- **CPU**: **B**. 10–12-stage lattice all-pole filter per sample + coefficient interpolation.
- **Embedded feasibility**: Good — Plaits runs this on a Cortex-M4; lattice math is fixed-point
  friendly. Word/phoneme tables cost ROM. A fun, very-on-theme experimental voice. Reuse Plaits code.

---

## 4. Granular / Particle Synthesis
- **Technique**: overlapping short (1–100 ms) windowed grains drawn from a wavetable, live buffer,
  or sample; randomize position, pitch, pan, density, window. "Clouds"-style time/pitch independent.
- **Reference**: Roads, *Microsound* (MIT Press, 2001); Truax "Real-Time Granular Synthesis";
  Mutable **Clouds** (`eurorack/clouds/`, MIT) is the canonical embedded granular reference,
  https://github.com/pichenettes/eurorack ; also the existing `src/deluge/dsp/granular/` path here.
- **CPU**: **C–D**. Cost = grains-in-flight × (interp read + window mul). Clouds ran ~40-grain clouds
  on STM32F4; A9 can do more but SDRAM bandwidth for the audio buffer is the real limit.
- **Embedded feasibility**: Feasible and partly already present. Grain buffer lives in SDRAM;
  use a fixed grain pool + simple Hann LUT window + linear/Hermite interpolation in Q-format.
  Mono/paraphonic engine, time-shared rather than 24-voice. We can extend the existing granular code
  toward a Clouds-like "texture" source with density/texture/position macros on encoders.

---

## 5. Noise & Chaos / Nonlinear Sources
### 5a. Chaotic oscillators
- **Technique**: iterate a low-dimensional chaotic map/ODE and read state as audio: **logistic map**,
  **Lorenz**, **Rössler**, **Chua's circuit**, **Duffing**. Output ranges from pitched-ish to noisy
  depending on parameters; great for drones, FX, percussion transients.
- **Reference**: Slater, "Chaotic Sound Synthesis," CMJ 22(2), 1998; musicdsp.org chaos entries;
  Mutable **Plaits** "noise/particle/dust" + Befaco/Nonlinearcircuits chaos modules. Bilbao,
  *Numerical Sound Synthesis* (Wiley) for stable integration of nonlinear ODEs.
- **CPU**: **A** (maps) to **B** (ODEs with small fixed-step RK). Maps = a few MACs/sample.
- **Embedded feasibility**: Excellent for discrete maps; ODEs need care with fixed-point overflow
  and step size (use Q-format with saturation, small dt, oversample). Cheap, novel, very "experimental."

### 5b. Feedback FM / self-modulating oscillators
- **Technique**: feed an oscillator's (delayed) output back into its own phase — single-operator
  feedback FM produces a continuously brightening saw-like-to-noisy spectrum (the DX7 "feedback"
  parameter). Cross-feedback between two ops → chaotic/metallic.
- **Reference**: Chowning, "The Synthesis of Complex Audio Spectra by Means of Frequency Modulation,"
  JAES 21(7), 1973; DX7 feedback behavior; our own `src/deluge/dsp/dx/` engine already implements
  operator feedback — reuse that math. Tomisawa feedback-FM patent / Yamaha literature.
- **CPU**: **A**. One extra delayed-sample MAC per op. Already in-engine.
- **Embedded feasibility**: Trivial; the DX engine proves it. Exposing 1-op feedback FM as a primitive
  oscillator mode is nearly free and very useful for gritty/aggressive Virus-style tones.

### 5c. Filtered / colored noise & "dust"
- **Technique**: white noise → resonant SVF (existing filters) for colored/pitched noise; Poisson
  impulse trains ("dust") for particle textures; Karplus-noise hybrids for breath.
- **Reference**: musicdsp.org noise; Plaits noise model. **CPU A**, trivially feasible — reuses
  existing noise gen + filters.

---

## 6. Scanned Synthesis (Verplank / Mathews / Shaw)
- **Technique**: simulate a slow **dynamic system** — a closed string of N masses connected by
  springs with damping — updated at a *sub-audio* "haptic" rate (e.g. a few hundred Hz). A separate
  **scanning trajectory** reads the instantaneous shape of the string at audio rate as the waveform.
  The waveform thus *evolves* as the mechanical system oscillates; you can "pluck"/perturb it.
- **Reference**: Verplank, Mathews, Shaw, "Scanned Synthesis," ICMC 2000,
  https://ccrma.stanford.edu/~bilbao/ and Bill Verplank's page; Csound `scanu`/`scans` opcodes
  (LGPL) are the standard implementation, https://csound.com/docs/manual/scanu.html ; Boulanger
  *Csound Book*. Robert Tubb / scanned-synth open implementations on GitHub.
- **CPU**: **B**. Dynamics update is N masses × (a few MACs) but at low rate; the audio-rate part is
  just an indexed read + interpolation of the N-point shape table. N ≈ 64–256 typical.
- **Embedded feasibility**: Good. The mass-spring update at ~250 Hz over 128 masses is cheap; the
  audio read is one table lookup/sample. Fixed-point needs damping to guarantee stability (clamp).
  Distinctive evolving-drone source; pairs well with a control surface (perturb the string via pads).

---

## 7. Comb / Feedback Karplus Drums
- **Technique**: the "drum" half of the original Karplus-Strong paper: instead of a low-pass loop,
  use a **sign-randomizing / blend** filter `y[n] = ±0.5*(x[n] + x[n-1])` (probabilistic sign flip)
  to produce inharmonic, drum-like decays from a noise burst in a comb/delay loop. Tuned comb
  feedback + nonlinear loss → membranes, tuned percussion, 808-ish bodies.
- **Reference**: Karplus & Strong 1983 (the drum extension); Sullivan, "Extending the Karplus-Strong
  Algorithm to Synthesize Electric Guitar..." (CMJ, distortion/feedback loops); STK `Drummer`,
  banded-WG bowls; J.O. Smith PASP comb-filter chapter, https://ccrma.stanford.edu/~jos/pasp/ .
- **CPU**: **A**. Same cost as KS — one delay line + one 2-tap loop filter + an RNG sign flip.
- **Embedded feasibility**: Excellent and cheap. Combine a noise-excited comb loop with the
  wavefolder (§2a) and modal bank (§1d) for a full west-coast percussion palette. Strong candidate
  for an inexpensive, characterful drum/percussion source running many voices.

---

## Cross-Cutting Embedded Notes (Cortex-A9, Q1.31)
- **Delay lines** (KS, waveguides, combs, scanned) are the dominant memory consumers; put long
  buffers in SDRAM, keep loop filter state + short grain pools in internal RAM for cache locality.
- **Nonlinearities** (folder, reed/bow junction, chaos): prefer **polynomial + ADAA (1st order)**
  over oversampling where possible; reserve 2x oversampling for the sin-based folder. Carry extra
  integer headroom (Q-format saturation) — folders and feedback FM exceed unity easily.
- **Fixed-point stability**: every feedback loop (waveguide, modal, scanned, chaos ODE) needs a
  guaranteed-passive loop filter / clamped damping in Q1.31; floating coefficient designs from
  papers must be requantized and verified for `|gain| < 1` under worst-case state.
- **Best ROI ranking for this plan**:
  1. **Wavefolder + complex-osc routing** (§2) — cheap, huge timbral payoff, reuses 2 sources.
  2. **Modal resonator (Rings/Elements port)** (§1d) — flagship physical model, MIT code to lift.
  3. **Karplus-Strong + comb drums** (§1a, §7) — near-free strings & percussion.
  4. **Formant filter + PAF/VOSIM** (§3) — cheap vocal character, reuses filters.
  5. **Feedback FM / chaos** (§5) — almost free given the DX engine; aggressive/experimental tones.
  6. **Waveguide reeds/strings, scanned, granular textures** (§1b, §6, §4) — higher cost, mono/few-voice
     showcase sources.

### Directly portable open-source (license) references
- **Mutable Instruments `eurorack`** — Rings, Elements, Plaits (speech/noise/chaos), Clouds, Marbles
  — **MIT** — https://github.com/pichenettes/eurorack (Cortex-M4 fixed/float; closest to our target).
- **STK (Synthesis ToolKit)** — KS, waveguides, banded WG, FM — **permissive MIT-style** —
  https://github.com/thestk/stk .
- **Csound** opcodes — `fof/fof2`, `scanu/scans`, granular — **LGPL** (study, not lift) —
  https://csound.com/docs .
- **Pd** `paf~` — Puckette PAF — BSD-ish — https://msp.ucsd.edu/ .
- **Julius O. Smith CCRMA online books** — PASP (https://ccrma.stanford.edu/~jos/pasp/) and the
  rest of https://ccrma.stanford.edu/~jos/ — the authoritative, free theory backbone for §1.
- **DAFx proceedings** (free) — Esqueda/Välimäki/Parker antialiasing & ADAA papers for §2 —
  http://www.dafx.de / per-year proceedings sites.
