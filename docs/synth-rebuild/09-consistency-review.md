# 09 — Consistency Review

> Cross-document review of the whole [Synth Rebuild Plan](README.md) (docs 00–08 + the
> `research/` briefs). It records (a) contradictions between docs, (b) gaps / open questions the
> roadmap should capture, (c) factual errors vs the HARD CONTEXT, and (d) a 10-line executive
> summary for the top of the README. Line references are to the docs as reviewed.
>
> **Reviewer note on method:** all of docs 00–08 + README + the `research/` briefs were read in
> full. Doc 07 (`07-groovebox-removal-and-repurposing.md`) has normal `\n` line endings (454 lines)
> but **very long individual table rows** — `file(1)` flags it as "very long lines (730)" and naive
> byte tooling can mis-read it as a single logical line; it reads fine with line-addressable tools.
> No action needed there beyond awareness.

---

## Decisions ratified (2026-05-30)

Two of the open items below have since been **decided** (see [decisions.md](decisions.md)); this review is
otherwise preserved as the historical snapshot that prompted them.

- **[ADR-001](decisions.md) — model tag = extend `OscType`, no `SourceModel`.** Closes **A2, A3, A10, B1**.
  Doc 02 §2.2 and doc 03's "structural decision" now both state the `OscType`-extension approach.
- **[ADR-002](decisions.md) — widen `ParamType` to `uint16_t`** (mandatory, early Phase 1; preset/SysEx-safe
  via file-string addressing). Closes **B3** and the **C2** headroom concern; see §D's updated status line.
