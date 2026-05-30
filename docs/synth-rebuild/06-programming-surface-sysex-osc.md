# 06 — Programming Surface: Preset Format, SysEx & OSC

> Part of the [Synth Rebuild plan](README.md). See also
> [00 — Vision & Scope](00-vision-and-scope.md),
> [01 — Platform Constraints](01-platform-constraints.md),
> [02 — Voice & Modulation Architecture](02-voice-and-modulation-architecture.md),
> [05 — Performance UX (7-seg)](05-performance-ux-7seg.md),
> [08 — Roadmap & Phasing](08-roadmap-and-phasing.md).
> Evidence base: [`research/codebase-07-io-preset-sysex.md`](research/codebase-07-io-preset-sysex.md).

## 0. Why this document exists

A Virus-Ti-class performance synth lives or dies by its **programming surface**: the
total set of ways a player, an editor app, a DAW, or a controller can *observe and change*
every parameter, and by the **patch format** that persists those parameters. On a unit
with a 4-digit 7-segment display, the on-device deep-edit surface is necessarily narrow
(encoders + the 8×16 RGB pad grid; see [05](05-performance-ux-7seg.md)), so the *external*
surface — SysEx and OSC, driven by a host editor/librarian — is the primary deep-edit path.

The crucial finding from the recon: the Deluge already ships **almost all** of the plumbing
we need, and the right move is to **reuse it, not reinvent it**:

- A **format-agnostic tag-tree serializer** with **two backends** — XML (preset files) and
  JSON (the SysEx transport) — driven by *one* writer/reader API
  (`storage/Serializer.cpp`, `storage/JSONSerializer.cpp`, brief §1.1).
- A **JSON-over-SysEx protocol** (`smSysex`) with a real frame envelope, session
  multiplexing, request/reply correlation, and a sanctioned 7→8 binary packer
  (`storage/smsysex.cpp`, `util/pack.h`, brief §2).
- A **stable `(Kind, index) ↔ file-string` param table** (`modulation/params/param.cpp`:
  `paramNameForFile`/`fileStringToParam`) that *already* names every param identically in
  presets and would name them identically over SysEx/OSC (brief §3).
- The **model-stack / auto-param write path** that MIDI-follow already uses, so external
  writes inherit automation + patching semantics for free (brief §4.1).
- Precedent for ingesting foreign byte-stream patch formats (DX7 cartridge import, brief §5)
  and for streaming device state *outward* (HID screen/pad mirroring, brief §6).

This document:

1. Documents the **existing** preset serialization and JSON-over-SysEx protocol (ground truth).
2. Designs a **Parameter Protocol** — real-time get/set, full patch dump/load, mod-matrix &
   per-source config — as **new verbs** in the *existing* `smSysex` dispatcher over the
   *existing* param-ID space. No new command byte, no new wire format.
3. Designs an **OSC mapping** over the same address space, with bundling/throttling for live
   use, via a host-side bridge (the device has no UDP).
4. Specifies the **patch FORMAT** for the focused synth: versioned, forward/back-compatible,
   with a concrete migration path from current synth presets.
5. Sketches a **minimal external editor/librarian** (Web MIDI), the approach the repo already
   hints at via the JSON-over-SysEx file protocol.

**Design rule throughout: one source of truth for addressing.** A parameter is named the
same way in XML, in SysEx, and in OSC, all derived from the existing
`(Kind, index) ↔ file-string` table. We never hand-maintain three parallel tables.

---

## 1. Existing preset serialization

### 1.1 One schema, two backends (the key architectural gift)

The firmware has a **single tag-tree reader/writer interface** with two concrete backends
(brief §1.1):

| Backend | Files | Used for |
|---|---|---|
| **XML** | `storage/Serializer.cpp` (`XMLSerializer`) + `storage/Deserializer.cpp` | on-card preset files (`.XML`) |
| **JSON** | `storage/JSONSerializer.cpp` (`JsonSerializer`) + `storage/JsonDeserializer.cpp` | the SysEx transport body |

Both expose the *identical* writer API — `writeOpeningTag(name)`,
`writeOpeningTagBeginning/End`, `writeAttribute(name,value)`, `writeAttributeHex/HexBytes`,
`writeArrayStart/writeArrayEnding`, `writeTag`, `closeTag`, `reset`,
`closeFileAfterWriting` — and the matching reader API `readNextTagOrAttributeName()`,
`readTagOrAttributeValueInt/String()`, `match('{')`, `exitTag()`. So **the same logical
patch tree can be emitted as XML (to a file) or JSON (over SysEx) with no schema change.**

A `memoryBased` mode on the FileWriter (`storage_manager.cpp:958`, `:1029`) targets a RAM
buffer instead of the card — this is exactly what the SysEx JSON replies use (`jWriter` in
`smsysex.cpp`). **Consequence we exploit everywhere below:** a "dump this patch" verb can run
the *existing* `Sound::writeToFile` tree through the JSON backend into a RAM buffer and ship
it over SysEx, with zero new serialization code.

Streaming, not DOM: the reader never builds a tree (SDRAM is precious). This matters for the
new format (§4) — every field must be parseable in document order with bounded lookahead.

### 1.2 What a synth patch actually contains

A `.XML` synth preset (a `SoundInstrument`) is written by `Sound::writeToFile`
(`sound.cpp:4135`), read by `Sound::readFromFile` (`:3206`), with params split out via
`Sound::writeParamsToFile` (`:4027`) / `readParamsFromFile` (`:3190`) and per-source state
via `Sound::writeSourceToFile` (`:3588`). Verified attribute and tag inventory (brief §1.2):

