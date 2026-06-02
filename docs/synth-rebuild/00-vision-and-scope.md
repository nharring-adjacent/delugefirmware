# 00 — Vision & Scope

## The one-line vision

> **A Virus-Ti-class, deeply hands-on performance synthesizer built on the Deluge engine — with the
> widest sound-source palette of any hardware synth, and a pad-grid UX that makes a 4-digit display
> feel like a full control surface.**

We are *not* building a groovebox with a good synth in it. We are building a **synthesizer** that
happens to run on Deluge hardware. The sequencer, song mode, arranger, kits, and audio tracks are
**removed** (see [`07-groovebox-removal-and-repurposing.md`](07-groovebox-removal-and-repurposing.md));
their UI real estate and clock infrastructure are **repurposed** for performance control.

## Product stance

The external product promise is **not** "a Deluge with every synthesis checkbox." It is:

> **A grid-native performance polysynth: one deep patch, all available voices, visible modulation,
> macros/scenes/morphing, a huge source palette, and an open editor surface.**

The **primary differentiator** is playability on the 7-seg Deluge: the RGB grid makes patch state,
modulation, macros, and performance gestures visible in parallel. The **voice palette remains a core
personal goal**, even if it makes the instrument denser than a mass-market product. The design accepts
some discoverability cost because the target user wants maximum voice flexibility and unusual synthesis
options; it still phases that breadth so the instrument becomes playable before it becomes encyclopedic.

The Virus Ti 2 is a useful internal benchmark for voice/mod/filter/FX depth. It is not a promise to
clone the Virus product model. We consciously trade multitimbral workstation breadth and total-integration
polish for **one deeply playable, deeply programmable synth patch** with a broader set of source models.

## Why the Deluge is the right base

The Deluge already ships a real-time fixed-point engine with a **dynamic voice pool**, a **patch-cable
modulation matrix**, **4 envelopes**, **multiple LFOs**, an **FM (DX7-class) engine**, **wavetables**,
**granular**, **sample playback**, a **wavefolder**, and a stack of **filters and FX**. It has an
**8×16 RGB pad grid** and tactile **gold encoders**. That is an extraordinary head start. The gap to
"focused performance synth" is about **depth, breadth of sound sources, and performance UX** — not
foundational DSP.

## Design pillars

1. **Voice & modulation first, features second.** We design the *architecture* (how many sources per
   voice, FM topology, mod-matrix width, envelope/LFO count, macros) and let the feature list fall
   out of it. Polyphony is **not** a fixed target — it **floats with per-voice CPU cost**, exactly as
   the engine already does. (See [`01-platform-constraints.md`](01-platform-constraints.md) §4 and
   [`02-voice-and-modulation-architecture.md`](02-voice-and-modulation-architecture.md).)

2. **The broadest sound-source palette in hardware, biased toward flexibility over simplicity.** The
   marquee feature. We implement as many **classic, vintage, eurorack, and experimental**
   oscillator/sound-source architectures as the chip allows, each grounded in a citable DSP reference.
   Subtractive VA, supersaw, wavetable, vector, phase-distortion, FM/PM, additive, granular,
   **physical modeling** (Karplus-Strong, waveguide, modal/resonator), **West-Coast** (complex osc +
   wavefolding), **formant/vocal** (VOSIM/FOF/LPC), noise/chaos, scanned synthesis, and the **Mutable
   Instruments** model family (open-source, directly referenceable). This is allowed to be a deep
   sound designer's instrument, not only a simplified stage synth. (See
   [`03-sound-source-library.md`](03-sound-source-library.md).)

3. **A performance instrument on a 4-digit display.** The differentiator. We treat the **8×16 RGB
   pads** as the primary control surface: **colour = parameter family, intensity = value, blink =
   actively modulated**, plus dedicated performance layouts (macro pads, mod-matrix pads, scene/snapshot
   morphing, an expressive isomorphic/keyboard layout). The 4 digits show the *number*; the pads show
   the *state of the whole patch at a glance*. (See
   [`05-performance-ux-7seg.md`](05-performance-ux-7seg.md).)

