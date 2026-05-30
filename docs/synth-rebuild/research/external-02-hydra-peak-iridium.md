# External Research 02 — Hydrasynth / Peak·Summit / Iridium·Quantum

Architecture ideas worth **borrowing** for the Deluge performance-synth rebuild. Three modern
digital/hybrid synths, each strong in a different dimension: **Hydrasynth** = mutators + huge mod
matrix + macros; **Peak/Summit** = clean antialiased NCO oscillators + analog filter/distortion +
"Animate" performance; **Iridium/Quantum** = multiple distinct oscillator *models* + dual
analog/digital filters + touch performance UI.

Sources (inline):
- ASM Hydrasynth: <https://www.ashunsoundmachines.com/hydrasynth>, Hydrasynth Wiki mod-matrix page
  <https://hydrasynth.wiki/wiki/mod-matrix>, MusicRadar review <https://www.musicradar.com/reviews/asm-hydrasynth>
- Novation Peak/Summit: SOS review <https://www.soundonsound.com/reviews/novation-summit-peak>,
  Novation product pages <https://novationmusic.com/synths/peak> · <https://novationmusic.com/synths/summit>
- Waldorf Iridium/Quantum: SOS review <https://www.soundonsound.com/reviews/waldorf-iridium>,
  MusicRadar oscillator-modes explainer <https://www.musicradar.com/news/waldorf-quantum-iridium-oscillator-modes>,
  Waldorf product page <https://waldorfmusic.com/iridium-en/>
- Open-source reference code (see §4): rs2000 **HydrasynthEditor** (GPL-3.0)
  <https://github.com/rs2000/HydrasynthEditor>

---

## 1. ASM HYDRASYNTH — mutators, scanning, and a flat 32-route matrix

**Voice architecture.** 3 oscillators. OSC1/OSC2 are **WaveScan** oscillators: you assign up to
**8 single-cycle waves** into a scan list and a single `WavScan` parameter morphs/crossfades across
them — a *user-built wavetable per patch* rather than a fixed factory table. OSC3 is a simpler
classic-waveform oscillator. Library is ~219 single-cycle waves.

**Mutators — the headline idea.** Each voice has **4 Mutator slots** (cascadable — they can feed
one another and act as signal sources for each other, giving complex serial graphs). Each slot
picks one of **8 mutator modes**, and the modes blend continuously with the dry oscillator (so a
mutator is closer to a *mutable effect* than a fixed sync/FM):
- **FM-Lin** — linear FM; modulator is selectable (any osc / ring-mod / noise), with a dedicated
  **feedback control 0–150 %** for metallic DX-style feedback algorithms.
- **Wavestack** — spawns **5 detuned copies** of the incoming wave (supersaw/unison *inside the
  oscillator*, before global unison), works on any wave (scanned or single).
- **Osc Sync (Hard Sync)** — classic hard sync with a tunable internal sync ratio.
- **PW / PW-Squeeze / PW-ASM** — **three distinct pulse-width** flavours (Squeeze = smoother width mod).
- **Harmonic** — emphasises/sweeps a chosen harmonic (a cheap formant/comb-ish move).
- **PhazDiff / Phase Distortion (Casio-style)** — reshapes the read-phase of the wave.
(8 modes total per the manual; M1·M2 conventionally feed OSC1, M3·M4 feed OSC2.)
Source: Perfect Circuit deep-dive <https://www.perfectcircuit.com/signal/asm-hydrasynth-in-depth>,
Hydrasynth Owner's Manual (ManualsLib).

**Borrow:** the *two-stage waveshaper chain per oscillator with selectable mode* is a clean,
bounded abstraction. It gives huge timbral range from a tiny single-cycle wave store and maps
beautifully onto the Deluge's existing single-cycle/wavetable read path. Wavestack is essentially
"supersaw as an osc modifier" — we already shipped Super/Hyper-saw, so generalise it into a
reusable mutator stage. Each mutator exposes exactly **one "depth" + one "mode-param"** → trivial
to hang on two encoders.

**Mod matrix (the deepest part).** A **flat list of 32 user-definable routes** drawing on
**35 modulation sources** and **191 modulation destinations** (per ASM spec — nearly everything in
the engine, incl. FX and arpeggiator, is a destination). Each route is `source → destination(depth)`,
and **mod-matrix slots are themselves valid destinations** (modulate the depth of another route).
Sources include 5 ENVs, 5 LFOs, velocity, poly-aftertouch, ribbon, the 8 macros, key-track and
random. Manual (ManualsLib p.73–74); spec <https://www.asmhydrasynth.com/hydrasynth-specifications.html>.

**Borrow:** the **flat scrollable route list with a near-total destination set** (FX and arp
included) plus **mod-slots-as-destinations** is the model to copy. On a 7-seg/encoder unit a flat
list of `source → dest → depth` rows is far easier to browse than per-destination patch-cable
hunting. Make our Patcher allow **mod-of-mod** (LFO→LFO-rate, ENV→LFO-depth, route→route-depth),
not just mod→param, and make *every* engine param (incl. FX/arp) a legal destination.

