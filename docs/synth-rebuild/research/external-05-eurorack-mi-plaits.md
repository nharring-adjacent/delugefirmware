# External Research 05 — Eurorack / Mutable Instruments (Plaits, Braids, Rings, Clouds, Tides, Warps, Elements)

**Scope:** Open-source eurorack sound sources we can *directly reference in code*. The Mutable Instruments (MI) "eurorack" repo is the single best DSP reference for this rebuild: MIT-licensed, idiomatic modern C++, written for ARM Cortex-M4F, with each synthesis model cleanly separated into its own translation unit. This brief catalogs every synthesis model, how it is implemented, and maps each to a candidate slot in our sound-source library.

**Primary repo:** https://github.com/pichenettes/eurorack
**License:** MIT (file `LICENSE`, headers `// Copyright 2014..2018 Emilie Gillet ... MIT License`). Permissive — we may vendor, port, and ship with attribution. *Note: many tables/wavetables are baked from MI's `resources.py` Python generators (also in-repo); we can regenerate or reuse the `.cc` resource blobs.*
**Maintained C++/CMake fork worth referencing for portability:** https://github.com/VCVRack/eurorack (VCV's port compiles MI DSP off-device, on plain C++; shows how to decouple from STM32 HAL). Also the Daisy/`pichenettes` STM32 build system in `stmlib/`.

Audio rate in MI is typically 48 kHz (Plaits/Rings) / 32 kHz (Braids); we run 44.1 kHz — resampling of internal tables is trivial since most engines are pitch-driven (phase increments), not sample-playback.

---

## Why MI is the ideal reference for the RZ/A1L

| Concern | MI reality | Porting note for RZ/A1L (Cortex-A9 @ ~400 MHz) |
|---|---|---|
| Math format | Mostly `float` (Cortex-M4F has single-precision FPU); some fixed-point (`stmlib/dsp/dsp.h`, Q formats). | A9 (NEON + VFPv3) has a **faster** FPU than M4F. Float ports run *easier* here, not harder. Our engine is Q1.31 fixed; we either (a) keep MI float internally and convert at the block boundary to Q1.31, or (b) port hot loops to fixed. Recommend (a) first — correctness — then optimize. |
| Block size | 12–24 sample blocks (Plaits `kBlockSize` small for low latency). | We render ≤128-sample blocks. Larger blocks = *cheaper* per-sample overhead. Just change the block constant; engines are block-agnostic. |
| Memory | STM32F4: ~192 KB RAM + flash for tables. | We have 1 MB internal + 64 MB SDRAM. Wavetables/LPC tables/reverb buffers fit trivially in SDRAM. |
| Dependencies | `stmlib` (oscillator helpers, `ParameterInterpolator`, `OnePole`, `Svf`, `units`, random). No RTOS, no STL containers in hot paths. | `stmlib/dsp/*` is portable C++; vendor it wholesale. Strip STM32 HAL (`stm_audio_bootloader`, `system/`) — we only want `stmlib/dsp`, `stmlib/utils`, and the per-module `dsp/` dirs. |
| Interface | Each engine implements a tiny vtable: `Init(BufferAllocator*)`, `Render(const Parameters&, float* out, float* aux, size_t, bool*)`. | This maps cleanly onto a `SoundSource` interface in our pool. The `aux` (2nd output) gives us a free second timbre/variant per engine. |

---

## PLAITS — `plaits/dsp/engine/` (the headline catalog)

Plaits is a "macro-oscillator": one knob (`harmonics`/`timbre`/`morph`) sweeps a whole synthesis family. Every model derives from `plaits::Engine` and is selected by `EngineMetadata`. Two control structs: `EngineParameters` (note, harmonics, timbre, morph, accent, trigger) and outputs `out` (main) + `aux` (alt). Source: `plaits/dsp/engine/*.h/.cc` and `plaits/dsp/voice.cc` (the dispatcher). Plaits 1.2 added a *second bank* of 8 more engines (`plaits/dsp/engine2/`).

### Bank 1 — pitched (the "green" models)