| Group | Concrete tags/attributes |
|---|---|
| identity / mode | `mode`, `polyphonic`, `voicePriority`, `maxVoices` |
| osc / source | `oscillatorSync`, `transpose`, `type`, `num`, `fileName`, `path`, `loopMode`, `reversed`, `timeStretchEnable`, `timeStretchAmount`, `linearInterpolation`, `retrigPhase`, `startSamplePos`/`endSamplePos`/`startLoopPos`/`endLoopPos`, `detune`, `cents`, `spread`, `czShape` |
| FM modulators | child tags `modulator1`, `modulator2`; `toModulator1` |
| mod-matrix amounts | `patchAmountFromSource`, `patchAmountFromSecondSource`, `controlsParam` |
| envelopes / LFOs | child tags `envelope1..4`, `lfo1..4` |
| unison | child tag `unison` |
| macros | child tags `modKnob(s)` (array `modKnobs`) |
| arp / MIDI out | child tags `arpeggiator`, `midiOutput`, attr `channel` |
| sample/WT ranges | child tags/arrays `sampleRange(s)`, `wavetableRange(s)`, `zone`; `rangeTopNote`, `noteForDrum` |
| DX7 | `dx7enginemode`, `dx7patch`, `dx7randomdetune` |
| sidechain | `sideChainSend` |
| **all param values** | inside `<defaultParams …>` as named attributes keyed by each param's **file-string** (§1.3) |

Critically (brief §1.2): **all continuous synth params live inside `<defaultParams>`** as
attributes whose name is the param's file-string; the **mod-matrix patch cables** serialize
under the source/patch structures (`patchAmountFromSource…`,
`modulation/patch/patch_cable_set.cpp`). Everything else above is structural
(enums/options/refs), not automation lanes.

### 1.3 The param-ID space — the addressing primitive

Everything downstream keys off the param model in `modulation/params/param.{h,cpp}`. A full
param address is **`(Kind, index)`** (brief §3.1). `enum class Kind` (`param.h:42`):

```
NONE, PATCHED, UNPATCHED_SOUND, UNPATCHED_GLOBAL, STATIC, MIDI, PATCH_CABLE, MPE, EXPRESSION
```

- **`Kind::PATCHED`** splits into `LOCAL_*` (~46 per-voice params: `LOCAL_VOLUME`,
  `LOCAL_OSC_A_VOLUME`, `LOCAL_LPF_FREQ`, `LOCAL_ENV_0_ATTACK`,
  `LOCAL_CARRIER_0_FEEDBACK`, …) and `GLOBAL_*` (~12: `GLOBAL_VOLUME_POST_FX`,
  `GLOBAL_LFO_FREQ_1/2`, `GLOBAL_DELAY_RATE/FEEDBACK`, `GLOBAL_ARP_RATE`). These are the
  patcher destinations a cable can target.
- **`UNPATCHED_SOUND` / `UNPATCHED_GLOBAL`** (~52: FX/EQ/arp/compressor/stutter, e.g.
  `UNPATCHED_STUTTER_RATE`, `UNPATCHED_BASS`, `UNPATCHED_SIDECHAIN_SHAPE`,
  `UNPATCHED_COMPRESSOR_THRESHOLD`; `UNPATCHED_START = 90` in `param.h:171`). Global/option
  params, not patch destinations.
- **`PATCH_CABLE`, `MPE`, `EXPRESSION`** model the matrix entries and per-note X/Y/Z.

The **string mapping** (`param.cpp`) is the backbone we reuse:

- `paramNameForFile(Kind, paramId)` → the **file-string** XML/JSON attribute name (~85 names:
  `volume, lpfFrequency, lpfResonance, hpfFrequency, env1Attack…env4Release, lfo1Rate,
  oscAVolume, oscBVolume, modulator1Amount, arpRate, arpGate, delayRate, delayFeedback,
  carrier1Feedback, …`). Implemented `constexpr` (`paramNameForFileConst`, `param.cpp:371`),
  public wrapper `param.cpp:695`.
- Inverse `fileStringToParam(Kind, name, allowPatched)` (`param.cpp:712`, `constexpr` core
  at `:698`) — a linear name match, *already exercised by the preset reader*.
- Value-semantics helpers an editor can lean on: `isParamBipolar` (`param.cpp:29` — true for
  any `PATCH_CABLE`, pan, pitch, pitch-bend), `isParamPan`, `isParamPitch` (`:43`),
  `isParamPitchBend` (`:57`), `getParamDisplayName` (`:252`), `getPatchedParamShortName`.

> **This `(Kind, index)` pair — serialized as a file-string — is the canonical address used
> by SysEx and OSC alike.** No new ID space is introduced; the table already round-trips
> presets and has a built-in self-consistency check (`param.cpp:732-741` round-trips every
> name through `fileStringToParamConst`).
>
> **`ParamType` widening ([ADR-002](decisions.md)):** the in-memory param index grows from `uint8_t` to
> `uint16_t` to hold doc 03's breadth. Because addressing here is by **file-string**, the SysEx/OSC wire
> format and on-card presets are **unaffected** — the widening is purely internal.

---

## 2. Existing JSON-over-SysEx protocol (`smSysex`)

The Deluge already speaks a structured host protocol over MIDI SysEx, used today for SD-card
file operations (the basis of the community web tools). We **extend** it; we do not replace
it.

### 2.1 Manufacturer ID + command envelope (`io/midi/sysex.h`)

- Deluge SysEx ID: **`F0 00 21 7B 01`** (`DELUGE_SYSEX_ID_BYTE0..3 = 0x00,0x21,0x7B,0x01`,
  `sysex.h:39-42`). Reuse this prefix; do not mint a new ID.
- Command byte (`enum SysexCommands`, `sysex.h:50-57`):
  `0=Ping` (reply Pong), `1=Popup`, `2=HID`, `3=Debug`, `4=Json` (request), `5=JsonReply`,
  `0x7F=Pong`. The new param protocol lives **entirely under command `4`/`5`** — no new
  command byte.