- (Already fixed in commit `3236e10f`: **A9 / A0b** — doc 04's broken cross-links.)

Still open after these: **A4** (canonical model count), **A5** (`SynthMode::FM` retirement wording),
**A6** (32-vs-64 cable messaging), **B12** (mutators v1-vs-v2 timing), and the remaining §B roadmap items.

---

## A. Contradictions between docs

Severity: 🔴 = real conflict a reader will trip on; 🟡 = wording drift / soft inconsistency.

### A1. 🔴 `kNumSources` — "2 today → 3 target" vs "2-source hard assumption" stated as present-tense law
- [02 §2.1](02-voice-and-modulation-architecture.md) **decides to raise `kNumSources` 2→3** and treats
  the "exactly 2 sources" ring/FM rule as the *thing being removed* (§2.3: replace `SynthMode` with a
  `VoiceGraph`).
- [03](03-sound-source-library.md) repeatedly leans on **"the 2-source hard assumption"** as a *current*
  constraint that new models must respect: *"The macro tier still respects the 2-source hard assumption
  ([01]) … ring mod and 2-op FM assume exactly two `VoiceUnisonPartSource`s"* (Family-A/§"structural
  decision"), and Family E says *"The Deluge has 2 voice sources, so vector synthesis is implemented
  inside a single Source kind."*
- **Why it conflicts:** doc 03 is written as if `kNumSources` stays 2, while doc 02 commits to 3. Both
  can be true *in sequence* (03's models are designed to be slot-count-agnostic, which is good), but a
  reader sees "we're going to 3" in 02 and "we only have 2, design around it" in 03.
- **Fix:** add one sentence to 03's "structural decision" section: *"[02 §2.1](02-voice-and-modulation-architecture.md)
  raises `kNumSources` to 3; models below are nonetheless written to occupy **one slot each** regardless
  of slot count, so they are valid at 2 or 3."* Keep the self-contained-model rule (it's correct and
  important) but stop implying the ceiling is permanently 2.

### A2. 🟡 `OscType::NONE` vs `SourceModel::None` — two names for "disabled slot"
- [02 §2.1](02-voice-and-modulation-architecture.md) says slot 3 disabled is `OscType::NONE`; [02 §2.2](02-voice-and-modulation-architecture.md)
  defines `SourceModel::None`. The enum being introduced is `SourceModel`, so the disabled sentinel
  should be `SourceModel::None` consistently. Minor, but it's in the same doc.

### A3. 🟡 The model-tagging strategy differs between 02 and 03 (`SourceModel` enum vs Tier-1/Tier-2 `OscType`)
- [02 §2.2](02-voice-and-modulation-architecture.md) proposes a **new `enum class SourceModel`** that
  *"supersedes/wraps `OscType`"* — i.e. a clean re-modelling of the slot.
- [03](03-sound-source-library.md) proposes keeping **`OscType`** and adding a **two-tier scheme**:
  Tier-1 = first-class `OscType` entries, Tier-2 = a `MACRO`/`RESONATOR`/`PHYSICAL` `OscType` with a
  `czShape`-style **sub-selector**. Its "Recipe" (§"how to add a new source type") is written entirely
  against **appending to `OscType`** + updating `kNumOscTypes`/ringmod constants.
- **Why it (soft-)conflicts:** these are two different answers to "how does a slot pick its model."
  02's `SourceModel` would *replace* `OscType`; 03's recipe *extends* `OscType`. They are reconcilable
  (`SourceModel` can be the in-memory tag while `OscType` strings remain the serialization key, and the
  Tier-2 sub-selector is just `SourceModel` values that share one menu entry) — but **no doc states that
  reconciliation**, and the two "how to add a model" stories read as alternatives.
- **Fix:** add a short "model identity" subsection (best in 02, referenced from 03) stating: *the
  in-memory slot tag is `SourceModel`; `OscType` enum + string round-trip is retained as the
  serialization/back-compat key; Tier-2 macro models are `SourceModel` values grouped under one menu
  entry.* Then 03's recipe and 02's enum stop looking mutually exclusive.

### A4. 🟡 Source-model **count** is fuzzy and stated differently
- [00](00-vision-and-scope.md) promises *"the broadest sound-source palette in hardware."*
- [03](03-sound-source-library.md) says *"60+ models"* in the structural-decision section, *"~20
  macro-oscillator slots"* from Plaits alone, and lists ~13 families. There is **no single canonical
  count** anywhere, and 00's "north-star checklist" frames the bar as the Virus osc menu (~6 modes).
- **Fix:** not a contradiction per se, but the plan would benefit from one headline number range
  (e.g. "~15 Tier-1 + ~30 Tier-2 = ~45 models across 13 families") owned by 03 and quoted by 00/README.

### A5. 🟡 FM facilities described two ways (2-op `SynthMode::FM` vs the new `fmAmount` graph vs DX7)
- [03 Family C](03-sound-source-library.md) keeps **`SynthMode::FM`** (2 carriers + 2 sine modulators)
  as a live facility to "polish + UX," and keeps **`OscType::DX7`** as the 6-op engine — *"do not
  conflate."*
- [02 §2.3](02-voice-and-modulation-architecture.md) **removes `SynthMode`** and replaces 2-op FM with a
  `VoiceGraph.fmAmount[A→B,B→C]` table (option A), and **§2.4** makes DX7 a `SourceModel::DX7` slot.
- **Why it (soft-)conflicts:** 03 talks about polishing `SynthMode::FM` *as a mode*, while 02 is
  deleting `SynthMode` *as a concept*. The everyday-FM capability survives (as the route table), but the
  **name/structure 03 references no longer exists** under 02's plan.
- **Fix:** 03 Family C should say *"2-op FM becomes the `VoiceGraph` FM route ([02 §2.3]); the old
  `SynthMode::FM` enum is retired"* rather than implying `SynthMode::FM` persists.

### A6. 🟡 Mod-matrix size framed as both "already at parity" and "needs to grow to 64"
- [02 §4.1](02-voice-and-modulation-architecture.md): *"We are already at 32 cables — at raw parity with
  Hydrasynth's 32 routes … the gap is sources, fan-out ergonomics, and UI, not slot count."*
- [02 §4.5/§7.4](02-voice-and-modulation-architecture.md) and [05 §6](05-performance-ux-7seg.md) then make
  **raising the cap to 64** a Phase-1 deliverable and call it "easy."
- **Why it's soft:** internally coherent (32 is *enough*, 64 is *cheap headroom*) but the messaging
  wobbles between "we don't need more slots" and "raise to 64 first." [05 §6](05-performance-ux-7seg.md)
  writes "32/64-cable matrix" which hedges the same way.
- **Fix:** pick the message: *"32 is already at Hydrasynth parity; we raise to 64 as cheap headroom in
  Phase 1, not because 32 is insufficient."* Use it consistently.

### A7. 🟡 Two colour languages — acknowledged but not fully reconciled
- [05 §2/§9](05-performance-ux-7seg.md) and [03](03-sound-source-library.md) both assign pad colours.
  05 *names the clash and proposes a rule* (model-character colour only on model-select pads; global
  param-family colour everywhere else). This is **handled well** — flagged here only so the README's
  exec summary doesn't claim "one colour language" without the caveat. Keep 05 §9 as the source of truth.

### A8. 🟡 Sub-osc / noise: "mix-bus block" (02) vs "Source kind / `OscType`" (03)
- [02 §2.5–2.6](02-voice-and-modulation-architecture.md): sub and noise are **mix-bus blocks**, *not*
  source slots (sub explicitly "not a 4th `Source` slot"); noise is *also* exposed as
  `SourceModel::Noise` so it can fill a slot as a KS/modal exciter.
- [03 Family A/K](03-sound-source-library.md): sub-oscillator = *"per-source sub option or dedicated
  cheap mix-in"*; noise = *"a `NOISE` source."*
- **Why it's soft:** the dual exposure (block + optional slot) is consistent if you read both carefully,
  but 03's "a `NOISE` source / a `NOISE` `OscType`" phrasing reads as "noise is a slot model," while 02's
  primary design is "noise is a mix-bus block." Same for sub.
- **Fix:** 03 should mirror 02's framing: *"primarily a mix-bus block ([02 §2.5/2.6]); optionally a slot
  model when used as an exciter."*

### A9. 🔴 Doc 04 cross-links are all broken (wrong sibling filenames)
- [04](04-filters-and-fx.md)'s header and inline links reference files that **do not exist**:
  `03-oscillators-and-sound-sources.md`, `05-performance-ux-7segment-grid.md`,
  `06-preset-io-and-compatibility.md`, `07-modulation-sources-detail.md`. The real files are
  `03-sound-source-library.md`, `05-performance-ux-7seg.md`, `06-programming-surface-sysex-osc.md`,
  `07-groovebox-removal-and-repurposing.md`. Doc 04 also invents a `07-modulation-sources-detail.md`
  sibling that was never written (modulation detail lives in [02](02-voice-and-modulation-architecture.md)).
  **Every relative link in doc 04 is dead** — the only hard navigation defect in the set. (See A0b.)
- The doc 04 *content* is otherwise accurate and self-consistent; only its link targets are wrong.

### A10. 🟡 SourceModel slot list (02) vs OscType extension recipe (03) — naming for sample/granular
- Minor: [02 §2.2](02-voice-and-modulation-architecture.md)'s `SourceModel` enum lists `Granular` and
  `Sample` as **separate** slot models, while [03 Family J](03-sound-source-library.md) says granular
  is "currently a *sample playback mode* rather than its own `OscType`" and proposes wiring it "like
  the sample player." Consistent in intent (granular becomes a first-class source) but the two docs
  disagree on whether it's one slot model or a mode of the sample slot. Resolve in the model-identity
  subsection (A3).

---

## B. Gaps / unanswered questions the roadmap (doc 08) should capture

Doc 08's risk register + phases are good but **do not yet enumerate several decisions the body docs
defer**. Recommend adding these as explicit roadmap items / open-decision tracking:

1. **`SourceModel` vs `OscType` identity** (see A3): which is the in-memory tag, which is the
   serialization key, and how Tier-2 macro models share one menu entry. *Gate before any new model
   lands* — it changes the "recipe" in [03](03-sound-source-library.md). **Not in 08.**
2. **3 vs 4 source slots** ([02 §7.3 #1](02-voice-and-modulation-architecture.md)): 08 Phase 1 says
   "keep 2 or extend to 3" but doesn't record the *"decide before the widening, painful to change twice"*
   warning. Promote to a hard gate.
3. **`ParamType` uint8→uint16 migration** ([02 §4.3/§7.3 #7](02-voice-and-modulation-architecture.md)):
   trigger at ~230 destinations. 08 has no line item; the destination space is already ~190+ and **every
   new model + filter model + FX-as-destination eats into it.** This is a latent blocker for the doc-03
   breadth goal and should be a tracked threshold in 08.
4. **32-source bitmask ceiling** ([02 §4.2/§7.3 #8](02-voice-and-modulation-architecture.md)): adding
   local LFOs as sources forces `uint64_t` masks. 08 doesn't track it.
5. **`sizeof(Voice)` measurement after the `kNumSources=3` widening** ([02 §3.1/§7.3 #3](02-voice-and-modulation-architecture.md)):
   gates the static-RAM budget and whether `kNumVoicesStatic` stays 24. 08 mentions profiling generally
   but not this specific measurement-before-decision dependency.
6. **Preset back-compat mapping** old `OscType`/`SynthMode` → new `SourceModel`/`VoiceGraph`
   ([06 §4](06-programming-surface-sysex-osc.md)): 08 has "versioned serializer from Phase 1" but not the
   *specific* migration of the retired `SynthMode` enum. Since [02](02-voice-and-modulation-architecture.md)
   deletes `SynthMode`, this migration is mandatory, not optional.
7. **Arpeggiator's exact status post-removal.** [00](00-vision-and-scope.md) keeps the arp as a
   performance feature and the repo just shipped arp work (git log: "Flatten Arp," "[Super|Hyper]Saw").
   [02 §4.3](02-voice-and-modulation-architecture.md) wants arp params as mod **destinations**.
   [07](07-groovebox-removal-and-repurposing.md) is the doc that must say precisely what arp code stays
   vs goes — **could not verify doc 07's arp table this session** (encoding issue, A0). Confirm 07
   explicitly keeps the arpeggiator and lists which arp params become destinations.
8. **Multitimbral = out, but the global 24-voice pool is shared infra.** [02 §3.1](02-voice-and-modulation-architecture.md)
   and [00](00-vision-and-scope.md) say one deep patch gets all 24 voices. 08 doesn't note that the
   *pool was sized for a multitimbral groovebox*; once multitimbrality is removed, revisit whether 24 is
   still the right number (interacts with #5).
9. **Vocoder home undecided** ([04 §7](04-filters-and-fx.md), [03 Family I](03-sound-source-library.md)):
   FX vs source-interaction mode. Real open question, not in 08.
10. **LPG home undecided** ([04 §3/§7](04-filters-and-fx.md)): filter model vs dedicated per-voice mode.
11. **OSC transport**: host bridge vs on-device USB-OSC ([06 §5/§8](06-programming-surface-sysex-osc.md)).
    08 Phase 5 says "add an OSC mapping" without recording that the device has no IP stack and the v1
    answer is a host-side SysEx↔OSC shim.
12. **Mutators v1 vs v2** ([02 §7.3 #5](02-voice-and-modulation-architecture.md)): sync/PWM currently
    implicit; the clean home is mutators, likely deferred to v2 — but [03](03-sound-source-library.md)
    lists **hard sync and PWM as v1 ("Wave 1 / Phase 2")** ship-defining VA features. **Cross-doc timing
    conflict** (also flag under A): 03 wants sync/PWM in Phase 2; 02 defers the mutator mechanism that
    would host them to v2. Resolve: either sync/PWM ship in v1 via the existing analog path (03's plan)
    or wait for mutators (02's plan). 08 must pick.

---

## C. Factual errors / drift vs the HARD CONTEXT

The HARD CONTEXT is the ground truth. Findings:

### C1. ✅ Mostly accurate. The core platform/engine numbers are consistent across docs:
`kNumSources=2`, `kNumModulators=2`, `kNumVoicesStatic=24`, `kNumEnvelopes=4`, `kNumLFOs=2`(+2 local /
`LFO_COUNT=4`), `kNumExpressionDimensions=3`, `kMaxNumVoicesUnison=8`, 44.1kHz, ≤128-sample CPU-adaptive
blocks, Q1.31, single core, `cpuDireness` culling, Patcher+patch-cables mod matrix, separate `dsp/dx/`
6-op engine — all match. [01](01-platform-constraints.md) and [02 §1.3](02-voice-and-modulation-architecture.md)
restate them faithfully.

### C2. 🟡 PatchSource list count: docs say **15**, HARD CONTEXT enumerates **12 named** sources
- [02 §1.3/§4.2](02-voice-and-modulation-architecture.md) state `kNumPatchSources = 15` and list:
  `LFO_GLOBAL_1, LFO_GLOBAL_2, SIDECHAIN, ENVELOPE_0..3, LFO_LOCAL_1, LFO_LOCAL_2, X, Y, AFTERTOUCH,
  VELOCITY, NOTE, RANDOM` = **14** named (LFO_GLOBAL ×2, ENVELOPE ×4 = the 0..3, LFO_LOCAL ×2, plus
  SIDECHAIN, X, Y, AFTERTOUCH, VELOCITY, NOTE, RANDOM).
- HARD CONTEXT lists: `LFO_GLOBAL, LFO_LOCAL, LFO_GLOBAL2, LFO_LOCAL2, ENVELOPE_0/1, VELOCITY, NOTE,
  SIDECHAIN, RANDOM, AFTERTOUCH, X, Y` — names only ENVELOPE_0/1 (two envelopes), implying ~12.
- **The discrepancy:** HARD CONTEXT enumerates `ENVELOPE_0/1` (2) while doc 02 uses `ENVELOPE_0..3` (4,
  consistent with `kNumEnvelopes=4`, since [02/codebase-04](02-voice-and-modulation-architecture.md) say
  *all four* envelopes are patch sources). Doc 02's "15" likely counts all 4 envelopes + a "NONE"/range
  sentinel. **This is doc 02 being more complete than the HARD CONTEXT summary, not an error** — but the
  arithmetic in [02 §4.2](02-voice-and-modulation-architecture.md) (*"15 + 8 macros + 2 animate +
  key-follow = ~26"*) hinges on the exact base count. **Action: pin the real `kNumPatchSources` value
  against `definitions_cxx.hpp` and make the "headroom to 32" math use the verified number** (off-by-a-few
  here changes how soon the `uint32_t` bitmask ceiling bites — see B4).

### C3. 🟡 `OscType` enum contents stated two slightly different ways
- [02 §2.2](02-voice-and-modulation-architecture.md) lists `OscType` as including **`DX7_2`** and omits
  `PHASE_DISTORTION`/`WAVEFOLDER`/`INPUT_R`/`INPUT_STEREO` (it abbreviates with `INPUT_*`).
- [03](03-sound-source-library.md) gives the **authoritative full list** from `definitions_cxx.hpp:367`:
  `SINE, TRIANGLE, SQUARE, ANALOG_SQUARE, SAW, ANALOG_SAW_2, PHASE_DISTORTION, WAVEFOLDER, WAVETABLE,
  HYPERSAW, SUPERSAW, SAMPLE, DX7, INPUT_L, INPUT_R, INPUT_STEREO` — note **no `DX7_2`** in `OscType`.
- **The HARD CONTEXT** osc menu list (Sine…Input + CZ + Super/Hyper Saw) matches **03**.
- **Finding:** [02 §2.2](02-voice-and-modulation-architecture.md)'s `DX7_2` appears to be a **modulator/
  transpose artifact** (`modulatorTranspose[2]`), not a real `OscType` value; and it omits the two
  character oscs that *are* real `OscType`s. **03 is right; 02's enum recap is loose.** Fix 02 to match
  03's verified list and drop `DX7_2` from the `OscType` recap (it can stay as a DX-cartridge/modulator
  note). Low-stakes but it's a factual list in the architecture doc.

### C4. 🟡 DX engine license stated inconsistently (Apache-2.0 vs MIT-adjacent framing)
- [03 Family C/M](03-sound-source-library.md) correctly says the in-tree DX7 engine is **Apache-2.0**
  (msfa/Dexed lineage) + GPL glue + the hand-written `neon_fm_kernel.s`, and warns *"Don't conflate MIT
  (MI) with Apache-2.0 (the in-tree DX engine)."* This matches HARD CONTEXT.
- [02 §2.4](02-voice-and-modulation-architecture.md) refers to DX7 cartridge import generically without
  the license note — fine (03 owns provenance), but ensure nothing in 02/06 implies the DX engine is MIT.
  No error found; flag to keep [03](03-sound-source-library.md) as the single license source of truth and
  have `THIRD_PARTY.md` reflect **both** Apache-2.0 (DX) and MIT (Mutable).

### C5. ✅ No factual errors found in 01/04/05/06 vs HARD CONTEXT. The filter set (Moog ladder
12/24+drive, SVF morph, HP ladder, `FilterRoute {HIGH_TO_LOW, LOW_TO_HIGH, PARALLEL}`), the FX list
(EQ/delay/reverb-Freeverb+Mutable/mod-fx/distortion incl. `LOCAL_FOLD` wavefolder/stutter/compressor),
the IO surface (XML Serializer/Deserializer, JSON-over-SysEx `smsysex` with 7-to-8 packing, MIDI
follow/learn, MPE, DX7 cartridge sysex), and the UX principles all match the HARD CONTEXT exactly.

### C6. ✅ Doc 07 verified and internally consistent with the HARD CONTEXT. Its KEEP/REMOVE/REPURPOSE
table correctly preserves the synth core (`SoundInstrument → Sound → Voice → VoiceUnisonPart →
VoiceUnisonPartSource`, `kNumSources=2`, `kNumVoicesStatic=24`, patcher/mod-matrix, 4 env / 4 LFO,
DX7 engine, MIDI/MPE, sample *playback* as a source) and removes the groovebox surface (step seq,
song/arranger, kits/drums, audio tracks/clips, sampling-as-DAW, stem export). Two cross-doc notes:
- 🟡 **"Flatten Arp" disposition** ([07 §2.5](07-groovebox-removal-and-repurposing.md)): doc 07
  **REMOVEs** the just-shipped "Flatten Arp" feature (bake arp → notes) because "there is no clip to
  bake into." This is a reasonable call but **directly retires a feature in the current git log**
  (commit `95621cf9`) — flag it so the roadmap (08) records that a recently-merged feature is slated
  for removal, and so the arp's kept-vs-removed surface is explicit (feeds B7).
- 🟡 **`maxVoiceCount` raise** ([07 §4.5](07-groovebox-removal-and-repurposing.md)) wants the per-Sound
  default-8 voice cap *raised* now that one instrument owns the whole pool — this is the same lever
  [02 §3.1](02-voice-and-modulation-architecture.md) defers pending the `sizeof(Voice)` measurement.
  The two docs agree in direction; make sure 08 tracks it as one decision, not two (B5/B8).

---

## A0. Process / hygiene action items
- **A0.** Doc 07's table rows are extremely long (single-line cells running to ~730 chars). Consider
  wrapping the prose in those cells for diff-ability, though it renders fine as Markdown.
- **A0b.** [04](04-filters-and-fx.md)'s cross-links are stale: its header points to
  `03-oscillators-and-sound-sources.md`, `05-performance-ux-7segment-grid.md`,
  `06-preset-io-and-compatibility.md`, `07-modulation-sources-detail.md` — **none of those filenames
  exist.** The actual files are `03-sound-source-library.md`, `05-performance-ux-7seg.md`,
  `06-programming-surface-sysex-osc.md`, `07-groovebox-removal-and-repurposing.md`. **All of doc 04's
  relative links are broken.** Fix before publishing. (This is the most concrete hygiene defect found.)
- **A0c.** Pin `kNumPatchSources` and the `OscType` list against `src/definitions_cxx.hpp` and make
  02's headroom arithmetic use the verified numbers (C2, C3).

---

## D. Executive summary (for the top of README.md)

> **What this plan is.** A staged blueprint to turn the Synthstrom Deluge community firmware into a
> *focused performance synthesizer* — no groovebox — in the class of an Access Virus Ti 2, borrowing
> from the Virus, ASM Hydrasynth, Novation Peak/Summit and Waldorf Iridium/Quantum, with the broadest
> classic/vintage/eurorack/experimental sound-source palette in hardware.
>
> **The strategy.** Keep the Deluge's proven real-time engine (dynamic 24-voice pool, fixed-point
> Q1.31 per-block-interpolated render, `cpuDireness` floating polyphony) and *deepen the static shape
> it renders*: widen the voice to **3 model-tagged source slots + sub + noise + ring** (replacing the
> "exactly 2 sources" `SynthMode` with an explicit `VoiceGraph`), grow the patch-cable mod matrix
> (32→64 cables) with **8 macros + Animate gestures** as new sources, and add a flat Hydrasynth-style
> matrix browser. Polyphony is never a fixed target — each source/filter declares a cost class and the
> pool drains to fit.
>
> **The sound-source library** (the marquee) lands in two tiers: first-class `OscType` entries for the
> everyday VA/wavetable/FM/sample/CZ/supersaw set, and a Tier-2 "macro-oscillator" bay (Harmonics/
> Timbre/Morph) that hosts the **Mutable Instruments port (MIT)** — Plaits/Braids/Rings/Warps — plus
> physical modelling, west-coast folding, vector, formant/vocal and experimental families, each cited
> to a DSP reference and license.
>
> **The differentiator** is performance UX on a **4-digit 7-segment** unit: the 8×16 RGB pad grid *is*
> the display (colour = parameter family, intensity = value, blink = actively modulated), with Perform/
> Patch/Mod-Matrix/Keyboard views, scene morphing, and an open SysEx+OSC parameter address space so an
> external editor can drive every parameter.
>
> **Sequencing** (doc 08): Phase 0 proves the synth path is independent behind a runtime "Synth Mode"
> *before* deleting groovebox code; voice/mod architecture first, then sound sources in cost-ordered
> waves, then performance UX, programmability, and final cleanup — every phase ends with a device that
> boots and plays.
>
> **Status & risks.** Foundations (00, 01, 08) are solid and internally consistent; the heart docs
> (02, 03) are deep. Two former blockers are now **decided** ([decisions.md](decisions.md)): the
> **`ParamType`→`uint16` widening** (mandatory, early Phase 1) and the **`OscType`-vs-`SourceModel`
> identity** (extend `OscType`). Remaining watch-items: the **32-source bitmask ceiling** and the
> **`sizeof(Voice)` cost of the 3rd slot ×24** (both gate-on-measurement in Phase 1).

---

## E. Cross-references
- Vision / scope: [00](00-vision-and-scope.md) · Platform: [01](01-platform-constraints.md)
- Voice & mod (the contract): [02](02-voice-and-modulation-architecture.md)
- Sound-source catalog: [03](03-sound-source-library.md) · Filters/FX: [04](04-filters-and-fx.md)
- Performance UX: [05](05-performance-ux-7seg.md) · Programming surface: [06](06-programming-surface-sysex-osc.md)
- Groovebox removal: [07](07-groovebox-removal-and-repurposing.md) · Roadmap: [08](08-roadmap-and-phasing.md)
- Research briefs: [`research/`](research/)
