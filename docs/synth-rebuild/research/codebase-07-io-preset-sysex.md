# Codebase Brief 07 — Programming / Preset / IO Surface (SysEx, OSC, Preset Serialization)

Scope: how a patch is serialized, the existing JSON-over-SysEx file protocol, the 7→8 binary packing,
MIDI CC/MPE param addressing, DX7 cartridge import, the HID display/pad SysEx — and a recommended
external-editor programming surface (SysEx parameter protocol + OSC address space) that **reuses the
existing param-ID + JSON-SysEx system** rather than inventing a new one.

All file:line references are against the tree as investigated.

---

## 1. Preset serialization — tag tree via a format-agnostic Serializer

### 1.1 Two backends, one logical schema
The firmware has a single tag-tree reader/writer interface with **two concrete backends**:
- XML: `storage/Serializer.cpp` (`XMLSerializer`) + `storage/Deserializer.cpp`. On-card preset files
  are XML.
- JSON: `storage/JSONSerializer.cpp` (`JsonSerializer`) + `storage/JsonDeserializer.cpp`. Used by the
  SysEx transport.

Both expose the identical writer API — `writeOpeningTag(name)`, `writeOpeningTagBeginning/End`,
`writeAttribute(name,value)`, `writeAttributeHex/HexBytes`, `writeArrayStart/writeArrayEnding`,
`writeTag`, `closeTag`, `reset`, `closeFileAfterWriting` — and reader API
`readNextTagOrAttributeName()`, `readTagOrAttributeValueInt/String()`, `match('{')`, `exitTag()`.
So the same logical patch tree can be emitted as XML (file) or JSON (SysEx) with no schema change.
A `memoryBased` mode on the FileWriter (`storage_manager.cpp:958`, `:1029`) makes the writer target a
RAM buffer instead of the card — this is what the SysEx JSON replies use (`jWriter` in smsysex).

### 1.2 Sound/patch tag tree (`processing/sound/sound.cpp`)
Serialization entry points: `Sound::writeToFile` (`sound.cpp:4135`), `Sound::readFromFile`
(`:3206`), `Sound::writeParamsToFile` (`:4027`), `Sound::readParamsFromFile` (`:3190`),
`Sound::writeSourceToFile` (`:3588`). Concrete attributes (`writeAttribute("…")`):
`mode, polyphonic, voicePriority, maxVoices, oscillatorSync, transpose, type, num, fileName, path,
loopMode, reversed, timeStretchEnable, timeStretchAmount, linearInterpolation, retrigPhase,
startSamplePos, endSamplePos, startLoopPos, endLoopPos, sideChainSend, detune, cents, spread,
czShape, patchAmountFromSource, patchAmountFromSecondSource, toModulator1, controlsParam, channel,
dx7enginemode, dx7patch, dx7randomdetune, noteForDrum, rangeTopNote`. Child element tags
(`writeOpeningTag`): `modulator1, modulator2, unison, arpeggiator, midiOutput, modKnob(s),
envelope1..4, lfo1..4, sampleRange(s), wavetableRange(s), zone, defaultParams`. Arrays:
`modKnobs, sampleRanges, wavetableRanges`.

Critically, **all synth params live inside `<defaultParams …>`** as named attributes keyed by each
param's *file-string* (see §3). Patch cables (mod matrix) serialize under the source/patch structures
(`patchAmountFromSource`, `modulation/patch/patch_cable_set.cpp`).

### 1.3 Where saved & the gap
Synth presets are `.XML` files (e.g. `SYNTHS/…/<name>.XML`). There is **no "dump this patch as a
blob" SysEx today** — an external editor must use the file protocol (§2) to read the preset XML,
parse it, edit, and write it back. §7 proposes closing that gap with param verbs.

---

## 2. JSON-over-SysEx protocol (`smSysex`)

### 2.1 Manufacturer ID + command envelope (`io/midi/sysex.h`)
- Deluge SysEx ID: `F0 00 21 7B 01` (`SysEx::DELUGE_SYSEX_ID_BYTE0..3`, `sysex.h:39-42`).
- Command byte (`enum SysEx::SysexCommands`, `sysex.h:50-58`):
  `0=Ping, 1=Popup, 2=HID, 3=Debug, 4=Json (request), 5=JsonReply, 0x7F=Pong`. Universal
  Non-RT / Identity constants also defined (`0x7E`, `0x06`).