### 2.2 Frame layout (`docs/dev/SysExProtocolNotes.md`; `storage/smsysex.cpp`)

```
Request:  F0 00 21 7B 01 04 <msgId> {"<verb>":{…}}                F7
Reply:    F0 00 21 7B 01 05 <seq>   {"^<verb>":{…}} [0x00 <7→8-packed binary>] F7
```

- Reply header is built in `smSysex::startReply` (`smsysex.cpp:123-128`):
  `{0xF0,0x00,0x21,0x7B,0x01, JsonReply, getReplySeqNum()}`.
- `smSysex::startDirect` (`:116`) uses command `Json`(4) with seq 0 for **device-initiated**
  unsolicited messages — exactly the channel a change-notification stream (§3.6) needs.
- `sendMsg` appends `0xF7` and emits via `cable.sendSysex` (`:130-136`).
- **The JSON body is always a single-key object** (key order irrelevant); the reply key is
  the request verb prefixed with `^` (convention only). We keep this verbatim.

### 2.3 Session / msgId multiplexing (`smsysex.cpp:65-79`)

`<msgId>` packs **`session(4 bits) << 3 | seq(3 bits)`**: `SYSEX_MSGID_MASK 0x07`,
`SYSEX_SESSION_MASK 0x78`, `SYSEX_SESSION_SHIFT 3`, `MAX_SYSEX_SESSIONS 15`,
`SYSEX_MSGID_MAX 7`. The reply echoes the byte (`getReplySeqNum`) so a client correlates
request↔reply. A client **claims a session** with the `session` verb and receives a
`midBase/midMin/midMax` msgId range. This is the request/response + chunk-reassembly
primitive **we lean on heavily** for param get and dump chunking — and it means two hosts
(e.g. USB + DIN) can talk without collision by holding different sessions.

### 2.4 Dispatch + existing verbs (`smSysex::handleNextSysEx`, `smsysex.cpp:776-849`)

Incoming SysEx is queued (`sysexReceived` → `SysExQ`, `:767`) and **drained on the SD task**
(guarded on `currentlyAccessingCard`) — so verb handlers run **off the audio path**. The
**first JSON tag selects the verb**. The shipping verbs (all file ops) (brief §2.4):

| Verb | Request fields | Reply | impl |
|---|---|---|---|
| `session` | `tag` | `^session{sid,tag,midBase,midMin,midMax}` | `:711` |
| `ping` | – | `^ping` | `:751` |
| `open` | `write,path,date,time` | `^open{fid,size,err}` | `:225` |
| `close` | `fid` | `^close{fid,err}` | `:280` |
| `read` | `fid,addr,size` | `^read{fid,addr,size,err}` + `0x00` + packed | `:507` |
| `write` | `fid,addr,size` + `0x00` + packed | `^write{fid,addr,size,err}` | `:601` |
| `dir` | `offset,lines,path` | `^dir{list[…],err}` | `:421` |
| `delete`/`mkdir`/`rename`/`copy`/`move`/`utime` | path(s)+date/time | `^…{…,err}` | `:306–:970` |

`err` = FatFs `FRESULT` (0 = OK). **Block cap `blockBufferMax = 1024` B**
(`smsysex.cpp:31`); buffer headroom `sysexBufferMax = blockBufferMax + 256` (`:32`);
max **`MAX_OPEN_FILES = 4`** simultaneously open (`:35`, LRU-evicted). The new param verbs
(§3) chunk against this same 1024-B cap.

> **Backward-compat is free:** the JSON reader does `exitTag()` on any tag it doesn't
> recognize, so old firmware that lacks the new verbs simply ignores them; and new firmware
> that gets an unknown verb returns an error rather than crashing. New verbs are purely
> additive (brief §7 intro).

### 2.5 7→8 binary packing (`util/pack.h`) — the only sanctioned binary encoding

SysEx cannot carry bytes ≥ 0x80. The Deluge packs **7 data bytes preceded by one "hi-bits"
byte** holding their MSBs (encode loop `smsysex.cpp:580-597`; decode
`unpack_7bit_to_8bit` `:758-765`). A single **`0x00` byte separates the JSON header from the
packed binary tail** (`decodeDataFromReader` checks for it, `:758`). `util/pack.h` also has
`pack_8bit_to_7bit` and an RLE variant `pack_8to7_rle` (used by HID, §2.7). Properties:

- Deterministic length: `packed ≈ ceil(n/7)·8`; round-trips exactly.
- **Reuse verbatim** for the compact patch blob (§3.5b); never emit raw ≥ 0x80 bytes.

Real-time param traffic stays JSON-**text** (small, debuggable); only full patch dumps use
the packed-binary fast path.

### 2.6 Why this is the right substrate

- Already implemented, already exercised by the community editor → zero new transport risk.
- Self-describing JSON → forward-compatible (unknown keys ignored).
- `session`/`seq` already give request/response + chunking + multi-host isolation.
- Human-debuggable with a SysEx monitor — vital for a community project.
- Runs off the SD task, not the audio thread → audio-safe by construction.

Cost class: **cheap** for control traffic; **moderate** for full dumps (MIDI is 31.25 kbaud,
JSON text is ~3–5× a packed frame — hence the binary dump fast path).

### 2.7 Precedents we build on

- **DX7 cartridge import** (`storage/DX7Cartridge.{h,cpp}`, Pascal Gauthier's code, **GPLv3**,
  brief §5): `kSysexHeader = F0 43 00 09 20 00`, `kSysexSize = 4104` (32-voice),
  `kSmallSysexSize = 163` (single voice). `load()` validates start/end/length/checksum/ID and
  `unpackProgram` feeds the 6-op DX engine (`dsp/dx/`). This is the existing pattern for
  ingesting a foreign manufacturer's patch byte-stream — reuse its checksum/pack discipline
  for any bank-import verb, and **preserve the GPLv3 attribution**.