**Modulators & performance.** 5 ENVs (DAHDSR, freely assignable — only ENV1/ENV2 are pre-wired to
amp/filter), 5 LFOs (multi-wave + **draw-your-own step LFO**, sync, one-shot/loop, phase, smoothing),
**8 Macros** (each macro is just a mod source with up to its own fan-out), a **ribbon** (absolute or
relative, with hold), and **poly-aftertouch**. The macro+ribbon+poly-AT trio is the expressive core.

**Borrow for our 7-seg + RGB-pad unit:** Macros are the killer UX — assign 8 macros, then perform
the whole patch from 8 encoders. On the Deluge the **8×16 pad grid columns can be the 8 macros**
(colour = which macro, intensity = current value, blink = at-limit), and the gold encoders dial them.
Ribbon → a swipe across a pad row. Step-LFO "draw your own" maps directly to drawing on the pad grid.

---

## 2. NOVATION PEAK / SUMMIT — clean NCO oscillators, analog back-end, "Animate"

**Oxford Oscillators (NCO/FPGA).** 3 oscillators per voice, implemented as **numerically-controlled
oscillators on an FPGA**, explicitly engineered to be **antialiased** across the range (Chris Huggett
lineage). Continuously-variable core waveshape (morph sine→tri→saw→square with variable PW) **plus
60+ wavetables**. Per-osc detune/sync, plus **FM between oscillators** (osc→osc with numeric ratio).
SOS review: <https://www.soundonsound.com/reviews/novation-summit-peak>.

**Borrow:** the *quality bar* — antialiased oscillators with a **single continuous "shape" macro**
that sweeps through the classic waveforms is a better hands-on control than discrete waveform select.
The Deluge already does BLEP/wavetable AA; the lesson is **expose one continuous shape knob** per osc
and let the 4 classic waves be points on it, modulatable.

**Hybrid signal path.** Digital oscillators → **real analog OTA multimode filter** (12/24 dB,
LP/BP/HP, self-oscillating) → **analog distortion** (pre/post-filter, multiple types) → analog VCA.
We can't ship analog hardware, but the **topology** matters: *distortion as a first-class stage with
pre/post-filter placement*, and **per-voice distortion** (not just a global FX). The Deluge has
saturation/distortion but it's not foregrounded as a routable voice stage — make it one.

**Animate (performance modulation) — the borrow.** Peak/Summit have dedicated **Animate buttons**:
press-and-hold momentary (and latch) buttons that trigger **assigned mod-matrix routes live** —
think "macro you stomp on" for instant motion/glitch without re-patching. Two assignable Animate
slots, each can drive matrix destinations while held. Also a **16-slot mod matrix** with multiple
sources/destinations, plus an **arpeggiator** and rich FX (reverb/delay/chorus, all per-patch).

**Borrow for our unit:** map **Animate to two RGB pads** (lit = armed, bright pulse = active while
held). This is the cheapest possible "performance gesture" feature and fits a button-grid instrument
perfectly. Each Animate pad = a momentary mod source the Patcher can route anywhere. Combine with
Hydrasynth-style macros: macros = sustained control, Animate pads = momentary/gestural control.

---

## 3. WALDORF IRIDIUM / QUANTUM — multiple oscillator *models*, dual filters, touch UI

The standout architectural idea: **each of the 3 oscillators can independently be any of several
distinct synthesis engines**, freely mixed in one voice. Per-osc model choice is the core of our
"as many sound-source architectures as possible" goal. MusicRadar:
<https://www.musicradar.com/news/waldorf-quantum-iridium-oscillator-modes>.

The models:
1. **Wavetable** — Waldorf-lineage wavetable scan (PPG/Microwave tables); `Wave Position` morphs the
   table, modulatable. Also **WaveTravel / interpolation** and **brilliance/spectral** tweaks.
2. **Waveform (Virtual Analog)** — clean VA saw/pulse/tri with variable PW; subtractive bread-and-butter.
3. **Particle (Granular + Sampler)** — granular engine over a loaded sample: grain size, position,
   spray/density, pitch — clouds and textures. (Quantum adds full sample playback / **Sampler**.)
4. **Resonator** — physical-modelling / **Karplus-Strong** style: excite (noise/sample) → tuned
   resonator/comb network; plucked, struck, bowed, bell tones. The Deluge already has KS in `dsp/`,
   so this is a natural model to surface.
5. **Kernels** — **6 sub-oscillators ("kernels") per oscillator**, each a sine or wavetable, that can
   **FM/ring-mod/cross-modulate each other** with per-kernel pitch/level/mod — a *mini modular FM/
   additive engine inside one oscillator slot*. This is the most ambitious idea and the most "DX-like".

**Dual filters.** Two filters per voice, **routable parallel or serial**, mixing a **digital
multimode** filter and an **analog-modelled** filter (incl. classic Waldorf LP/comb and Nave-style).
SOS: <https://www.soundonsound.com/reviews/waldorf-iridium>. The Deluge already has Moog 12/24,
SVF, HP-ladder with serial/parallel routing — so we are *already aligned* with this topology; the
borrow is **per-filter model selection from a larger menu** (add comb/formant) and keeping the
parallel/serial mix as a front-panel control.