### 2.2 Frame layout (`docs/dev/SysExProtocolNotes.md`; `storage/smsysex.cpp`)
```
Request:  F0 00 21 7B 01 04 <msgId> {"<verb>":{…}} F7
Reply:    F0 00 21 7B 01 05 <seq>   {"^<verb>":{…}} [0x00 <7→8-packed binary>] F7
```
Reply header built in `smSysex::startReply` (`smsysex.cpp:123-128`):
`{0xF0,0x00,0x21,0x7B,0x01, JsonReply, replySeqNum}`. `startDirect` (`:116`) uses cmd `Json`(4) with
seq 0 for **device-initiated** unsolicited messages. `sendMsg` appends `0xF7` + `cable.sendSysex`
(`:130-136`). JSON body is always a single-key object so key order is irrelevant; the reply key is
the request verb prefixed with `^` (convention only).

### 2.3 msgId / session multiplexing (`smsysex.cpp:65-79`)
`<msgId>` = `session(4 bits) << 3 | seq(3 bits)`: `SYSEX_MSGID_MASK 0x07`, `SYSEX_SESSION_MASK 0x78`,
`SYSEX_SESSION_SHIFT 3`, `MAX_SYSEX_SESSIONS 15`, `SYSEX_MSGID_MAX 7`. The reply echoes the byte
(`getReplySeqNum`) so a client correlates request↔reply. Sessions are LRU-allocated; clients claim
one via the `session` verb and get back `midBase/midMin/midMax` to use as their msgId range.

### 2.4 Dispatch + verbs (`smSysex::handleNextSysEx`, `smsysex.cpp:776-849`)
Incoming SysEx is queued (`sysexReceived`→`SysExQ`, `:767-774`) and drained on the SD task (guards on
`currentlyAccessingCard`, so the file ops run off the audio path). The **first JSON tag selects the
verb**:

| Verb | Request fields | Reply tag | Reply fields | impl |
|---|---|---|---|---|
| `session` | `tag` | `^session` | `sid,tag,midBase,midMin,midMax` | `:711` |
| `ping` | – | `^ping` | – | `:751` |
| `open` | `write,path,date,time` | `^open` | `fid,size,err` | `:225` |
| `close` | `fid` | `^close` | `fid,err` | `:280` |
| `read` | `fid,addr,size` | `^read` | `fid,addr,size,err` + `0x00` + packed | `:507` |
| `write` | `fid,addr,size` + `0x00` + packed | `^write` | `fid,addr,size,err` | `:601` |
| `dir` | `offset,lines,path` | `^dir` | `list[{name,size,date,time,attr}],err` | `:421` |
| `delete` | `path` | `^delete` | `err` | `:306` |
| `mkdir` | `path,date,time` | `^mkdir` | `path,err` | `:336` |
| `rename` | `from,to` | `^rename` | `from,to,err` | `:381` |
| `copy` | `from,to,date,time` | `^copy` | `from,to,err` | `:952` |
| `move` | `from,to,date,time` | `^move` | `from,to,err` | `:970` |
| `utime` | `path,date,time` | `^utime` | `err` | `:667` |

`err` = FatFs `FRESULT` (0 = OK). `addr` = random-access file offset (impl `f_lseek`s if
`addr != fp->fPosition`, `:549`, `:645`). Block cap `blockBufferMax = 1024` B (`smsysex.cpp:31`);
max 4 simultaneously open files (`MAX_OPEN_FILES`, `:35`), LRU-evicted. The on-device state is tiny:
only the FID→open-file table and a directory-read cursor.

Example (from the doc): `{"open":{"path":"/SONGS/SONG004.XML","write":1}}` →
`{"^open":{"fid":2,"size":0,"err":0}}`.

### 2.5 7-bit ↔ 8-bit packing (`util/pack.h`)
SysEx can't carry bytes ≥0x80. Packing groups **7 data bytes preceded by one "hi-bits" byte** that
holds their MSBs (read-encode loop `smsysex.cpp:580-597`; write-decode `unpack_7bit_to_8bit`
`:758-765`). A single `0x00` byte separates the JSON header from the packed binary tail
(`decodeDataFromReader` checks for it, `:758`). `util/pack.h` also has `pack_8bit_to_7bit` and an RLE
variant `pack_8to7_rle` (used by HID, §6). This is the canonical Deluge binary-in-SysEx scheme — a
param-dump protocol (§7) must reuse it verbatim; never emit raw ≥0x80 bytes.