- **HID screen/pad mirroring** (`hid/hid_sysex.cpp`, command `0x02`, brief §6): already
  streams the OLED/7-seg framebuffer outward (`sendOLEDData`, `send7SegData`, delta + RLE,
  throttled by `sendBufferSpace()<512`). The lever for a remote UI and (with §3.7) for
  pushing **RGB pad colour/intensity** out so an editor mirrors the performance grid.

---

## 3. The Parameter Protocol (design)

All messages ride the **existing** `Json`/`JsonReply` command (§2.2) as **new verbs** added
to `smSysex::handleNextSysEx` (`smsysex.cpp:776`). Nothing about the frame, packing, session,
or seq handling changes. Verb names follow the brief's §7.1 recommendation (`pget`/`pset`/…)
so the community web-tool authors recognize the idiom.

### 3.1 Addressing scheme

A parameter address is the canonical `(Kind, index)` from §1.3, accepted two ways:

| Form | Wire | Resolves via |
|---|---|---|
| **Named** (preferred) | `"n":"lpfFrequency"` | `fileStringToParam(kind, name)` (`param.cpp:712`) |
| **Explicit** | `"k":<Kind ordinal>, "p":<index>` | direct |

When only `"n"` is given, kind is inferred by trying `PATCHED` then `UNPATCHED_SOUND`/
`UNPATCHED_GLOBAL` (the same precedence the preset reader uses). Per-source osc params (osc A
vs B) are already distinct names (`oscAVolume`/`oscBVolume`), so no separate source index is
needed for the patched set; structural per-source config uses an explicit `"s"` (§3.3).

The reply always **echoes both** `"n"` and `"k"/"p"` so a host can cache the mapping after
the first round-trip and never re-resolve.

### 3.2 Real-time get / set (the hot path)

**Get** (`pget`):
```json
{ "pget": { "n": "lpfFrequency" } }
{ "^pget": { "n":"lpfFrequency","k":0,"p":7,"val":1610612736,"norm":0.75,
             "min":0,"max":2147483647,"bipolar":0,"err":0 } }
```
- `val` = native int32 fixed-point Q-value (authoritative; identical to the hex in the XML).
- `norm` = 0..1 (or -1..1 if `bipolar`) convenience, computed from `isParamBipolar`
  (`param.cpp:29`).
- `min`/`max`/`bipolar` let an editor render without a hard-coded table.

**Set** (`pset`):
```json
{ "pset": { "n": "lpfFrequency", "val": 1610612736 } }
{ "^pset": { "n":"lpfFrequency","err":0 } }
```
A `norm` field may be sent instead of `val` for controller convenience; the device converts
using the same bipolar/curve knowledge it uses for the display.

**Batch set** (one MIDI message, applied in order — for editor "send changed" and OSC
bundles, §5.3):
```json
{ "pset": { "items": [ {"n":"lpfFrequency","val":…}, {"n":"lpfResonance","val":…} ] } }
```

**Bulk get** to populate a panel cheaply:
```json
{ "pget": { "all": 1 } }
{ "^pget": { "items":[ {"p":…,"val":…}, … ], "more":1, "err":0 } }
```
`"more":1` ⇒ the reply was truncated to the 1024-B frame cap; the host sends `pget` again
with the echoed session cursor to continue (same chunk idiom as `read`).

> **Critical implementation rule (brief §4.1, §7.3):** `pset` MUST route through the **same
> model-stack / auto-param path** MIDI-follow uses — `getModelStackWithParamFor{Synth,Kit,
> Audio}Clip` → the auto-param setter — so per-block interpolation
> ([01 §2](01-platform-constraints.md)), automation recording, patching, and the on-device
> display all follow exactly as if a gold knob moved. **Never poke the `ParamManager` array
> directly** — that bypasses interpolation (zipper noise) and desyncs automation.

### 3.3 Per-source & structural (non-automatable) config

Osc `type`, `oscillatorSync`, `czShape`, filter mode, `unison` count/detune/spread, LFO
shape, `retrigPhase`, `polyphonic`/`maxVoices` — these are enums/options stored as plain
tags, *not* `<defaultParams>` automation lanes (§1.2). They get a dedicated verb so the host
needn't know which fields are patched vs structural:

```json
{ "cfgset": { "f":"type",  "s":0, "v":5 } }      // source 0 osc type -> SAW
{ "cfgset": { "f":"lpfMode", "v":1 } }            // filter LPF mode
{ "cfgset": { "f":"unison.num", "v":4 } }
{ "cfgget": { "f":"type", "s":1 } }
```
`"f"` is a stable field name (the same tag names `Sound::writeToFile` emits, §1.2); `"s"` is
the source index (0..1, since `kNumSources=2`). Enum ordinals are device-native; the host
learns valid ranges from the capability descriptor (§3.7). Cost class **cheap**.

### 3.4 Mod-matrix (patch-cable) editing

The matrix is `PatchCableSet` (`modulation/patch/patch_cable_set.cpp`) — a sparse list of
`(source → destination, amount)`. Verbs mirror the brief's §7.1 `cget`/`cset` plus a delete
and a list:

```json
{ "cset":  { "src": 0, "dst":"lpfFrequency", "depth": 805306368 } }  // upsert
{ "cdel":  { "src": 0, "dst":"lpfFrequency" } }
{ "clist": {} }
{ "^clist":{ "cables":[ {"src":0,"dst":"lpfFrequency","depth":…}, … ], "err":0 } }
```
- `src` = `PatchSource` ordinal: `LFO_GLOBAL, LFO_LOCAL, LFO_GLOBAL2, LFO_LOCAL2,
  ENVELOPE_0, ENVELOPE_1, VELOCITY, NOTE, SIDECHAIN, RANDOM, AFTERTOUCH, X, Y` (HARD
  CONTEXT; `LFO_COUNT=4`, `kNumEnvelopes=4`, `kNumExpressionDimensions=3`).
