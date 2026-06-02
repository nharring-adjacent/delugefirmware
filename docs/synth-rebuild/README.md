# Deluge → Focused Performance Synthesizer — Master Plan

> **Goal:** Transform the Synthstrom Deluge community firmware into a *focused performance
> synthesizer* with **no groovebox features**, targeting a featureset comparable to the
> **Access Virus Ti 2**, while borrowing the best architectural ideas from the **Access Virus**,
> **ASM Hydrasynth**, **Novation Peak/Summit**, and **Waldorf Iridium/Quantum** — and implementing
> as many **classic / vintage / experimental oscillator & sound-source architectures** as possible.
>
> **Hardware constraint:** This plan targets a **7-segment (4-digit) Deluge** (not the OLED). The
> live-performance UX must therefore lean hard on the **8×16 RGB pad grid** (colour / intensity /
> blink) and the encoders to give hands-on access to a large parameter set. It must be a
> *playable instrument*, not just a sound-design box.

> **Product stance:** the first promise is a **grid-native performance polysynth** — one deep patch,
> all available voices, visible modulation, macros/scenes/morphing, and open editor control. The broad
> voice palette remains a core goal because the target user values flexibility over mass-market
> simplicity, but the roadmap must make the instrument playable before the source catalogue becomes huge.

This is a **planning** effort on branch `synth-focus-plan`. No engine code is being changed yet;
the deliverable is this document set.

---

## Executive summary

The Deluge community firmware is **already most of a synthesizer** — a fixed-point Q1.31 engine at
44.1 kHz with a dynamic 24-voice pool, 2 oscillators + 2 FM modulators per voice, 4 envelopes, 4 LFO
slots (2 global + 2 local), a 32-cable patch-cable mod matrix, a dual-filter section (Moog ladder + SVF
+ HP ladder with serial/parallel routing), a 6-op DX7 engine, wavetable/granular/sample sources, and a
full FX chain — wrapped in a groovebox (sequencer, song, arranger, kits, audio tracks) that we will
remove. This plan turns it into a **focused performance synthesizer** comparable to an Access Virus Ti 2,
but with a different product center: **a grid-native performance instrument** where the 8×16 RGB pad grid
is the primary state display (colour = parameter family, intensity = value, blink = modulated).

The voice palette is still a headline: widen the voice to 3 model-tagged source slots, expand the mod
matrix, add macros, and port the MIT-licensed Mutable Instruments model family for breadth. The product
discipline is sequencing: ship a playable core first (Synth Mode, 3 slots, macros, scene morphing,
visible matrix, existing VA/wavetable/sample/DX7/CZ/supersaw engines), then keep adding niche and
experimental source models. Polyphony is never a fixed target: it **floats** against per-voice CPU cost
on the existing self-culling engine. The groovebox is removed in two stages — a non-destructive runtime
"Synth Mode" that proves the synth path is independent of clip playback, then physical deletion. The
result is one deeply playable, deeply programmable instrument, openly addressable over SysEx and OSC.

*(Source: [`09-consistency-review.md`](09-consistency-review.md), the authoritative reconciliation of the
whole plan.)*

---

## How this plan is organized

| Doc | Contents |
|-----|----------|
| [`00-vision-and-scope.md`](00-vision-and-scope.md) | Product vision, design pillars, what we keep / cut / repurpose |
| [`01-platform-constraints.md`](01-platform-constraints.md) | RZ/A1L CPU & memory budget, the audio engine, fixed-point reality, what's feasible |
| [`02-voice-and-modulation-architecture.md`](02-voice-and-modulation-architecture.md) | Target voice structure, polyphony, mod matrix, LFOs/envelopes/macros |
| [`03-sound-source-library.md`](03-sound-source-library.md) | The marquee: catalog of oscillator/sound-source models to implement, each with a DSP reference |
| [`04-filters-and-fx.md`](04-filters-and-fx.md) | Dual-filter section + per-patch & master FX |
| [`05-performance-ux-7seg.md`](05-performance-ux-7seg.md) | Pad/colour/intensity/blink scheme; hands-on control on a 4-digit display |
| [`06-programming-surface-sysex-osc.md`](06-programming-surface-sysex-osc.md) | Preset format, SysEx parameter protocol, OSC mapping, editor/librarian |
| [`07-groovebox-removal-and-repurposing.md`](07-groovebox-removal-and-repurposing.md) | Dependency map: what to strip, what to repurpose |
| [`08-roadmap-and-phasing.md`](08-roadmap-and-phasing.md) | Milestones, sequencing, risk |
| [`09-consistency-review.md`](09-consistency-review.md) | Cross-doc reconciliation, factual check vs the codebase, gaps the roadmap must own |
| [`decisions.md`](decisions.md) | Architecture Decision Records (ADRs) — ratified design decisions; overrides any doc it conflicts with |
| [`research/`](research/) | Raw recon briefs (7 codebase + 6 external DSP/synth research) feeding the above |

All ten plan docs (00–09) are **drafted**. The 13 research briefs in [`research/`](research/) are the
evidence base — each cites concrete `file:line` references for the existing code and source URLs for the
external DSP/synth architecture.

---

## The numbers this plan is built on (verified from the codebase)

| Fact | Value | Plan intent |
|---|---|---|
| Oscillators / voice | `kNumSources = 2` | → extend to **3** model-tagged slots (doc 02) |
| FM modulators | `kNumModulators = 2` | per-voice FM graph + DX7 slot (doc 02) |
| Envelopes / voice | `kNumEnvelopes = 4` (AHDSR) | keep 4; add DAHDSR delay + sustain-slope (doc 02) |
| LFOs | `kNumLFOs = 2` + 2 local (`LFO_COUNT = 4`) | add more global LFOs first (doc 02) |
| Voice pool | `kNumVoicesStatic = 24`, global/shared | keep; **let polyphony float** with cost (doc 01/02) |
| Patch cables | `kMaxNumPatchCables = 32` | raise to 64 + flat-matrix browser (doc 02) |
| Patch sources | 15 (`kNumPatchSources`) | + 8 macros + 2 animate, stay < 32 bitmask (doc 02) |
| Expression dims | `kNumExpressionDimensions = 3` | MPE X/Y/Z first-class sources (doc 02) |
| Audio format | 44.1 kHz, Q1.31, ≤128-sample adaptive blocks | the iron render contract (doc 01) |
| Param ID type | `ParamType` → **`uint16_t`** | **DECIDED** ([ADR-002](decisions.md)): widen early; string-keyed presets keep it format-safe |

---

## Reading order

1. Start with **00 (vision)** and **01 (constraints)** — they bound everything else.
2. **02 (voice/mod)** and **03 (sound sources)** are the heart of the synth design.
3. **05 (performance UX)** is the differentiator given the 7-seg hardware.
4. **07 (groovebox removal)** and **08 (roadmap)** make it buildable.
5. **09 (consistency review)** is the tie-breaker when two docs disagree.
6. **[`decisions.md`](decisions.md)** records ratified architecture decisions (ADRs) — it overrides any doc it conflicts with. Currently: **ADR-001** (extend `OscType`, no `SourceModel`) and **ADR-002** (`ParamType`→`uint16_t`).