**Mod matrix & performance.** Large free mod matrix (40 slots on Quantum), comprehensive sources,
and a **performance UI** built around the touchscreen + assignable **macros / "Comfort" controls**
and the keyboard's poly-AT. The Iridium core idea for *us*: **the front panel reconfigures to the
selected oscillator model** (a wavetable osc shows table/position; a granular osc shows grain
controls). On a 7-seg unit this becomes "the encoders' meanings change with the chosen model."

**Borrow:** the **per-oscillator pluggable-model architecture** is the single most important idea
for the rebuild. It lets every classic/eurorack/experimental source we want (wavetable, VA, FM/
kernels, granular, Karplus, sampler, additive, phase-distortion, etc.) live behind **one uniform
"oscillator slot" interface** with a model selector + a small set of model-specific params. That maps
cleanly onto the Deluge's existing `kNumSources=2` Sound model — generalise a Source into a
*model-tagged* source.

---

## 4. Reusable open-source code & licensing

- **rs2000/HydrasynthEditor** — GPL-3.0 <https://github.com/rs2000/HydrasynthEditor>. Not DSP, but a
  documented reference for the **Hydrasynth SysEx/parameter map**: exact mutator modes, mod-matrix
  source/destination enumerations, LFO/ENV params. Useful as a *spec crib sheet* for naming and
  parameter ranges. GPL-3.0 = read for reference / clean-room our enums; do not copy verbatim into
  GPLv3-incompatible parts of the firmware.
- Waldorf/Novation are closed; borrow concepts only. For the actual DSP of each model, our other
  research briefs cover open implementations (Mutable Instruments / Surge / Vital wavetables, etc.).

---

## 5. Concrete adopt-list for the Deluge rebuild (synthesis of all three)

1. **Pluggable per-oscillator MODEL** (Iridium): one `Source` interface, a model enum
   (VA, Wavetable, FM/Kernels, Granular, Karplus/Resonator, PhaseDistortion, Sampler…), small
   per-model param set. Front-panel/encoder meanings switch with model.
2. **Two-stage MUTATOR chain per scanning oscillator** (Hydrasynth): selectable mode
   (FM-Lin, Wavestack, Sync, PW-variants, Harmonic, PhazDiff), each = 1 depth + 1 mode-param.
   Generalise our existing supersaw into a Wavestack mutator.
3. **Per-patch WaveScan list** (Hydrasynth): assign up to 8 single-cycle waves, one `Scan` macro
   morphs them — a patch-defined wavetable; `Scan` is modulatable.
4. **Flat scrollable mod matrix, ~32 rows** (Hydrasynth): `source → dest → depth`; near-total
   destination set incl. FX/arp; **allow modulators and mod-slots themselves as destinations**
   (mod-of-mod). 35 sources / ~191 dests is the reference ceiling.
5. **8 MACROS as the performance surface** (Hydrasynth): each macro = mod source w/ fan-out; map to
   8 pad-grid columns (colour=which, intensity=value, blink=at-limit) + gold encoders.
6. **ANIMATE momentary gesture pads** (Peak/Summit): 2+ RGB pads = momentary mod sources held live;
   armed=lit, active=bright pulse.
7. **Distortion as a first-class, routable, pre/post-filter VOICE stage** (Peak/Summit), not just FX.
8. **Continuous "SHAPE" control per VA osc** (Peak/Summit): one knob sweeps sine→tri→saw→square+PW,
   antialiased, fully modulatable.
9. **Dual filters, parallel/serial, with expanded per-filter MODEL menu** (Iridium): keep our
   existing routing, add comb/formant models to the selector.
10. **Step/draw LFO on the pad grid** (Hydrasynth step-LFO): draw an LFO shape across a pad row.

### RGB-pad / 7-seg UX mapping cheat-sheet
- 8 grid **columns = 8 macros**; row blocks for ENVs/LFOs (animate intensity = level).
- **Animate pads** in a fixed corner = momentary gestures.
- **Model selector** = a colour-coded row; selecting a model recolours the relevant encoder LEDs.
- **Mod-matrix browse** = source picked by pad colour, its destinations shown as a lit sub-row.
- 7-seg shows the *value/param-name* the active encoder is editing; pads carry the spatial/state info.

---

## 6. Open questions / risks for the plan
- **CPU budget**: Kernels (6 sub-osc FM) × 3 osc × 24 voices is heavy on a 400 MHz Cortex-A9 —
  likely cap kernels count or reduce voices in that mode (Iridium itself is FPGA-assisted/16-voice).
- **Mod-matrix size vs RAM/CPU**: 32×5 fan-out per voice is a lot of per-block multiply-adds; profile
  against the existing Patcher cost before committing to 160 patch points.
- **UI legibility on 7-seg**: macros/Animate lean hard on the RGB grid because the display can't show
  names; we must design a colour/blink vocabulary (covered above) and document it once, globally.
- **Granular/Sampler** need sample RAM management (64 MB SDRAM) — sequencer/sampler subsystems we are
  *removing* may already own that infrastructure; verify before deleting groovebox sampling code.