- `dst` accepts a file-string or `(k,p)`; `depth` is signed/bipolar (always — cables are
  `isParamBipolar`, `param.cpp:30`).
- `cset` is **upsert** (create if absent, else update). Enforce the existing `PatchCableSet`
  max-cable cap and return an error if full. Takes effect at the next block boundary (the
  patcher reads cables per block). Cost class **cheap**.

A second-order cable (a source modulating *another cable's depth*) is addressed by making
`dst` itself a `PATCH_CABLE` param — the engine already models this via `PATCH_CABLE` kind
and `patchAmountFromSecondSource` (§1.2).

### 3.5 Full patch dump / load

Two representations, host's choice — both produced by running the *existing* serializer tree
through the JSON backend (§1.1):

**(a) JSON dump** (`pdump fmt=json`) — the entire patch as the **same tag tree**
`Sound::writeToFile` emits, rendered to a RAM buffer via the JSON backend (`memoryBased`
writer, `storage_manager.cpp:958`) and chunked over the session cursor. Human-diffable; this
*is* the patch document of §4, just in JSON form.

```json
{ "pdump": { "fmt":"json" } }
{ "^pdump":{ "fmt":"json","chunk":0,"more":1,"err":0 } { …partial patch tree… } }
```

**(b) Packed-binary dump** (`pdump fmt=bin`, brief §7.1) — the in-memory param image as a
7→8-packed `int32[]` in canonical **Kind-major param order**, for fast exact round-trips:

```json
{ "pdump": { "fmt":"bin" } }
{ "^pdump":{ "fmt":"bin","ver":1,"len":2048,"chunk":0,"more":1,"err":0 }
  0x00 <7→8-packed bytes…> }
```

**Load** is symmetric (`pload`): same `fmt`, chunked against the 1024-B cap. The device
buffers chunks keyed by the session cursor, validates `ver`/`len`, then **commits
atomically**: build a new `ParamManager` + cable set off to the side and swap under the audio
lock at a block boundary — **never mutate a live voice's params mid-render** (brief §7.3 +
[01 §2](01-platform-constraints.md)). Cost class **moderate** (one allocation + one pointer
swap), **never solo-ish** if done build-then-swap.

> This closes the gap the brief flags in §1.3: today there is **no "dump this patch as a
> blob" SysEx** — an editor must read/parse/rewrite the preset XML over the file protocol.
> `pdump`/`pload` make patch transfer first-class.

### 3.6 Change-notification stream (keep the editor in sync with hands-on edits)

So an editor mirrors gold-knob/automation moves made *on the device*, the host subscribes
(brief §7.1 `psub`):

```json
{ "psub": { "rate": 50 } }     // max msgs/sec, 0 = unsubscribe
// device → host, unsolicited, via startDirect (seq 0):
{ "^pchg": { "n":"lpfFrequency","val":… } }
```
Pushed through `startDirect` (`smsysex.cpp:116`, command `Json` seq 0). Coalesced per param
and rate-capped on the device so a fast knob sweep can't flood the bus. Cost class
**moderate**; off by default.

### 3.7 Capability / descriptor query (self-description = forward-compat)

So a host editor works against **any** firmware version with no hard-coded param table:

```json
{ "caps": { "what":"params","k":0 } }
{ "^caps":{ "fw":"…","proto":1,"k":0,
   "items":[ {"p":7,"n":"lpfFrequency","min":0,"max":2147483647,
              "bipolar":0,"disp":"LPF Freq","unit":"Hz"}, … ],
   "more":0,"err":0 } }
```
Fields come straight from existing helpers: `paramNameForFile`, `getParamDisplayName`
(`param.cpp:252`), `isParamBipolar`/`isParamPitch`/`isParamPan`. Sibling queries:
`caps what=sources` (PatchSource names), `caps what=cfg` (structural field names + enum
labels), `caps what=osc` (which `OscType`s this build supports — important because the
rebuild adds oscillator models incrementally; see
[03](03-sound-source-library.md)/[08](08-roadmap-and-phasing.md)). New params added in later
phases appear automatically. Cost class **cheap** (sent once at connect).

### 3.8 RGB-pad + display extensions (remote performance mirror)

Extend the existing HID command (§2.7) rather than adding a new one (brief §7.1 `hidpad`):

```json
{ "hidpad": { "pads":[ {"x":0,"y":0,"rgb":[255,80,0],"blink":1}, … ] } }
```
Lets an editor drive pad colour/intensity/blink to mirror the on-device
colour=family/intensity=value/blink=modulated scheme ([05](05-performance-ux-7seg.md)), and
read it back via the existing `request7SegDisplay`/`requestOLEDDisplay` sub-commands. Cost
class **cheap–moderate** (delta + RLE already exist, `hid_sysex.cpp`).

### 3.9 Verb summary

| Verb | Reply | Purpose | Cost |
|---|---|---|---|
| `pget` / `pget{all}` | `^pget` | rt get; chunked | cheap/mod |
| `pset` / `pset{items}` | `^pset` | rt set one/many (model-stack path) | cheap |
| `cfgset` / `cfgget` | `^cfg…` | structural enums/options | cheap |
| `cset` / `cdel` / `clist` | `^c…` | mod matrix (PatchCableSet) | cheap |
| `pdump` / `pload` | `^pdump`/`^pload` | full patch, json/bin, chunked, atomic | moderate |
| `psub` → `^pchg` | (startDirect) | change-notification stream | moderate |
| `caps` | `^caps` | self-description | cheap |
| `dxload` | `^dxload` | DX7 cartridge (reuse `DX7Cartridge::load`) | moderate |
| `hidpad` + HID display | (HID cmd) | remote pad/screen mirror | cheap/mod |

