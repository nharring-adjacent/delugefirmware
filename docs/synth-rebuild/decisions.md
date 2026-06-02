# Architecture Decision Records (ADRs)

Ratified design decisions for the [Synth Rebuild Plan](README.md). **When a decision here conflicts with
prose elsewhere in the plan, this file wins** and the other doc is to be corrected. Each ADR is dated.

---

## ADR-001 — Slot model identity: extend `OscType`, do not add `SourceModel`

- **Date:** 2026-05-30
- **Status:** Accepted
- **Context:** [doc 02 §2.2](02-voice-and-modulation-architecture.md) originally proposed a new
  `enum class SourceModel` to tag each oscillator/source slot, "superseding/wrapping" `OscType`, while
  [doc 03](03-sound-source-library.md) instead extended the existing `OscType` with a two-tier scheme. The
  [consistency review](09-consistency-review.md) flagged the clash (A2/A3/A10/B1).
- **Decision:** The slot's model tag is **`OscType`**, extended in place. There is **no** `SourceModel`
  enum. `OscType` is already threaded through render dispatch (`Oscillator::renderOsc` /
  `Voice::renderBasicSource`), preset/SysEx string round-trip (`oscTypeToString`/`stringToOscType`), the
  menus, and the ringmod ordering — and it is the term synth players expect. New models are added either as
  **Tier-1** first-class `OscType` entries or as **Tier-2** sub-models under a macro `OscType`
  (`MACRO`/`RESONATOR`/`PHYSICAL`); see the recipe in [doc 03](03-sound-source-library.md).
- **Consequences:** No second enum, no parallel plumbing. `OscType` stays a `uint8_t` enum (~16 values
  today; dozens is fine) and is **separate from / unaffected by** the `ParamType` budget (ADR-002). The
  `SourceModel` proposal in doc 02 is withdrawn. Closes review items **A2, A3, A10, B1**.

---

## ADR-002 — Widen `ParamType` from `uint8_t` to `uint16_t`

- **Date:** 2026-05-30
- **Status:** Accepted
- **Context:** Param IDs are `uint8_t` (`modulation/params/param.h`); the
  patched+unpatched+static+placeholder space already runs to ~190 of 256 (codebase-04 §8).
  [doc 03](03-sound-source-library.md)'s sound-source breadth — new per-model params, filter-model params
  ([doc 04](04-filters-and-fx.md)), and FX-as-mod-destinations ([doc 02 §4.3](02-voice-and-modulation-architecture.md))
  — would exhaust it. The review flagged it as a latent blocker (B3, C2).
- **Decision:** Widen `ParamType` to **`uint16_t`**. This is **mandatory** and scheduled **early in
  [Phase 1](08-roadmap-and-phasing.md)** — *before* the breadth lands, **not** deferred to a ~230 threshold.
- **Consequences:** A fair amount of mechanical work (every `ParamType`-typed array, `switch`, and any
  binary param-ID packer). **Not** a preset/SysEx compatibility break: presets and the SysEx/OSC surface
  address parameters by **file-string**, not raw index ([doc 06 §1.3](06-programming-surface-sysex-osc.md)),
  so on-disk and on-wire formats are insulated — this is an internal-representation change. Closes review
  item **B3** and the **C2** headroom concern.
- **Implementation finding (2026-05-30, from first-hand audit of `param_descriptor.h`):** the cost is
  **larger than the plan estimated**, because `ParamType` is *not* just a typedef — it is bit-packed.
  `ParamDescriptor` (`modulation/params/param_descriptor.h`) stores a param **plus up to three nested
  modulation sources** in **four 8-bit lanes of one `uint32_t data`**: low byte = the param
  (`getJustTheParam() = data & 0xFF`), next byte = source, next = source-of-source, top = source-of-source-
  of-source, with `0xFF` as the per-lane "absent" sentinel (`setToHaveParamOnly(p) = p | 0xFFFFFF00`,
  `isJustAParam() = (data & 0x0000FF00) == 0x0000FF00`). Widening params to 16 bits therefore requires
  **re-packing `ParamDescriptor` into a `uint64_t`** (four 16-bit lanes, `0xFFFF` sentinels) and rewriting
  every mask/shift in that file and its call sites — *not* just `using ParamType = uint16_t;`. This is the
  concrete meaning of the in-code warning at `param.h:62` ("some things might also depend on this being
  exactly uint8_t"). **PatchSource** (the source enum sharing those lanes) must also stay ≤ 8 bits *or*
  the lanes widen too — interacts with the 32-source bitmask ceiling (doc 02 §4.2). Plan the widening as:
  (1) re-pack `ParamDescriptor` to 64-bit lanes; (2) flip the `ParamType` typedef; (3) fix array/switch
  fallout; (4) run the `param.cpp` name round-trip self-check + unit tests. Still preset/SysEx-safe.

---

*Add new ADRs below as decisions are ratified. Reference them by number (ADR-NNN) from the plan docs.*