---

## 3. Parameter ID space — how params are named/addressed

### 3.1 Enums (`modulation/params/param.h`, 388 lines)
A full param address is **(Kind, index)**. `enum class Kind` (param.h):
`NONE, PATCHED, UNPATCHED_SOUND, UNPATCHED_GLOBAL, STATIC, MIDI, PATCH_CABLE, MPE, EXPRESSION`.
- `Kind::PATCHED` indices split into `LOCAL_*` (~46, per-voice: e.g.
  `LOCAL_VOLUME, LOCAL_OSC_A_VOLUME, LOCAL_LPF_FREQ, LOCAL_ENV_0_ATTACK, LOCAL_CARRIER_0_FEEDBACK`)
  and `GLOBAL_*` (~12: `GLOBAL_VOLUME_POST_FX, GLOBAL_LFO_FREQ_1/2, GLOBAL_DELAY_RATE/FEEDBACK,
  GLOBAL_ARP_RATE`).
- `UNPATCHED_*` (~52: FX/arp/EQ, e.g. `UNPATCHED_ARP_RATE, UNPATCHED_ARP_GATE`, compressor, stutter).

### 3.2 String mapping (`modulation/params/param.cpp`, 749 lines)
- `paramNameForFile(Kind, paramId)` → the **file-string** used as the XML/JSON attribute name
  (~85 names: `volume, lpfFrequency, lpfResonance, hpfFrequency, env1Attack…env4Release, lfo1Rate,
  oscAVolume, oscBVolume, modulator1Amount, arpRate, arpGate, delayRate, delayFeedback,
  carrier1Feedback, …`). Inverse: `fileStringToParam(...)`.
- Value-semantics helpers usable by an editor: `isParamBipolar, isParamPan, isParamPitch,
  isParamStutter, paramNeedsLPF, getParamDisplayName, getPatchedParamShortName`.

This `(Kind,index) ↔ stable file-string` table is the natural backbone for BOTH a SysEx param
protocol and an OSC address space — it already exists and is what presets serialize with.

---

## 4. MIDI control surface — CC / MPE / learn (no NRPN)

### 4.1 MIDI-follow CC↔param mapping (`io/midi/midi_follow.{h,cpp}`, cpp=1195)
The CC↔param assignment is **table-driven and user-editable**, NOT hard-coded. `midi_follow.h:65-68`:
```
std::array<uint8_t, kMaxMIDIValue+1>  ccToSoundParam;     // CC# → sound param id
std::array<uint8_t, kMaxMIDIValue+1>  ccToGlobalParam;    // CC# → global param id
std::array<uint8_t, …UNPATCHED_SOUND_MAX_NUM>  soundParamToCC;   // param → CC# (feedback)
std::array<uint8_t, UNPATCHED_GLOBAL_MAX_NUM>  globalParamToCC;
```
Unmapped slots = `MIDI_CC_NONE` (255). The map is persisted to `SETTINGS/MIDIFollow.XML`
(`#define MIDI_FOLLOW_XML`), loaded via `readDefaultMappingsFromFile`/`initDefaultMappings`, saved via
`writeDefaultMappingsToFile`. Direction helpers: `getCCFromParam(Kind,id)` (for feedback),
`midiCCReceived`→`handleReceivedCC` (incoming). Incoming CCs are applied through
`getModelStackWithParamFor{Synth,Kit,Audio}Clip` — i.e. the **auto-param/model-stack path**, so
automation and patching stay consistent. An editor can ship/override this XML.

### 4.2 Per-param learned MIDI (`modulation/midi/`)
`midi_param.{h,cpp}` (`MIDIParam` has a `uint8_t cc;`), `midi_param_collection`, `midi_param_vector`,
`midi_knob_array` store explicitly **learned** MIDI→param links, persisted in the preset. No NRPN
path here either (`MIDIParamCollection` has no NRPN handling).