The shipping **file verbs** (`open/read/write/dir/…`, §2.4) are reused as-is by the librarian
(§6) for SD slot management — one vocabulary.

---

## 4. The patch FORMAT for the focused synth

The on-disk/over-wire patch stays the **existing tag-tree** through the **XML backend**
(§1.1) — streaming, battle-tested, human-inspectable, and already 90% of what we need — but
gains an **explicit version** and a **strict superset discipline** so old and new firmware
interoperate. The packed-binary form (§3.5b) is a *derived cache*, not the source of truth.

### 4.1 What changes vs. today

We do **not** redesign the schema; we extend `Sound::writeToFile`'s tree:

1. **Add a `<format>` element as the first child** so any reader knows the schema before
   parsing:
   ```xml
   <sound …>
     <format ver="2" minReader="1" engine="focus-synth"/>
     … (existing mode/source/defaultParams/… tree, §1.2) …
   </sound>
   ```
   - `ver` — schema version.
   - `minReader` — lowest reader version that loads this file *without data loss*; older
     readers seeing `minReader > self` warn and load best-effort.
   - `engine` — lets us hard-fork later (e.g. a distinct DX-style engine patch) without
     ambiguous parsing.
2. **Keep `<defaultParams>` and the patch-cable tags exactly as they are** — they already
   store raw values keyed by file-string, identical to the SysEx `val` (§3.2). One
   representation, three transports (XML attr, JSON `val`, OSC `/raw`).
3. **Add per-osc-model namespacing.** New oscillator models (supersaw extras, future
   Buchla-style complex osc, physical models — see [03](03-sound-source-library.md)) write
   their extra params under a `<model name="…">…</model>` child of the source, so they never
   collide with the base `type`/`transpose`/`cents` tags.
4. **Add a `<meta>` block** (`author`, `category`, `tags`, `color`) for the librarian and the
   on-device colour hint that maps to the grid browser ([05](05-performance-ux-7seg.md)).

The existing firmware already gates reader quirks on a `firmwareVersion` attribute; we are
**formalizing that practice**, not inventing it.

### 4.2 Forward / backward compatibility rules

1. **Unknown tags/attributes are skipped, not errored.** The streaming reader already calls
   `exitTag()` on anything unrecognized (§2.4) — we make it explicit policy. ⇒ old firmware
   loads new files, dropping fields it lacks.
2. **Unknown file-strings are skipped** with a counter surfaced in the load reply
   (`"dropped":N`). ⇒ an old build won't choke on a param a new build added.
3. **Never rename or repurpose an existing file-string.** New params **append** only. This is
   the cardinal rule — the whole scheme rests on stable names. Enforce with the existing
   round-trip self-check (`param.cpp:732-741`) plus a **CI guard** that the name set is
   append-only vs. the previous release.
4. **Defaults fill gaps.** A missing param loads its engine default, so adding a param never
   breaks old presets.
5. **`engine` mismatch is rejected explicitly** rather than mis-parsed.

### 4.3 Migration from current synth presets

Current presets have no `<format>` element. The loader treats *absence* as **legacy v0** and
migrates **in memory on load** — it does **not** rewrite the user's SD files:

| Legacy artifact | New target | Action |
|---|---|---|
| no `<format>` | `<format ver="0">` (synthetic) | detect → run migrator |
| `<defaultParams>` attrs | unchanged | already file-string keyed; no-op |
| `patchAmountFromSource…` cables | unchanged | already supported |
| `<modKnob(s)>` | `<macros>` (alias) | accept both names |
| per-source extras | `<model>` block | only when a model needs extras |

Because the *param values themselves already use file-strings* (§1.2), migration is mostly a
**no-op for the data** and only adds the version/meta envelope — a far lighter migration than
a typical format change. A patch re-serializes in v2 only when the user **saves**, so a
downgrade is always possible until first save, and the unchanged legacy reader still loads
anything we haven't saved over.

### 4.4 Binary cache (optional, for speed)

For instant patch-browse on the device, an optional SDRAM/sidecar holds the 7→8-unpacked
param image (the `pdump fmt=bin` payload). **Always regenerable from XML**, carries the same
`ver`; on mismatch it's discarded and rebuilt. Never the source of truth. Cost class
**cheap** read, **moderate** build.

---

## 5. OSC mapping (over the same address space)

OSC gives controllers, Max/PD/TouchOSC, and DAWs a friendly, float-based handle on the
*exact same* `(Kind, index)` / file-string / `PatchSource` model.

### 5.1 Transport (the honest part)

The RZ/A1L speaks **USB-MIDI + DIN-MIDI, no Ethernet/Wi-Fi** ([01 §1](01-platform-constraints.md)).
So OSC is **not native**; it is a **host-side bridge** that translates OSC ⇄ the §3 SysEx
verbs (brief §7.2):

```
[OSC client] --UDP/OSC--> [bridge (Web/Node/Max)] --Web MIDI / smSysex--> [Deluge]
```

The bridge is the *same* codebase as the librarian (§6); they share the encode/decode core.
This keeps the **firmware free of an OSC/UDP stack** (no spare CPU/RAM,
[01 §1](01-platform-constraints.md)) while still giving users a first-class OSC surface.
Document this clearly so nobody expects the Deluge to open a socket.

> The **address grammar below is transport-agnostic**: if a future hardware rev gains a
> network port, firmware could terminate OSC directly with no change to client patches. The
> grammar is the contract; the bridge is an implementation detail.

### 5.2 Address grammar (mirrors the file-string table 1:1, brief §7.2)