1. **Virtual Analog VA** — `virtual_analog_engine.cc`. Two `VariableShapeOscillator` (saw↔square with PWM + sync), detuned, summed; `aux` is a sub/second-detune. Classic dual-osc analog. → **slot: VA dual-osc** (our existing Sound osc pair already covers basics; use MI's `VariableShapeOscillator` for bandlimited sync/PWM).
2. **Waveshaping** — `waveshaping_engine.cc`. Asymmetric triangle → variable wavefolder (`Wavefolder`) + waveshaper LUT. → **slot: Waveshaper/Wavefolder osc** (West-Coast adjacent; pairs with brief 06).
3. **2-Op FM** — `fm_engine.cc`. Two `Oscillator`s, one modulates the other; feedback path; ratio from `harmonics`. Simpler than our DX7 6-op but great as a *macro* FM. → **slot: 2-op FM macro** (distinct from full DX engine in `dsp/dx/`).
4. **Granular formant / "Grain"** — `grain_engine.cc`. Two formant generators (`FormantOscillator`/`GrainOscillator`) — windowed sine-bursts at formant freqs → vowel/buzz. → **slot: Formant/grain osc**.
5. **Harmonic / additive** — `additive_engine.cc`. Bank of ~24 partials (`HarmonicOscillator<24>`), amplitude profiles morph drawbar→string-machine→comb. → **slot: Additive (drawbar) osc**.
6. **Wavetable** — `wavetable_engine.cc`. Scans a 2-D bank (`wavetable/`) with `WavetableOscillator`, bandlimited via differentiated tables. → **slot: Wavetable osc** (complements Microwave/PPG brief 05a and our PD work).
7. **Chord** — `chord_engine.cc`. 4-voice paraphonic; `ChordBank` selects intervals; each voice a `VariableShapeOscillator`. `aux` = root only. → **slot: Chord/paraphonic osc** (strong performance feature on a synth with one display).
8. **Speech / vowel / LPC** — `speech_engine.cc`. Three sub-models: `LPCSpeechSynth` (formant + LPC frames), SAM-style word banks, and naive formant. Tables in `speech/` (`word_banks`, `lpc_*`). → **slot: Speech/vowel osc** (vocal textures; great for "say a note name" gimmicks on 7-seg unit).
9. **Granular cloud / "Swarm"** — `swarm_engine.cc`. A *swarm* of ~8 enveloped grains (`GrainEnvelope`, `VariableSawOscillator`) spread in pitch — the "supersaw on steroids" granular cloud. → **slot: Swarm/granular-cloud osc** (ties to our recent SuperSaw/HyperSaw work).
10. **Filtered noise** — `noise_engine.cc`. White noise → resonant `Svf` band; `timbre`=cutoff, `morph`=Q. → **slot: Filtered-noise source**.
11. **Particle / dust** — `particle_engine.cc`. Random impulse cloud (`Particle` array) → resonant filters; density = `timbre`. Dust/clicky textures. → **slot: Particle/dust source**.
12. **Inharmonic string** — `string_engine.cc`. Karplus-Strong / waveguide (`String`, `StringVoice`) with dispersion + inharmonicity. Excited by short noise burst. → **slot: Plucked string (KS/waveguide)**.
13. **Modal resonator** — `modal_engine.cc`. Bank of damped resonators (`Resonator`, `ModalVoice`) struck by an exciter — bell/mallet/membrane. Shares code with Rings/Elements. → **slot: Modal/struck source**.
14. **Analog bass drum** — `bass_drum_engine.cc`. `AnalogBassDrum` + `SyntheticBassDrum` (TR-808/909-style decaying sine + click). → **slot: BD voice** (even on a no-groovebox synth, a tuned kick = sub-bass instrument).
15. **Analog snare** — `snare_drum_engine.cc`. `AnalogSnareDrum` + `SyntheticSnareDrum` (tone + noise). → **slot: Snare voice**.
16. **Analog hi-hat** — `hi_hat_engine.cc`. `AnalogHighHat` (6-square ring-mod metallic) + `SyntheticHighHat`. → **slot: Hat / metallic-noise voice**.

### Bank 2 (Plaits 1.2) — `plaits/dsp/engine2/`

17. **Virtual analog VCF** — `virtual_analog_vcf_engine.cc`. VA osc + built-in resonant filter model (Sallen-Key/ladder flavor). → **slot: VA+VCF macro**.
18. **Phase distortion** — `phase_distortion_engine.cc`. Casio CZ-style phase-distortion + resonant "sync-window" sounds. → **slot: Phase-distortion osc** (overlaps our existing PD work — compare implementations).
19. **6-op FM** — `six_op_engine.cc` (uses `fm/` core, a DX7-compatible algorithm/operator set!). Loads DX7 patch banks. → **DIRECT OVERLAP with `src/deluge/dsp/dx/`** — both are DX7 lineages, but **note the license divergence**: our existing in-tree DX engine (`src/deluge/dsp/dx/dx7note.cpp`, `EngineMkI.cpp`, `fm_core.cpp`, `env.cpp`) is the Pascal Gauthier / Google `music-synthesizer-for-android` (msfa) lineage under **Apache-2.0** (verified in-file headers), *not* MIT. MI's `plaits/dsp/fm/` 6-op core is a clean-room MIT reimplementation. We can keep our Apache DX engine *and* reference MI's MIT version; both are GPL-compatible. Worth diffing MI's `fm/dx_units.h` / `fm/algorithms.h` vs our `EngineMkI`/`fm_core` to pick the cleaner core (ours already has a hand-written NEON kernel, `dx/neon_fm_kernel.s` — a real A9 perf asset MI lacks).
20. **Wave terrain** — `wave_terrain_engine.cc`. 2-D terrain traversed by an orbit → terrain-synthesis. → **slot: Wave-terrain osc** (novel, experimental — fits "experimental architectures" goal).
21. **String machine** — `string_machine_engine.cc`. Paraphonic ensemble/chorused saw organ (Solina/ARP-string). → **slot: String-machine/ensemble osc**.
22. **Chiptune** — `chiptune_engine.cc`. NES-style pulse + arpeggiated chord + LFSR noise. → **slot: Chiptune osc** (great for RGB-pad "tracker" performance vibe).
23. **(Bank-2 noise/particle variants)** — additional inharmonic/granular variants round out the 24-model total.

> **Mapping takeaway:** Plaits alone supplies ~20 distinct macro-oscillator slots for our library. The cleanest integration is a single `PlaitsEngine` adapter exposing `Engine* engine_` selectable by enum, fed by our `Sound` mod-matrix (route `timbre`/`morph`/`harmonics` to patch destinations).

---

## BRAIDS — `braids/` (Plaits' predecessor; fixed-point, 32 kHz)

`braids::MacroOscillator` (`macro_oscillator.h/.cc`) + `braids::DigitalOscillator` + `braids::AnalogOscillator`. Selected by `MacroOscillatorShape` enum (~47 shapes). Mostly **fixed-point** (Q15/Q31) — *more directly compatible with our Q1.31 path* than Plaits' float. Models include: `CSAW`, `MORPH`, `SAW_SQUARE`, `SYNC` saws, `TRIPLE_*` (3-osc), `FM`/`FEEDBACK_FM`/`CHAOTIC_FEEDBACK_FM`, `PLUCKED`, `BOWED`, `BLOWN`, `FLUTED`, `STRUCK_BELL`/`STRUCK_DRUM`, `KICK`/`SNARE`/`CYMBAL`, `VOWEL`/`VOWEL_FOF` (speech), `HARMONICS`, `WAVETABLES`/`WAVE_MAP`/`WAVE_LINE`/`WAVE_PARABOLA`, `FILTERED_NOISE`/`TWIN_PEAKS_NOISE`/`CLOCKED_NOISE`/`GRANULAR_CLOUD`/`PARTICLE_NOISE`, `DIGITAL_MODULATION`, `QUESTION_MARK` (bytebeat). Source: `braids/digital_oscillator.cc` (huge, one switch). → Use Braids when we want **fixed-point shapes** with low CPU; it has several models *not* in Plaits (bowed/blown/fluted, twin-peaks noise, bytebeat). Repo path: `pichenettes/eurorack/braids/`.

---

## RINGS — `rings/dsp/` (resonator / physical-model)

A *resonator* (input = exciter audio or internal noise; output = resonated). Classes (verified in `rings/dsp/part.h`): `rings::Part` (top-level, polyphony 1/2/4), `Resonator` (`resonator.h`, modal), `String` (`string.h`, Karplus + waveguide), `FMVoice` (`fm_voice.h`, 2-op FM resonator), `Plucker` (`plucker.h`, exciter), plus `StringSynthPart` (`string_synth_part.cc`, the "Disastrous Peace" easter-egg 4-voice string-synth). The `ResonatorModel` enum has **6** values (verified): `RESONATOR_MODEL_MODAL`, `_SYMPATHETIC_STRING`, `_STRING`, `_FM_VOICE`, `_SYMPATHETIC_STRING_QUANTIZED`, `_STRING_AND_REVERB`:
- **Modal** — bank of biquad resonators with structure/brightness/damping/position (`resonator.cc`).
- **Sympathetic strings** (+ quantized variant) — network of detuned comb/KS strings (sitar-like) (`string.cc`).
- **String** (+ string-and-reverb variant) — single KS string with non-linearity/dispersion/inharmonicity.
- **FM voice** — `fm_voice.cc`, a 2-op FM "resonator" voice.
→ **slot: Resonator/physical-model bank** — pairs naturally as a *post* on any of our oscillators (excite the resonator with an osc/noise burst). This is the most "Virus/Iridium-killer" feature: turn the filter section into a tuned modal/string resonator. Repo: `pichenettes/eurorack/rings/`.

## ELEMENTS — `elements/dsp/` (modal physical modeling, exciter+resonator)

The deepest physical model. Files (verified): `part.cc`, `voice.cc`, `exciter.cc` (bow / blow / strike, each with noise + filtered shaping), `resonator.cc` (64-mode modal bank with geometry/brightness/damping/position), `string.cc` (KS string mode), `tube.cc` (waveguide), `multistage_envelope.cc`, and `ominous_voice.cc` (the "Ominous voice" easter-egg). `fx/` holds the reverb/space. → **slot: Full physical-modeling instrument** (bowed/blown/struck "real instrument" macro). Heavier CPU (64 modes) but trivial on A9. Repo: `pichenettes/eurorack/elements/`. *Note: Elements/Rings/Plaits-modal all ship a `resonator.cc` — port the modal math once, reuse across all three.*

## TIDES — `tides2/` (slope / wavetable function generator)

`tides2::PolySlopeGenerator` — a bank of related ramp/slope generators producing LFO *or* audio-rate waveforms with slope/shape/smoothness/shift; also acts as a 4-tap wavetable-ish waveshaper and a 2-op-ish ratio bank. `RampExtractor` (clock→ramp), `RampShaper`. → **slot: dual-purpose LFO/osc "function generator"** — feeds our mod matrix as a complex envelope/LFO AND can run at audio rate as an oscillator. Repo: `pichenettes/eurorack/tides2/`. (Original `tides/` is the v1 fixed-point version.)

## WARPS — `warps/dsp/` (cross-modulation / wavefolder / vocoder)

A 2-input *modulator*: `warps::Modulator` with `ModulationAlgorithm`: ring-mod/cross-fade, **digital wavefolder**, comparator/XOR, **vocoder** (`vocoder.cc`, channel-bank), frequency-shifter (`frequency_shifter.cc` via Hilbert), and an internal sine oscillator (so it self-oscillates as a carrier). → **slot: Wave-shaping/cross-mod FX *and* a vocoder block** between our two oscillators (Warps was *designed* to live between two sources — exactly our 2-osc Sound). Repo: `pichenettes/eurorack/warps/`.

## CLOUDS — `clouds/dsp/` (granular texture processor)

Real-time granular: `clouds::GranularProcessor` → `GrainProcessor`/`Granular` engine (`pvoc/` adds a spectral/phase-vocoder mode + a looping-delay mode + WSOLA pitch-shift). Audio buffer in SDRAM (we have 64 MB — luxurious). Knobs: position/size/pitch/density/texture + blend (feedback/reverb/stereo/dry-wet). → **slot: Granular FX / sampler-grain source** — even on a "no groovebox" synth, granular *resynthesis* of a held buffer is a sound-source. The `reverb.cc` here (and in Rings/Elements) is also a reusable high-quality reverb. Repo: `pichenettes/eurorack/clouds/`.

---

## Reusable shared building blocks (port these first)

From `stmlib/dsp/` (vendor wholesale, MIT): `ParameterInterpolator` (per-block param smoothing — essential to avoid zipper noise at our 128-block size), `OnePole`/`Svf`/`filter.h` (state-variable + ladder approximations), `units.h` (`SemitonesToRatio`, `NoteToFrequency`), `polyblep.h` (bandlimited saw/square — directly upgrades our basic VA), `rsqrt`/`fast_*` math, `Random`/`hysteresis_quantizer`. From per-module dsps: `Resonator` (Rings/Elements/Plaits-modal), `reverb.cc` (Clouds/Rings/Elements), `fm/dx_units.h` (Plaits 6-op — compare to our `dsp/dx/`).

---

## Concrete integration plan (mapping to our library)

1. **Vendor** `stmlib/dsp` + `stmlib/utils` under e.g. `src/deluge/dsp/mi/stmlib/` with original MIT headers + a `THIRD_PARTY` note. Strip all STM32 HAL.
2. **Adapter layer**: one `MISoundSource` base wrapping MI's `Render(params, out, aux, n, &done)`; convert MI `float[-1,1]` → our Q1.31 at the block boundary (NEON `vcvt`). Feed our 128-sample blocks (set MI `kBlockSize`/loop accordingly).
3. **Phase 1 ports (highest value, lowest risk):** Plaits VA, Waveshaping, Wavetable, Chord, Swarm, Speech, Modal, String; Rings resonator; Warps wavefolder+vocoder. These give the biggest "Virus/Iridium" feature jump.
4. **Phase 2:** Elements (full physical model), Clouds (granular), Tides (function-gen LFO/osc), Plaits 6-op (reconcile with `dsp/dx/`), Braids fixed-point shapes (bowed/blown/bytebeat) for CPU-cheap variety.
5. **Mod-matrix wiring:** expose each engine's `harmonics/timbre/morph` (+ `accent/trigger`) as patch *destinations* so our existing Patcher/LFO/env infrastructure animates them. The 2nd output (`aux`) → second voice path / stereo / sub.
6. **7-seg + RGB UX:** model selection on the pad grid with per-family colour (green=pitched, red=percussion/noise, blue=physical/resonant, amber=granular), intensity = morph, blink = trigger/accent — turning the opaque "which engine am I on" problem (normally an OLED concern) into a colour-coded pad map perfectly suited to this user's display.

---

## Existing in-tree precedent (we have already done this once)

We have *already* vendored a third-party fixed-format synth engine into this repo: the DX7 engine in `src/deluge/dsp/dx/` (Apache-2.0 msfa core + Synthstrom GPL glue in `dx/engine.cpp`, plus our own `dx/neon_fm_kernel.s`). This is the exact pattern to follow for MI: vendor third-party DSP under its own license header, wrap it in GPL Deluge glue, and add a NEON fast path where it pays off. The MI port should live alongside it, e.g. `src/deluge/dsp/mi/`.

## Licensing / attribution summary

All MI module DSP is **MIT** (some resource-generator Python is also MIT). We may vendor, modify, and ship in our (GPLv3) firmware with the MIT copyright/permission notice retained per file — MIT→GPL is one-directional and clean (no contamination). Keep MI headers intact; add a `THIRD_PARTY.md`/`docs` entry crediting Emilie Gillet / Mutable Instruments and the VCVRack port (also MIT) if we lift their portability shims. Contrast with our in-tree DX engine which is **Apache-2.0** (Gauthier/Google) — also GPLv3-compatible, but a different notice; don't conflate the two when writing headers.

**Key URLs**
- Eurorack DSP (all modules): https://github.com/pichenettes/eurorack
- Portable C++ fork (compiles off-device): https://github.com/VCVRack/eurorack
- Plaits engines: `pichenettes/eurorack/tree/master/plaits/dsp/engine` and `.../engine2`
- Rings: `.../rings/dsp` · Elements: `.../elements/dsp` · Clouds: `.../clouds/dsp` · Tides: `.../tides2` · Warps: `.../warps/dsp` · Braids: `.../braids`
- License: https://github.com/pichenettes/eurorack/blob/master/LICENSE (MIT)