### 4.3 LearnedMIDI + MPE (`io/midi/learned_midi.h`, 94 lines)
One binding = `{MIDICable* cable; uint8_t channelOrZone; uint8_t noteOrCC;}`. `channelOrZone` is
overloaded: 0–15 = channel; `MIDI_CHANNEL_MPE_LOWER/UPPER_ZONE` = MPE zone (`isForMPEZone()` when
≥16, `getMasterChannel()`); 18–36 signify CCs on channels 1–16+MPE (`IS_A_CC`). `MIDIMatchType{
NO_MATCH, CHANNEL, MPE_MEMBER, MPE_MASTER}`. **MPE is modeled here**, not via NRPN.

### 4.4 Expression in the engine (`io/midi/midi_engine.cpp`, 1085 lines)
Send/receive for `sendPitchBend`/`pitchBendReceived`, `sendChannelAftertouch` +
`sendPolyphonicAftertouch` (`case 0x0A` poly-AT) / `aftertouchReceived`, with MPE member-channel
routing (`kMIDIOutputFilterNoMPE`). These map to `Kind::MPE`/`Kind::EXPRESSION` (per-note X/Y/Z).

### 4.5 The ceiling
CC is 7-bit and only 128 numbers exist for ~150 params; **NRPN/RPN are not implemented as a param
surface**. Do not design a deep editor around CC/NRPN — high-resolution control needs the SysEx param
verbs in §7.

---