```
/deluge/param/<file-string>          f   (0..1 or -1..1)   → pset(norm)
/deluge/param/<file-string>/raw      i   (native int32)    → pset(val)
/deluge/param/<file-string>          (no args)             → pget, reply on same address
/deluge/cable/<src>/<dst>            f   (-1..1 depth)      → cset (upsert)
/deluge/cable/<src>/<dst>/del                              → cdel
/deluge/cfg/<field>                  i   (enum ordinal)    → cfgset
/deluge/voice/note                   ii  (note, vel)       → note on/off
/deluge/voice/expr/<note>/{x,y,z}    f                     → MPE X/Y/Z (Kind::EXPRESSION)
/deluge/patch/dump                   → /deluge/patch/data … (chunks)   → pdump
/deluge/patch/load                   s|b (json | base64-bin)           → pload
/deluge/caps/params                  → descriptor reply                 → caps
/deluge/dx7/load                     b   (4104 / 163-byte cartridge)    → dxload
```
- `<file-string>` is exactly `paramNameForFile(...)`, e.g.
  `/deluge/param/lpfFrequency`, `/deluge/param/oscAVolume`.
- `<src>` / `<dst>` use PatchSource names + dest file-strings, e.g.
  `/deluge/cable/lfo_global/lpfFrequency 0.4`.
- **Wildcards** work naturally because the grammar is hierarchical:
  `/deluge/param/*` → the bridge expands to a `pget{all}`.

### 5.3 Bundling & throttling (live-use correctness)

OSC/UDP can flood; MIDI is 31.25 kbaud. The **bridge** enforces (firmware never sees the
flood):

- **Coalescing** — per address, keep only the latest value within a flush window
  (5–10 ms). A 200-message knob sweep → ≤ ~2/flush.
- **Bundle → batch** — an OSC `#bundle` maps to a single `pset{items:[…]}` (§3.2), preserving
  atomic-ish application and saving SysEx framing.
- **Rate cap** — hard ceiling (e.g. 1 kB/s to the device) with newest-wins drop, so a
  misbehaving client can't stall the MIDI bus or starve the audio thread's MIDI service.
- **No echo storm** — device→bridge `^pchg` pushes (§3.6) are coalesced before emitting OSC,
  and the bridge suppresses echoing a value back to the client that just set it.

Cost class on-device **cheap** by construction.

### 5.4 OSC reply / query semantics

A query (address, no args) and `caps`/`dump` reply on the same address (or
`…/reply`), so OSC clients do classic request/response. Chunked dumps emit
`/deluge/patch/data <chunkIdx> <more> <string>` until `more=0`, reassembled by the client.

---

## 6. Minimal external Editor / Librarian (reference design)

The repo already hints at this: the JSON-over-SysEx **file** protocol (§2.4) exists precisely
so a host can browse/transfer SD content, and the community already ships Web-MIDI tools on
it. We extend it to a full editor.

### 6.1 Stack

- **Web MIDI API** in the browser (Chrome/Edge) — no install, cross-platform, lowest-friction
  for a community tool (same approach the existing Deluge web tools take).
- Pure client-side; optional small static host. State lives in the device + local files.
- The **OSC bridge** (§5) is the *same* app in "bridge mode" (a small Node + `webmidi` +
  `osc.js` process); the browser editor and the bridge share the transport core.

### 6.2 Architecture (3 layers, shared core)

```
┌────────────────────────────────────────────┐
│ UI layer (editor panels, librarian grid)    │  rendered from caps.* (no hardcoded params)
├────────────────────────────────────────────┤
│ Model: ParamModel (k,p,name,val,desc),      │  one source of truth, mirrors device
│  CableModel, CfgModel, PatchDoc (v2 tree)   │
├────────────────────────────────────────────┤
│ Transport core (SHARED):                     │
│  smSysex codec + 7→8 pack + session/seq mgr  │  ↔ Web MIDI
│  OSC codec (bridge mode)                     │  ↔ UDP
└────────────────────────────────────────────┘
```

### 6.3 The generated mapping table (the linchpin)

A single build step emits, from `param.{h,cpp}`, a JSON descriptor that **both** firmware
(`caps`, §3.7) and the editor consume — so they can never drift:

```
param.h/.cpp enums ──(generator)──►  deluge-params.json
  (paramNameForFile, getParamDisplayName, isParamBipolar/Pitch/Pan, Kind, PatchSource)
                                          │
                ┌─────────────────────────┼──────────────────────────┐
                ▼                          ▼                          ▼
        firmware caps.* reply      editor name⇄id table        OSC address table
```

The repo already generates code from declarative inputs — `g_menus.inc`,
`g_english.cpp`, `g_seven_segment.cpp` in `gui/menu_item/generate/` are generator output
(present in the working tree). Reuse that machinery to *also* emit `deluge-params.json`
(names, ids, display names, ranges, bipolar flags, PatchSource labels). **CI guard:** the id
↔ name set must be **append-only** vs. the previous release (enforces §4.2 rule 3), backed by
the existing round-trip self-check (`param.cpp:732-741`).

### 6.4 Editor flows

| Flow | Wire calls |
|---|---|
| Connect | claim `session`; `caps what=params/sources/cfg/osc` → build UI |
| Live edit a knob | coalesced `pset` (bipolar-aware via `isParamBipolar`) |
| Mirror on-device edits | `psub` → render `^pchg` |
| Edit mod matrix | `cset`/`cdel`, refresh via `clist` |
| Edit osc type / filter mode | `cfgset` |
| Snapshot from device | `pdump fmt=json` (chunked) → PatchDoc |
| Send patch to device | `pload` (build-then-swap on device) |
| Librarian: browse SD | existing `dir`/`open`/`read` (§2.4) on `/SYNTHS/` |
| Save to SD slot | `open(write)` + `write` v2 XML (§4) |
| Import DX7 bank | `dxload` (reuse `DX7Cartridge`, §2.7; honor GPLv3) |
| Offline edit | mutate PatchDoc, diff, push only changed params via `pset{items}` |

