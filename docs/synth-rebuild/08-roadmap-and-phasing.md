# 08 — Roadmap & Phasing

> *How to get from "groovebox firmware" to "focused performance synth" without ever having a broken
> instrument on the bench. Every milestone ends with a device that boots and makes sound.*

## Guiding principles for sequencing

1. **Always playable.** Each phase ends with a bootable build you can play. We never spend weeks in a
   non-functional state.
2. **Voice & modulation before features.** Lock the architecture (doc 02) first; the sound-source
   library (doc 03) plugs into a stable voice/mod skeleton.
3. **Product core before catalogue breadth.** The product is a grid-native performance synth first:
   macros, scene morphing, visible modulation, patch browsing, and an editor path must become usable
   while the voice engine is being deepened. The broad source palette remains a core goal, but it ships
   in waves after the instrument is already playable.
4. **Strip behind a switch, then delete.** Groovebox removal (doc 07) starts as a *runtime "Synth
   Mode"* that hides/disables the sequencer, song, arranger, kits, and audio tracks — proving the
   synth path is independent — *before* we physically delete code. This de-risks the coupling unknowns.
5. **Sound sources ship in waves**, cheapest-and-highest-impact first, each behind the extended
   `OscType` source-slot model and explicit voice routing graph, gated by a CPU **cost class**
   (doc 01 §4).
6. **Measure constantly.** Use `DO_AUDIO_LOG` / `cpuDireness` (doc 01) to calibrate each model's cost
   class on real hardware; let polyphony float rather than hard-capping.
7. **Borrow with attribution.** Port open-source DSP (Mutable Instruments et al.) honoring licenses;
   track provenance in doc 03.

## Phases

### Phase 0 — Fork, scaffold, and "Synth Mode" (de-risk coupling)
- Branch is `synth-focus-plan`; this doc set is the spec.
- Implement a runtime **Synth Mode** flag that boots straight into a single playable synth instrument
  (keyboard/perform views only), bypassing session/arranger/clip UI. Keep `Song`/`playbackHandler`
  alive as shims/globals where needed; the proof is "no clip playback required," not "no legacy
  singleton exists." *No deletions yet.*
- Stand up CI/build, unit-test (`tests/unit`), and an on-device CPU-profiling harness.
- **Done when:** device boots into a single synth, plays from the pads/MIDI, and the groovebox UI is
  unreachable but code still compiles. Synced LFO, arp, and tempo-synced delay work with no clip
  playing. Validates doc 07's coupling analysis.

### Phase 1 — Voice, modulation, and minimum performance surface (doc 02 + doc 05)
- **Ratified decisions to land first ([decisions.md](decisions.md)):** **(ADR-002)** widen `ParamType`
  `uint8_t → uint16_t` **before** adding any new params — mandatory, insulated from presets/SysEx by
  file-string addressing. Treat this as its own sub-phase because `ParamDescriptor` is bit-packed and
  must be repacked safely. **(ADR-001)** the slot model tag = extend `OscType` (no `SourceModel`).
- Extend `kNumSources` 2→3 (3-vs-4 still open, doc 02 §7.3), sub/noise/ring, and FM topology.
- Expand the **mod matrix** (32→64 cables as cheap headroom), **LFOs** (beyond `kNumLFOs=2`), keep 4
  envelopes, add **macros**, and solidify **MPE/expression** (`kNumExpressionDimensions=3`).
- Implement the minimum UI needed to prove the product: 8 macro controls, 2 Animate-style momentary
  controls, a visible "this destination is modulated" indicator, and a basic patch browser path into
  the single synth instrument.
- **Done when:** the deepened voice/mod engine is patchable end-to-end, presets round-trip, one macro
  can drive one existing destination, old 2-source patches sound unchanged with slot C disabled, and
  `sizeof(Voice)` / static voice-pool memory are measured before any voice-pool cap change.

### Phase 2 — Sound-source library, Wave 1 (cheap/moderate, high impact)
- Round out **virtual-analog** (band-limited saw/square/tri/PWM/sync via existing PolyBLEP +
  band_limited_saw), formalize **supersaw/hypersaw** (already shipping; **enhanced with analog drift**), improve **wavetable**
  (interpolation/scan), expose **phase distortion** (CZ engine already present), wire the **DX7 FM**
  engine in as first-class, add **Karplus-Strong** plucked string and richer **noise**/particle.
- Keep the product surface honest while adding models: every new source must have a 7-seg name, a
  pad-grid/editor entry point, preset round-trip, and a cost-class measurement.