## 5. DX7 cartridge import (`storage/DX7Cartridge.{h,cpp}`)
Classic Yamaha DX7 bulk dump (Pascal Gauthier's code, **GPLv3**). `kSysexHeader = F0 43 00 09 20 00`
(`DX7Cartridge.h:33`); `kSysexSize = 4104` (32-voice cartridge = 6-byte header + 4096 packed + chksum
+ F7); `kSmallSysexSize = 163` (single voice, 155 data bytes, header `F0 43 00 00 01 1B`). `load()`
validates start/end/length/checksum/ID; `unpackProgram(idx)` extracts a voice into the 6-op DX engine
(`dsp/dx/`); `packProgram`/`saveVoice`/`exportSysexPgm` re-emit. Names via `getProgramName(s)`
(`128`-byte stride). The `dx7patch/dx7enginemode/dx7randomdetune` Sound attributes (§1.2) persist the
chosen voice. This is the existing precedent for ingesting a foreign manufacturer's patch format over
the byte stream — reuse its checksum/pack pattern for any new bank-import verb.

---

## 6. HID SysEx — mirror the screen & pads (`hid/hid_sysex.cpp`, 238 lines)
Command `0x02` (`SysexCommands::HID`). Sub-dispatch on `data[1]` (`hid_sysex.cpp:25`):
`0 = requestOLEDDisplay`, `1 = request7SegDisplay`, `2 = readBlock` (sends a file-cluster buffer).
OLED: `sendOLEDData` (768 B framebuffer, plain or RLE) + `sendOLEDDataDelta` (only changed rows,
throttled by `sendBufferSpace()<512`, `:87`); request sub-modes via `data[2]` (`0/1`=full,`2/3`=
register+stream for 2 s,`4`=swap display type). 7-seg: `send7SegData` packs `display->getLast()`
(5 packed bytes). All payloads use `pack_8bit_to_7bit`/`pack_8to7_rle` from `util/pack.h`. Replies use
the `F0 00 21 7B 01 02 <subtype> …` envelope. For the 7-seg unit this is the lever an external editor
uses to render a **richer remote UI** — and (with the proposed extension in §7) to drive RGB pad
colour/intensity for hands-on mapping.

---

## 7. RECOMMENDATION — external editor/librarian programming surface

Reuse the existing primitives: the JSON-over-SysEx envelope (§2.2), session multiplexing (§2.3), the
`(Kind,index)↔file-string` table (§3), the 7→8 packer (§2.5), and the model-stack auto-param write
path (§4.1). Two layers, both additive and backward-compatible (new verbs fall through `exitTag()` on
old firmware).

### 7.1 New SysEx "param" verbs (extend `smSysex::handleNextSysEx`, NOT a new command byte)
Param address = `{"n":"lpfFrequency"}` (file-string, resolved via `fileStringToParam`) or the explicit
`{"k":<Kind>,"p":<index>}`:

- `{"pget":{"n":"lpfFrequency"}}` → `{"^pget":{"n","k","p","val","norm","min","max","bipolar","err"}}`
  (`val` = native int32 fixed-point Q-value; `norm` = 0..1 convenience).
- `{"pset":{"n":"lpfFrequency","val":<int32>}}` → `{"^pset":{"n","err"}}`. Route through the SAME
  `getModelStackWithParamFor*Clip` path MIDI-follow uses, so automation/patching don't desync.
- `{"pdump":{}}` → `^pdump` JSON header + `0x00` + 7→8-packed `int32[]` in canonical Kind-major
  param order. `{"pload":{}}` + packed binary applies a whole patch atomically. **This is the
  patch-blob get/set missing today (§1.3).** Chunk like `read`/`write` to stay ≤1024 B/frame.
- `{"cget"/"cset":{"src":<source>,"dst":<param>,"depth":<int32>}}` for the mod-matrix patch cables.
- `{"psub":{"rate":N}}` → device streams `{"^pchg":{"p","val"}}` via `startDirect`(seq 0) on
  encoder/automation changes, so the editor stays in sync with hands-on tweaks.
- `{"hidpad":{…RGB…}}` extension to the HID command to set pad colour/intensity/blink remotely
  (precedent: §6 already streams pad/OLED state outward).
- `{"dxload":{}}` + packed 4104/163-byte DX7 blob → reuse §5 `DX7Cartridge::load`.

Why SysEx not CC/NRPN: carries full int32 values, sidesteps the 128-CC ceiling and the absence of
NRPN (§4.5), and gets free transport + session correlation + packing.

### 7.2 OSC address space (host-side bridge)
The device speaks USB-MIDI, not UDP, so OSC is best realized as a **host bridge app** that translates
OSC ⇄ the §7.1 SysEx verbs. Mirror the param table 1:1 — the address segment is exactly the
`paramNameForFile` string, so the editor, the preset XML, and OSC share one vocabulary:
```
/deluge/param/<file-string>        f  (0..1 normalized)   → pset(norm)
/deluge/param/<file-string>/raw    i  (native int32)      → pset(val)
/deluge/param/<file-string>        (query → pget reply on same address)
/deluge/cable/<src>/<dst>          f                       → cset
/deluge/voice/note   ii (note,vel) ; /deluge/voice/expr/<note>/{x,y,z} f   (MPE, §4.4)
/deluge/patch/dump                 b  (blob == pload payload)
/deluge/display/oled  (query→blob) ; /deluge/pads (query→blob, set via hidpad)  (§6)
/deluge/dx7/load                   b  (4104 / 163-byte cartridge — §5)
```

### 7.3 Pitfalls
- Param writes MUST use the model-stack/auto-param path (§4.1), never direct field pokes, or patching
  and automation desync.
- Respect the 1024-B block cap (§2.4); chunk `pdump`/`pload`.
- The 7→8 packer is the only sanctioned binary encoding (§2.5).
- Run all file/param verbs off the SD task as `handleNextSysEx` already does (audio safety).

---

## 8. Key files (quick index)
- Envelope/IDs: `io/midi/sysex.h`
- File protocol + packing + dispatch: `storage/smsysex.{h,cpp}`, `util/pack.h`
- Serializers (XML+JSON, shared API): `storage/Serializer.cpp`, `Deserializer.cpp`,
  `JSONSerializer.cpp`, `JsonDeserializer.cpp`; memory-based writer in `storage/storage_manager.cpp`
- Patch schema: `processing/sound/sound.cpp`
  (`writeToFile`/`readFromFile`/`writeParamsToFile`/`writeSourceToFile`)
- Param ID ↔ name: `modulation/params/param.{h,cpp}` (`paramNameForFile`, `fileStringToParam`, `Kind`)
- MIDI control: `io/midi/midi_follow.{h,cpp}` (CC table + `MIDIFollow.XML`), `io/midi/learned_midi.h`
  (MPE), `io/midi/midi_engine.cpp` (pitchbend/aftertouch), `modulation/midi/midi_param*.{h,cpp}`
- DX7 import (GPLv3): `storage/DX7Cartridge.{h,cpp}`, `dsp/dx/`
- Screen/pad mirroring: `hid/hid_sysex.cpp`
- Protocol doc: `docs/dev/SysExProtocolNotes.md`