4. **Openly programmable.** A clean **SysEx parameter protocol** and an **OSC** mapping over the same
   parameter address space, plus a documented patch format, so an external editor/librarian (and live
   rigs) can drive every parameter. (See
   [`06-programming-surface-sysex-osc.md`](06-programming-surface-sysex-osc.md).)

5. **Borrow shamelessly, credit precisely.** Every borrowed idea and every DSP algorithm points at a
   named source (Virus/Hydrasynth/Peak/Iridium for architecture; papers/repos for DSP). Where we reuse
   open-source code (e.g. Mutable Instruments, MIT), we honor licenses and note them.

## North-star featureset (Access Virus Ti 2) — the target checklist

The Virus Ti 2 is our comparison bar. Detailed teardown lives in
[`research/external-01-virus-ti2.md`](research/external-01-virus-ti2.md); the target is roughly:

- **3 oscillators** (classic VA + HyperSaw + WaveTable + Grain + Formant + FM modes) **+ sub + noise +
  ring mod**, with osc sync and inter-osc FM.
- **2 multimode filters** (LP/HP/BP/notch, 12/24 dB) with 4 routings (serial/parallel/split) + a
  **saturation/distortion** stage.
- **3 envelopes** + **3 LFOs** (we already have 4 envelopes; we'll match/exceed LFOs) + a real
  **mod matrix**.
- **Unison**, generous polyphony, **per-patch + master FX** (EQ, distortion, chorus, phaser, delay,
  reverb, vocoder).
- **Multi-timbral** parts and a host-integration/editor story (their "Total Integration").

We aim to **meet or exceed** this on sound sources and modulation while accepting that we are a single
mono-core embedded device (multitimbrality and voice counts are budgeted accordingly).

## Explicitly in scope

- Monophonic-core *and* polyphonic synth voices with the floating-polyphony engine.
- A deep, citable sound-source library (the headline), including niche and experimental models after
  the core instrument is playable.
- Dual-filter section, expanded mod matrix, more LFOs, macros, MPE/expression.
- Per-patch + master FX chain (reuse Deluge FX).
- Performance-focused pad-grid UX for the 7-seg unit.
- SysEx + OSC programmability and a patch/preset format.
- Arpeggiator (recently extended in-repo) as a **performance** feature (kept & repurposed).

## MVP product line

The first usable product should be narrower than the final catalogue but should already feel like the
finished instrument:

- Synth Mode boots into one playable patch, with no groovebox UI surface.
- Three source slots, sub, noise, ring/FM routing, unison, the existing VA/wavetable/sample/DX7/CZ/
  supersaw/hypersaw engines, and a small number of high-leverage additions.
- Eight macros, Animate-style momentary controls, scene/snapshot morphing, and a visible mod matrix.
- Pad-grid edit/performance views that make modulation and macro state obvious on the 7-seg unit.
- Preset save/load, migration from existing synth patches, and enough SysEx/editor support to manage a
  large parameter set.

After that, the long-tail source catalogue can expand aggressively. The product principle is:
**playable core first, voice breadth continuously after.**

## Explicitly out of scope (the "no groovebox" line)

- **Step sequencing**, the note/grid editor, automation-as-sequence.
- **Song mode & the arranger**, clip launching, scenes-as-clips.
- **Kits / drum rows / audio tracks / audio clips** as a production format.
- **Sampling-as-a-DAW** workflows (sample *playback* as a sound source stays; multitrack capture goes).
- Stem export / audio-track bouncing.

Repurposing (not deletion) of the transport clock (for LFO/arp sync), the keyboard view, and the pad
grid is covered in doc 07.

## Open questions the rest of the plan must resolve

- How many **sources per voice** in the new architecture (keep 2, go to 3 like the Virus, or make it
  configurable per patch)? Trade-off vs CPU and UI complexity. → doc 02.
- **Multitimbral or not?** A single mono-core can do a few light parts; is "1 great patch, deeply
  playable" better than "16 thin parts"? → doc 02 / 08.
- Which sound-source models are **must-have v1** vs **stretch**? → doc 03 / 08.
- How much of the existing **clip/song object graph** is load-bearing for the synth path (can we strip
  cleanly)? → doc 07 (depends on the recon coupling analysis).