- **Done when:** the model count roughly matches the Virus oscillator menu, all run at comfortable
  polyphony for their cost class, and the patch workflow remains usable without an external editor.

### Phase 3 — Sound-source library, Wave 2 (the marquee breadth) (doc 03)
- Port the **Mutable Instruments** model family (Plaits/Braids: VA, waveshaping, 2-op FM, grain
  formant, additive/harmonic, wavetable, chord, speech/LPC, modal, string, noise/particle; Rings
  modal/sympathetic; Warps wavefolder/cross-mod). MIT-licensed → directly referenceable.
- Add **West-Coast** complex-osc + antialiased **wavefolding** (the `LOCAL_FOLD` param + `wavefolder`
  already exist), **vector** synthesis, **formant/VOSIM/FOF**, **scanned synthesis**, and selected
  **physical-modeling/waveguide** voices.
- **Implemented:** **Frequency Shifter** (6th-order Hilbert) and **Soft Clipper** (tanh saturation) are
  now available in the FX/Distortion menus.
- Gate the heavy ones by cost class; expose a "this patch is heavy" indicator.
- **Done when:** the sound-source palette is the broadest in hardware and each model cites its source.

### Phase 4 — Full performance UX for the 7-seg (doc 05)
- Complete the pad **colour = family / intensity = value / blink = modulated** scheme, **macro pads**,
  a **mod-matrix-on-pads** editor, and **scene/snapshot morph**. Reuse Performance View + the
  param→pad shortcut grid as the substrate. Phase 1 should already have a thin version of these
  concepts; this phase makes them complete and performance-grade.
- **Done when:** every important parameter and the mod matrix are reachable hands-on with the 4-digit
  display as a label, not a bottleneck.

### Phase 5 — Programmability (doc 06)
- Extend the JSON-SysEx protocol with a **parameter address space** (dump/load patches, real-time
  param set/get over the existing param IDs), add an **OSC** mapping, and document the **preset
  format**. Ship a minimal **editor/librarian** reference.
- **Done when:** an external editor can drive every parameter and manage a patch library.

### Phase 6 — Delete, optimize, and factory content
- Physically remove the groovebox subsystems proven dead in Phase 0 (doc 07 removal table); reclaim
  flash/RAM/CPU.
- Calibrate cost classes, optimize hot models (NEON), build a factory patch bank that shows off the
  palette, write user docs.
- **Done when:** lean build, no dead groovebox code, a compelling factory bank, shippable.

## Cross-cutting workstreams (run continuously)
- **CPU/perf budgeting** (doc 01) — every new model gets profiled and assigned a cost class.
- **Preset compatibility & migration** — the patch format evolves across phases; keep a versioned
  reader.
- **Testing** — unit tests for DSP blocks; A/B audio regression for the existing engine sound
  (cf. the LFO-release-bug note in `sound.h:98-109`).
- **UX consistency** — adhere to `docs/dev/ux_principles.md` (explicit params, gold-knob ergonomics,
  "display is a bonus").

## Risk register (top risks)
| Risk | Likelihood | Mitigation |
|------|-----------|------------|
| Groovebox code is load-bearing for the synth path | Medium | Phase 0 "Synth Mode" proves independence before deletion (doc 07) |
| Heavy models (additive/modal/granular) blow the CPU budget | High | Cost classes + floating polyphony + 2× oversampling only where needed (doc 01 §4) |
| 4-digit UX can't expose enough params legibly | Medium | Validate a thin macro/matrix UX in Phase 1, then complete pad colour/intensity/blink scheme + editor offload (doc 05) |
| Source catalogue overwhelms the product | Medium | Keep voice flexibility as a goal, but require each new model to have UI, preset, cost, and factory-patch coverage |
| Preset format churn breaks patches | Medium | Versioned serializer from Phase 1 |
| `ParamType`→uint16 migration ([ADR-002](decisions.md)) | Medium | Dedicated early sub-phase; repack `ParamDescriptor`; presets/SysEx are file-string-keyed, so no format break (doc 06 §1.3) |
| License/provenance of ported DSP | Low | Track per-model license in doc 03; prefer MIT/GPL-compatible sources |

## What "comparable to a Virus Ti 2" means at the end
Meet/exceed on **oscillators & modulation breadth and sound-source variety**; match on **dual filters,
FX, unison, expressive polyphony**; consciously **trade** deep multitimbrality (we are a single
mono-core device) for **one deeply playable, deeply programmable instrument** — which is the whole point
of "focused performance synth."