### 6.5 Librarian specifics

- **Local library** of v2 XML patches (File System Access API / download), with `<meta>`
  (author/category/tags/color) driving search/filter and the on-device patch colour hint.
- **Diff & morph** — because params are `(name, int32)`, two patches diff trivially; "morph
  A→B" (interpolate int32 per param, skip enums) is a cheap librarian feature that doubles as
  a **performance** tool (stream the morph as `pset{items}`).
- **Bulk migrate** — load a folder of legacy presets, run the §4.3 migrator client-side,
  re-save as v2, no firmware round-trip (the migrator is data-driven from the same table).

---

## 7. Phasing (slot into the roadmap)

Cross-ref [08 — Roadmap & Phasing](08-roadmap-and-phasing.md) Phase 5 ("Programmability").
Suggested intra-phase order:

1. **Generate `deluge-params.json`** from `param.{h,cpp}` (+ the existing generator
   machinery) and add the **read-only `caps`** verb. Lowest risk; immediately unblocks an
   editor. Cost: cheap.
2. **`pget`/`pset`** (route through the model-stack/auto-param path) + **`cfgset`/`cfgget`**.
   Real-time editing works. Cost: cheap.
3. **`cset`/`cdel`/`clist`** (mod matrix) + **`pdump`/`pload`** (json, then bin), with the
   atomic build-then-swap. Cost: moderate.
4. **v2 patch format** (`<format>`/`<meta>`/`<model>`) + legacy migrator + CI append-only
   guard. Cost: moderate.
5. **Web editor/librarian MVP** (caps-driven UI, live edit, SD browse, save).
6. **OSC bridge mode** + bundling/throttling + **`psub`** change-notification stream + the
   **`hidpad`** pad/screen mirror.

Each step is independently shippable and degrades gracefully (older firmware just exposes
fewer `caps`; older editors ignore newer params).

## 8. Risks & open questions

| Risk | Mitigation |
|---|---|
| MIDI bandwidth under live OSC | Bridge coalescing/rate-cap (§5.3); validate worst-case sweep |
| Atomic patch load vs. audio thread | Build-then-swap under block lock (§3.5); naive in-place load = torn `ParamManager` (solo-ish hazard) |
| Param write bypassing model-stack | **Mandate** the `getModelStackWithParamFor*` path (§3.2, brief §7.3) — direct pokes desync automation/patching |
| Bipolar/curve scaling drift | Source `bipolar`/curve from `isParamBipolar` etc. (§1.3) via `caps`, never hand-code in editor |
| File-string renumber/rename | CI append-only guard + existing round-trip self-check (`param.cpp:732`) |
| Two hosts at once (USB + DIN) | Separate `session`s (§2.3); confirm queue behavior with two inputs |
| 1024-B frame cap overruns | Chunk `pget{all}`/`pdump`/`pload` like `read`/`write` (brief §7.3) |

Open: do we expose `STATIC`/`MIDI`/`MPE` kinds over the param protocol, or only
`PATCHED`/`UNPATCHED_*` + `PATCH_CABLE` + `EXPRESSION`? (Lean: expose `EXPRESSION` for MPE
test, keep `STATIC` editor-internal.)

## 9. Source map (verify on implement)

| Concern | Where in tree |
|---|---|
| SysEx ID + command bytes | `io/midi/sysex.h:39-57` (`F0 00 21 7B 01`, `Json=4`/`JsonReply=5`) |
| JSON-SysEx protocol, dispatch, packing | `storage/smsysex.cpp` (`handleNextSysEx:776`, `startReply:123`, `startDirect:116`, cap `:31`, sessions `:65-79`, pack `:580/:758`) |
| 7→8 pack helpers | `util/pack.h` (`pack_8bit_to_7bit`, `unpack_7bit_to_8bit`, `pack_8to7_rle`) |
| Tag-tree serializers (XML + JSON, one API) | `storage/Serializer.cpp`, `Deserializer.cpp`, `JSONSerializer.cpp`, `JsonDeserializer.cpp`; memory writer `storage_manager.cpp:958/:1029` |
| Synth patch schema | `processing/sound/sound.cpp` (`writeToFile:4135`, `readFromFile:3206`, `writeParamsToFile:4027`, `writeSourceToFile:3588`) |
| Param ID ↔ name + semantics | `modulation/params/param.{h,cpp}` (`Kind` `param.h:42`, `paramNameForFile:695`, `fileStringToParam:712`, `isParamBipolar:29`, `getParamDisplayName:252`, round-trip check `:732`) |
| Mod matrix (cables) | `modulation/patch/patch_cable_set.cpp` |
| Param-set entry point (MUST reuse) | `getModelStackWithParamFor{Synth,Kit,Audio}Clip` + auto-param setter (via `io/midi/midi_follow.cpp`) |
| DX7 import (GPLv3) | `storage/DX7Cartridge.{h,cpp}` (`kSysexHeader`, `load`, `unpackProgram`), `dsp/dx/` |
| Screen/pad mirroring | `hid/hid_sysex.cpp` (cmd `0x02`; `sendOLEDData`, `send7SegData`) |
| Param/descriptor generator (reuse) | `gui/menu_item/generate/` (`g_menus.inc`, `g_english.cpp`, `g_seven_segment.cpp` = generator output) |
| Protocol notes | `docs/dev/SysExProtocolNotes.md` |

(Run `git grep -n` to pin lines that may have drifted; all structural claims here are
verified against `codebase-07-io-preset-sysex.md` and spot-checked against the live tree.)
