# 07 — Groovebox Removal & Repurposing

> **Goal of this document.** Define exactly *what* of the Deluge's groovebox/DAW surface we
> **remove**, *what* we **repurpose**, and *what* we **keep**; prove (against the voice-engine
> survey in [codebase-01](research/codebase-01-voice-engine.md) and the groovebox survey in
> [codebase-06](research/codebase-06-groovebox-surface.md)) that the synth audio path is
> independent of the clip/song/playback machinery; enumerate the *real* couplings that have to be
> cut or stubbed; and lay out a **two-stage strategy** — a non-destructive runtime "Synth Mode"
> first, physical deletion + resource reclamation second — that maps onto the phases in
> [08 — Roadmap & Phasing](08-roadmap-and-phasing.md).
>
> See also: [00 — Vision & Scope](00-vision-and-scope.md) ("focused performance synth, no
> groovebox"), [01 — Platform Constraints](01-platform-constraints.md) (RAM/flash/CPU budgets we
> are reclaiming), [02 — Voice & Modulation Architecture](02-voice-and-modulation-architecture.md)
> (the path we are protecting).

---

## 0. TL;DR

| | |
|---|---|
| **Thesis** | The Deluge's synth voice path (`SoundInstrument → Sound → Voice → VoiceUnisonPart → VoiceUnisonPartSource`) is a **self-contained DSP graph**. The groovebox (clips, song, arranger, kits, audio tracks, sampler-as-DAW, stem export) sits **upstream** of it as the *thing that calls `noteOn`/`noteOff` and ticks params*. Removing the groovebox is therefore mostly a matter of (a) supplying note events and a clock from a tiny "synth runtime" instead of from clips, and (b) severing a *small, enumerable* set of coupling points where `Sound` reaches *back up* into timeline/song objects. |
| **Strategy** | **Stage A (non-destructive, Phase 0):** add a boot-time/global **Synth Mode** that bypasses and hides the groovebox UI, instantiates exactly one `SoundInstrument` + its `ParamManager`, drives it from keyboard/MIDI/arp, and proves the audio path runs with no `Clip`/`Song`/`Arrangement` participation. Zero deletions; fully revertable; this is the *correctness proof* for everything else. **Stage B (destructive, Phase 6):** physically delete clip/arranger/kit/audio-track/stem-export code, slim `Song` into a globals/Patch document, reclaim flash + the large SDRAM/heap structures, and collapse `ModelStack`. |
| **Risk class** | The dangerous parts are **shared singletons** (`currentSong`, `playbackHandler`, `view`, `uiTimerManager`), the **on-disk XML format** (presets are nested *inside* song files and reference clip/kit structure), and the **preset/favourites browser** (built on the file/instrument-clip browser stack). These get *stubbed*, not deleted, in Stage A. |

---

## 1. The dividing line: "voice path" vs "groovebox surface"

From the voice-engine survey ([codebase-01](research/codebase-01-voice-engine.md)) and the HARD
CONTEXT, the **audio-producing core** is:

```
SoundInstrument            // an Instrument that is a Sound (synth patch)
  └─ Sound                 // the patch: 2 sources, 2 mods, 4 envs, 4 LFOs, patcher/mod-matrix, FX tail
       └─ Voice[]          // drawn from the GLOBAL static pool kNumVoicesStatic = 24
            └─ VoiceUnisonPart[ ≤8 ]
                 └─ VoiceUnisonPartSource[ kNumSources = 2 ]
```

* `src/deluge/processing/sound/sound.{h,cpp}` — the `Sound` patch + per-block render.
* `src/deluge/processing/sound/sound_instrument.{h,cpp}` — `Sound` wearing the `Instrument` hat.
* `src/deluge/processing/source.{h,cpp}`, `src/deluge/modulation/patch/patcher.{h,cpp}` — sources + mod matrix.
* `src/deluge/dsp/**` — oscillators, filters, FX (the reuse list in [00](00-vision-and-scope.md)).

The **groovebox surface** (the thing we are removing) is everything that *organises time and
arrangement* around that core. From [codebase-06](research/codebase-06-groovebox-surface.md):

* **Clips & playback** — `model/clip/instrument_clip.cpp` (**170 KB**), `clip.h` (`Clip : public
  TimelineCounter`, `clip.h:46`), `audio_clip.h:35`, `clip_instance.h:28`,
  `playback/playback_handler.cpp` (**117 KB**).
* **Song / arranger** — `model/song/song.cpp` (**199 KB**, `Song final : public TimelineCounter`,
  `song.h:103`), `playback/mode/arrangement.cpp` (`Arrangement final : public PlaybackMode`,
  `arrangement.h:27`), `gui/views/arranger_view.cpp` (109 KB), `session_view.cpp` (156 KB).
* **Grid/note editor** — `gui/views/instrument_clip_view.cpp` (**284 KB**, the largest view),
  `automation_view.cpp` (129 KB), `timeline_view.*`; note model `model/note/note_row.cpp`
  (**156 KB**, `NoteRow`/`NoteVector`), `note.h:23` (`Note : public Positionable`).
* **Kits & drums** — `Kit final : public Instrument, public GlobalEffectableForClip` (`kit.h:34`,
  80 KB), `Drum : public virtual Voiced` (`drum.h:44`) + `model/drum/*`, and the audio drum
  `SoundDrum` (`processing/sound/sound_drum.*`, which **is a `Sound`**).
* **Audio tracks/clips & sampling-as-DAW** — `AudioClip final : public Clip` (`audio_clip.h:35`,
  52 KB), `AudioOutput : public Output` (`processing/audio_output.h`), recording via
  `model/sample/sample_recorder.*`.
* **Stem/arrangement export** — `processing/stem_export/stem_export.cpp` (43 KB,
  `StemExport`, `stem_export.h:29`) bouncing clips/tracks/drums to WAV.

> Citations to specific lines should be cross-checked against
> [codebase-06](research/codebase-06-groovebox-surface.md) and
> [codebase-01](research/codebase-01-voice-engine.md), which carry the file:line ledger for these
> objects; this doc references files by path + symbol where an exact line is load-bearing.

---

## 2. REMOVE / REPURPOSE / KEEP

Legend for the **Action** column:
**REMOVE** = ultimately deleted in Stage B (hidden/bypassed in Stage A).
**REPURPOSE** = the mechanism survives but is re-pointed at synth/performance use.
**KEEP** = unchanged or only lightly touched; it is part of the synth identity.

### 2.1 Sequencing & arrangement

| Surface | Primary files | Action | Rationale / disposition |
|---|---|---|---|
| **Step sequencer & note/grid editor** | `gui/views/instrument_clip_view.cpp` (284 KB), `model/note/note.h:23`, `note_row.cpp` (156 KB), `note_vector.*` | **REMOVE** | A sequencer is the defining groovebox feature. The *grid hardware* is repurposed (§2.6); the *note-timeline data model* and its editor go. `NoteRow::processCurrentPos` (`note_row.h:178`) → `playNote` is the current timed-`noteOn` source and is replaced by keyboard/MIDI/arp (§3). |
| **Automation editor** | `gui/views/automation_view.*` | **REMOVE** | Automation is per-clip param recording over a timeline. Performance param motion comes from LFOs/envelopes/MPE/the mod matrix, not recorded lanes. |
| **Song / Session view** | `gui/views/session_view.cpp` (156 KB), `model/song/song.cpp` (199 KB) | **REFACTOR-to-slim** (not delete) | `Song` is the document root: `ClipArray sessionClips/arrangementOnlyClips` (`song.h:189-190`), `Section sections[]` (`song.h:222`), tempo/clock, scale/key, reverb. Per the brief, the right move is to **slim `Song` into a Patch/Performance document** keeping the outputs list (`firstOutput`, `song.h:192`), tempo/clock, scale/key, reverb, `chordMem` (`song.h:436`), and the off-clip param store `backedUpParamManagers` (`song.h:196`). Do this **last** — *hundreds* of sites reference `currentSong`, and `voice.cpp`/`sound.cpp` `#include "model/song/song.h"`. |
| **Arranger view & Arrangement** | `gui/views/arranger_view.cpp` (109 KB), `playback/mode/arrangement.*` (`arrangement.h:27`), `model/clip/clip_instance.*` (`clip_instance.h:28`, stored in `ClipInstanceVector` on `Output::clipInstances`, `output.h:88`) | **REMOVE** | Linear arrangement of clip instances is pure DAW. Every `Output` carries an arranger lane (`clipInstances`) that gets trimmed off `Output` too. No replacement. |
| **Clips (instrument)** | `model/clip/instrument_clip.cpp` (170 KB), `clip.h:46` | **REMOVE** (after the param-store refactor; stubbed in Stage A) | `InstrumentClip` (`instrument_clip.h:48`) holds `NoteRowVector noteRows` (`instrument_clip.h:120`) and, as a `TimelineCounter`, the live `ParamManagerForTimeline paramManager` (`timeline_counter.h:51`) that feeds the patcher. In Synth Mode the param manager moves onto the instrument (§3.2) using machinery that **already exists** (`backedUpParamManagers`), so the clip becomes vestigial, then deleted. |
| **Clips (audio)** | `model/clip/audio_clip.*` | **REMOVE** | Audio clips are a DAW concept (a sample placed on a timeline lane). The *sample-as-oscillator* source survives (it lives in the voice path, not in `AudioClip`). |

### 2.2 Instruments that are not synths

| Surface | Primary files | Action | Rationale / disposition |
|---|---|---|---|
| **Kits & drums** | `Kit` (`kit.h:34`, 80 KB), `Drum` (`drum.h:44`) + `model/drum/*`, `processing/sound/sound_drum.*` | **REMOVE** *or* **REPURPOSE** | A `Kit` is a *container of `Drum`s laid out on grid rows* (`Drum* firstDrum`, `kit.h:148`) — a groovebox abstraction. Note: `SoundDrum` **is a `Sound`**, so the *synth engine* underneath a drum is exactly the engine we keep; only the kit/row *container* + multi-`Drum` plumbing go. **Open option (from the brief):** repurpose `Kit`'s multi-`Sound` ownership into a layer/split/multitimbral "rack" (Virus multi-mode) — see [00 open questions](00-vision-and-scope.md) and [08](08-roadmap-and-phasing.md). Either way it proves the voice engine is indifferent to drum-vs-melodic. |
| **MIDI / CV instruments** | `model/instrument/midi_instrument.*`, `cv_instrument.*` | **KEEP** (MIDI), **OPTIONAL** (CV) | A focused performance synth still benefits from MIDI-thru/learn (KEEP). CV-out as a *non-sequenced* live output can stay if cheap; otherwise defer. |
| **Audio tracks / `AudioOutput`** | `model/output.*` subtree, `AudioOutput` | **REMOVE** | Recording live input onto timeline lanes is DAW behaviour. Live **audio input as an oscillator/source** (`Input` osc type, vocoder/ring carrier) lives in the voice path and is **KEEP**. |

### 2.3 Sampling & export

| Surface | Primary files | Action | Rationale / disposition |
|---|---|---|---|
| **Sampling-as-DAW** (record clip from input, resample mix) | `model/sample/sample_recorder.*`, resample path in `playback_handler.*` | **REMOVE** | Recording *into clips* is groovebox. |
| **Sample *playback as oscillator*** (one-shot, looped, granular, wavetable from SD) | `dsp/sample/*`, `model/sample/sample.*`, `SampleHolder` in the voice path | **KEEP** | This is a *sound source*, not a DAW feature; it is core to a Virus/Iridium-class synth. Sample/wavetable *import* (load a WAV from SD into a source) stays. |
| **Stem / arrangement export** (bounce clips → WAV) | `processing/stem_export/stem_export.cpp` (43 KB, `stem_export.h:29`) | **REMOVE** | `StemExport` iterates outputs/clips/drums and depends on paired flags `Clip::exportStem`/`activeIfNoSoloBeforeStemExport` (`clip.h:172-173`), `Output::exportStem` (`output.h:97-98`), `NoteRow::exportStem` (`note_row.h:129-130`). Remove those flags **with** it. (A future "render my live performance to WAV" is a *different, optional* feature — out of scope here.) |
| **Sample browser / WAV load UI** | `gui/ui/browser/sample_browser.*` | **KEEP** (re-pointed) | Needed to load samples/wavetables into oscillators. Re-pointed from "place sample on timeline" to "load sample into source slot". |

### 2.4 Synth core — KEEP (this is the product)

| Surface | Primary files | Action |
|---|---|---|
| **Sound / Voice path** | `processing/sound/sound.*`, `processing/source.*`, `processing/voice/voice.*`, `voice_unison_part*.*` | **KEEP** |
| **Patcher / mod matrix / patch cables** | `modulation/patch/patcher.*`, `patch_cable_set.*`, `modulation/params/*` | **KEEP** |
| **Envelopes / LFOs** | `modulation/envelope.*`, `modulation/lfo.*` | **KEEP** |
| **Filters** | `dsp/filter/*` (ladder, SVF, HP ladder) | **KEEP** |
| **Per-Sound + global FX** | `dsp/` EQ/delay/reverb/mod-fx/distortion/stutter/compressor | **KEEP** (delay/reverb tempo-sync → clock is **repurposed**, §2.6) |
| **DX7 / 6-op FM engine** | `dsp/dx/*` | **KEEP** |
| **MIDI follow / learn / MPE** | `io/midi/*`, MPE expression dims X/Y/AT | **KEEP** |
| **MIDI clock I/O** | `io/midi/midi_engine.*`, clock in `playback_handler.*` | **REPURPOSE** (§2.6) — keep as a *clock source/sink* for LFO/arp/delay sync, drop its role as transport-for-the-sequencer. |

### 2.5 Arpeggiator — KEEP (and promote)

| Surface | Primary files | Action |
|---|---|---|
| **Arpeggiator** | `modulation/arpeggiator.*` | **KEEP / PROMOTE** |

The arp is the **one piece of "sequenced time" that belongs in a performance synth** (cf. Virus
Ti arp, Hydrasynth arp). Crucially it already runs as a *note-event generator that the synth
consumes* — the same interface the synth runtime will use (§3.1). It needs a **clock** but **not**
a `Clip`. We keep it and lean on it harder (it becomes the primary built-in rhythmic engine).
Note: recent work already exists to *bake* an arp into notes ("Flatten Arp", commit `95621cf9`) —
in a no-groovebox world that specific feature loses its target (no clip to bake into) and is
**REMOVE**d, while the live arp stays.

### 2.6 The pad grid, clock, performance view, favourites — REPURPOSE

| Surface | Primary files | Repurposed to |
|---|---|---|
| **8×16 RGB pad grid** | `hid/display/*`, `gui/views/*` pad handling, `io/midi/sysex` for pads | The synth's **primary performance UI** ([01](01-platform-constraints.md): "lean on the pad grid"). Reassign pads from "sequencer steps" to: keyboard/isomorphic layout, scene/morph snapshots, mod-matrix quick-routing, FX scene toggles, arp pattern selection, parameter "scenes". |
| **Keyboard view** | `gui/views/keyboard/*` (`keyboard_screen`, layouts: isomorphic, in-key, drum→repurpose, chord) | **KEEP + PROMOTE to default view.** This is already a playable, non-clip way to drive `noteOn`/`noteOff`. It becomes the home screen of Synth Mode. |
| **Transport clock / tempo** | `playback/playback_handler.*`, `model/sync.*`, MIDI clock | **REPURPOSE** as a *free-running clock* that drives **LFO sync, arp rate, delay/mod-fx tempo-sync** only — *not* a sequencer playhead. Tap-tempo + MIDI-clock-in/out kept; "play/record clips" semantics dropped. |
| **Performance view** | `gui/views/performance_session_view.*` | **REPURPOSE** as the **macro/morph performance surface** (assign params to pad columns/rows, gold-knob morphs), divorced from "session of clips". This is the single most groovebox-shaped UI that is *worth keeping the shape of*. |
| **Favourites / preset browser** | `gui/ui/save/*`, `gui/ui/load/*`, `storage/*` | **REPURPOSE** as a pure **patch browser** (load/save `Sound` presets), decoupled from "load instrument into clip slot". High-risk because today it is entangled with the instrument-clip browser (§4.3). |
| **Scale / root note** | `model/scale/*`, scale handling in `Song` | **REPURPOSE/KEEP** — scale + root move from `Song` into `SynthGlobals`; still used by keyboard view + arp. |

---

## 3. Dependency / coupling analysis

> **Claim to prove (from [codebase-01](research/codebase-01-voice-engine.md)): the synth audio
> path is independent of clip/song/playback objects.** It is *almost* true — the DSP graph never
> needs a `Clip` to make sound — but `Sound`/`Voice` reach *up* into a handful of timeline/song
> abstractions for params, timing, and identity. Those are the cuts.

### 3.1 Where note events originate (the upstream boundary — easy)

Note events enter the synth through a narrow API on `Sound`/`SoundInstrument`. The brief
enumerates **exactly three callers** of `noteOn` today (codebase-06 §2):

1. **Sequencer:** `InstrumentClip::processCurrentPos` (`instrument_clip.h:58`) →
   `NoteRow::processCurrentPos` (`note_row.h:178`) → `playNote` → `SoundInstrument`. **REMOVE.**
2. **Live keyboard/pad/MIDI:** `MelodicInstrument::offerReceivedNote`/`receivedNote`
   (`melodic_instrument.h:46-50`), `beginAuditioningForNote` (`melodic_instrument.h:68`), flowing
   into `MelodicInstrument::sendNote(ModelStackWithThreeMainThings*, ...)`
   (`melodic_instrument.h:36`) → `Sound::noteOnPostArpeggiator` (`sound.cpp:1850`). **KEEP.**
3. **Arpeggiator:** embedded on the *instrument* (`Arpeggiator arpeggiator`,
   `melodic_instrument.h:88`), ticked by `doTickForwardForArp` (`output.h:150`). **KEEP & promote.**

**Disposition.** This is the clean seam, and the decisive evidence the audio path is
upstream-agnostic: caller (2) **already exists and is clip-independent in spirit** — `noteOn`
doesn't care who calls it. In Synth Mode we keep callers (2)+(3) and never instantiate (1). *No
change to `Sound`'s note API is required.* The one wrinkle: the auditioning entry points take a
`ModelStack*`/`ModelStackWithThreeMainThings*` and need a `ParamManager` — which is the next point.

### 3.2 `ParamManager` / `ParamManagerForTimeline` (the real coupling — moderate)

The patch params that feed the `Patcher` live in a **`ParamManager`**; the synth path uses
**`ParamManagerForTimeline`**. Today it is **owned by the `InstrumentClip`** via the
`TimelineCounter` interface (`ParamManagerForTimeline paramManager`, `timeline_counter.h:51`), and
a `Sound` is handed a pointer to it through the `ModelStack` on every render/tick.

**Key finding (de-risks the whole plan):** an *instrument-owned, clip-less* param store **already
exists** in the codebase. `Song` maintains `OrderedResizeableArrayWithMultiWordKey
backedUpParamManagers` (`song.h:196`) of `struct BackedUpParamManager { ModControllableAudio*
modControllable; Clip* clip; ParamManager paramManager; }` (`song.h:80-84`), with accessors
`getBackedUpParamManagerForExactClip` / `getBackedUpParamManagerPreferablyWithClip` /
`backUpParamManager` (`song.h:299-304`). There is `Output::getParamManager(Song*)` (`output.h:173`),
`setupWithoutActiveClip(ModelStack*)` (`output.h:119`), and
`ensureAllInstrumentsHaveAClipOrBackedUpParamManager` (`song.h:340`). This is exactly how
*hibernating / clip-less* instruments keep their patch today. So Synth Mode's param ownership is a
**migration + simplification of an existing mechanism**, not green-field — the `BackedUpParamManager.clip`
key simply becomes `nullptr`/instrument-keyed.

Couplings to cut/stub:

* **Ownership.** `ParamManagerForTimeline` is "for timeline" because it supports *automation
  interpolation over a clip's length*. The synth still needs the param store + per-block
  interpolation, but **not** the clip-length/loop context. Stage A: park the patch's params in
  `backedUpParamManagers` keyed to the instrument (clip = `nullptr`), reached via
  `Output::getParamManager`/`setupWithoutActiveClip` — *no new type yet*. Stage B: introduce a
  leaner `ParamManagerForSynth` (drop automation-node storage) and retire the timeline variant.
* **`getCurrentPos` / playhead reads.** Automation lookups call into the `TimelineCounter` for
  "where are we in the clip". Stub via the `SynthTimelineCounter` (§3.3) to return a stable/looping
  value (or feed the free-running clock if a param wants tempo phase). Confirm against the
  automation read path in `modulation/params/param_collection*.cpp`.

### 3.3 `ModelStack` assumptions (pervasive but mechanical)

`ModelStack` / `ModelStackWithThreeMainThings` / `...WithTimelineCounter` /
`...WithModControllable` (`model/model_stack.*`) is the context object threaded through *every*
mod/param/voice call (verified pervasive in codebase-06 §2). Its layers assume the presence of:
`Song`, a `TimelineCounter` (the playing clip), a `ModControllable`, and a `ParamManager`. Song
already provides `setupModelStackWith...` helpers (`song.h:381-386`).

Couplings (now confirmed against the tree):

* `Sound`, `Voice`, `Patcher`, and the param tick path all consume a populated `ModelStack`.
  Concretely, `Sound::noteOnPostArpeggiator` reads
  `getArpSettings((InstrumentClip*)modelStack->getTimelineCounterAllowNull())`
  (**`sound.cpp:1927`**) — i.e. it *casts the timeline counter to `InstrumentClip`* to fetch arp
  settings. And `Sound` writes its params back via
  `modelStack->song->backUpParamManager(this, (Clip*)modelStack->getTimelineCounterAllowNull(), …)`
  (**`sound.cpp:3244`**). These two casts are the load-bearing `Sound`→clip couplings.
* The class also forward-declares `Clip`, `TimelineCounter`, `ParamManagerForTimeline`, `Kit`,
  `GlobalEffectableForClip` (**`sound.h:41-48`**) and `voice.cpp`/`sound.cpp` `#include`
  `instrument_clip.h`, `song.h`, `playback_handler.h` (codebase-06 §2) — so the kept DSP has
  *source-level* dependencies on the removed layer.
* **`TimelineCounter`** (`timeline_counter.h:28`) is the interface a `Clip` implements to answer
  "current pos / length / last-processed-pos" and to hold the `ParamManagerForTimeline`
  (`timeline_counter.h:51`). `Sound` queries it for arp settings, LFO/sync phase, and automation
  position.

**Disposition.**
* **Stage A (stub):** provide a **`SynthTimelineCounter`** — a tiny `TimelineCounter`
  implementation backed by the free-running clock (monotonically increasing pos, fixed loop length,
  no notes). The synth runtime builds a `ModelStack` (via `Song::setupModelStackWith...`,
  `song.h:381-386`) populated with the slimmed `Song`/`SynthGlobals`, the `SynthTimelineCounter`,
  the single `SoundInstrument` as `ModControllable`, and the instrument-owned `ParamManager` from
  `backedUpParamManagers`. **No `Sound`/`Voice` signatures change.** The two `sound.cpp` casts above
  must resolve: the `(InstrumentClip*)` arp-settings cast (`sound.cpp:1927`) is the sharpest gotcha
  — in Synth Mode the arp settings must come from the *instrument's* arp (`melodic_instrument.h:88`),
  not a clip, so this read is repointed at the instrument's `ArpeggiatorSettings`. This is the
  keystone of the proof: if the voice path renders correctly fed by a *fake* timeline counter and a
  slimmed song, it is genuinely decoupled.
* **Stage B (simplify):** collapse the `ModelStack` layers — remove `TimelineCounter` from the
  hot path, replace `Song*` with `SynthGlobals*`, drop `...WithTimelineCounter` variants. This is
  a large mechanical refactor (every call site), gated behind Stage A's proof.

### 3.4 `Sound` reaching into `Song` / `currentSong` (sync, tempo, sidechain, voice culling)

`Sound` and the playback/sync code read globals:

* **`currentSong`** (`model/song/song.*`, the global singleton) for tempo, swing, scale,
  global mod depth, and master sample-rate/sync constants.
* **`playbackHandler`** (`playback/playback_handler.*`) for `isPlaying`, current tick, and
  swing/sync — used by **LFO sync, arp, and tempo-synced delay/mod-fx**.
* **`SIDECHAIN`** patch source: the global sidechain/compressor envelope (driven today by the
  song's sidechain-send mechanism) — `dsp/compressor/*`, sidechain in `Sound`.
* **`cpuDireness` / voice culling** (`processing/engines/audio_engine.*`): the global voice pool
  and load-adaptive culling read the *aggregate* across all sounds.

**Disposition.**
* Tempo/swing/scale/global-mod → move into **`SynthGlobals`**; in Stage A keep a `Song` instance
  alive but treat it as *just* this globals bag (don't load/play clips into it).
* `playbackHandler->isPlaying/getTick` → keep `playbackHandler` as the **clock**, but its "play"
  state now means "the free-running clock is running", and sync sources read tick/phase from it
  (this is exactly the §2.6 repurpose).
* **SIDECHAIN** source: keep — re-point its trigger from "another track's output" to a chosen
  source (an env follower on input, an LFO, or a manual gate). Cheap.
* Voice culling: **unchanged** — it already operates on the global static pool independent of
  clips. With one instrument + arp the pool is *under*-subscribed, so culling rarely fires; this
  is a net CPU win, see [01](01-platform-constraints.md).

### 3.5 Audio engine top loop (who calls `render`)

`AudioEngine` (`processing/engines/audio_engine.*`) iterates the song's outputs/instruments and
calls each instrument's `renderOutput`/`render`, mixing into the master buffer; it also services
the global FX, the metronome, and recording. Today its iteration source is `currentSong`'s output
list.

**Disposition.** In Synth Mode `AudioEngine` iterates a **one-element list** (the single
`SoundInstrument`) + master FX. The render contract per instrument is unchanged. The metronome,
clip-record, and resample branches are **bypassed** in Stage A and **deleted** in Stage B.

### 3.6 Coupling ledger (summary)

| Coupling | Where (file:line) | Stage A action | Stage B action |
|---|---|---|---|
| Note events from clip playback | `NoteRow::processCurrentPos` (`note_row.h:178`) → `Sound::noteOnPostArpeggiator` (`sound.cpp:1850`) | Don't call; use kbd/MIDI/arp (callers 2+3) | Delete clip callers |
| `Sound` casts TLC → `InstrumentClip` for arp settings | `sound.cpp:1927` | Repoint to instrument arp (`melodic_instrument.h:88`) | Same, formalized |
| `Sound` backs up params via `song->backUpParamManager((Clip*)tlc,…)` | `sound.cpp:3244` | Key by instrument, clip=`nullptr` (`song.h:80-84,299-304`) | Drop the clip arg |
| Param store owned by clip | `timeline_counter.h:51` (clip's `ParamManagerForTimeline`) | Use existing `backedUpParamManagers` (`song.h:196`) + `Output::getParamManager` (`output.h:173`) | New `ParamManagerForSynth`, retire timeline PM |
| Automation/playhead reads | `param_collection` ↔ `TimelineCounter::getPos` (`timeline_counter.h:28`) | `SynthTimelineCounter` stub | Remove from hot path |
| `ModelStack` requires Song+TLC | `model/model_stack.*`; `Song::setupModelStackWith...` (`song.h:381-386`) | Populate with shims | Collapse `...WithTimelineCounter` layers |
| `currentSong` global reads | tempo/scale/swing/reverb (`song.h:205-220,224-225,400-411`) | Slim `Song`, keep as globals bag | Replace `Song*` with `SynthGlobals*` |
| `playbackHandler` transport | `playback_handler.h:53` (sync/tempo phase) | Keep as free-running clock | Strip PlaybackMode dispatch + record-to-clip |
| `sound.cpp`/`voice.cpp` `#include` clip/song/playback | codebase-06 §2 | Keep slimmed `Song`/`PlaybackHandler` so includes resolve | Cut includes after Song slim |
| SIDECHAIN trigger source | `Sound` sidechain | Repoint trigger | Same, formalized |
| AudioEngine iterates outputs | `audio_engine.cpp` (`currentSong->renderAudio()`) | Iterate 1-element list | Delete clip/record/metronome branches |

---

## 4. Risks & gotchas

### 4.1 Shared singletons (highest churn risk)
`currentSong`, `playbackHandler`, `view`, `uiTimerManager`, and the global `AudioEngine` state are
referenced from *hundreds* of sites. **Do not delete them in Stage A.** Keep them constructed but
"empty/idle": one `Song` acting as a globals bag, `playbackHandler` as a clock, `view` switched to
the keyboard/performance UI. Premature deletion turns a clean feature flag into a thousand-site
compile break and destroys the revert path. (This is the central reason for the two-stage plan and
mirrors the "prove independence before deleting" sequencing in
[08 — Roadmap & Phasing](08-roadmap-and-phasing.md).)

### 4.2 Storage / on-disk format (correctness + migration risk)
Presets are **not** standalone today: a synth patch is serialized as a `<sound>`/`<instrument>`
element that lives *inside* the song XML and *references* clip/kit structure (rows, param
automation, clip-owned `ParamManager`). See `storage/*`, `model/song/song.cpp` serialize/deserialize
and the instrument serialize path.

Gotchas & plan:
* **Reading** old songs must keep working long enough to *extract* presets, even after the
  groovebox is gone. Stage A: full read path stays (we still construct a `Song`). Provide an
  **"import patch from old song"** that pulls just the `Sound` + its `ParamManager` out.
* **Writing**: introduce a **standalone synth-patch format** (a `Sound` + a `ParamManagerForSynth`,
  no clip/row/automation wrappers). The existing per-`Sound` serialize code is reusable; what gets
  dropped is the clip/automation envelope around it.
* SysEx: the JSON-over-SysEx (`smsysex`) + DX7 cartridge sysex paths are independent of clips and
  are **KEEP**; verify they don't assume a `Clip` context when applying params.

### 4.3 Favourites / preset browser entanglement (UX-breaking if rushed)
The load/save browser (`gui/ui/load/*`, `gui/ui/save/*`) is built on the file browser stack and is
coupled to "load an instrument **into a clip slot**" and to instrument-type switching (synth ↔ kit
↔ MIDI). Removing kits/clips can break the browser's type-switch and slot-assignment logic.
* Stage A: **repoint** the browser to load a `Sound` into the *single* `SoundInstrument` (no slot),
  hide kit/audio entries, keep favourites as a flat patch list.
* Watch for the browser pre-loading/streaming logic that assumes a clip exists to host the loaded
  instrument; stub the "assign to clip" step.

### 4.4 Arp / sync depend on the clock, not on clips (don't sever too much)
When ripping out playback, it's easy to also kill the **tick/phase** that arp, synced LFOs, and
tempo-synced delay rely on. The clock (`playbackHandler` tick + `model/sync.*`) is **KEEP/REPURPOSE**.
Acceptance test for Stage A: synced delay and an LFO set to a musical division must track tap-tempo
with *no clip playing*.

### 4.5 The global voice pool is shared (a feature, not a bug)
`kNumVoicesStatic = 24` is global across all instruments. With one instrument this is pure upside
(more polyphony headroom for the single patch), but any code that *assumes multiple instruments
compete* for the pool (fair-share culling heuristics in `audio_engine`) should be reviewed so a
single instrument can actually use the whole pool. Verify the `maxVoiceCount` (default 8) per-Sound
cap is *raisable* now that nothing else contends.

### 4.6 `SoundDrum` is a `Sound` (an asset, watch the include graph)
Because `SoundDrum : Sound`, deleting the kit/drum layer must not delete shared `Sound` code by
accident. In Stage B, peel off `Kit`/`Drum`/`SoundDrum` **after** confirming nothing in the
kept synth path includes them transitively (grep `sound_drum.h`, `kit.h` includers).

---

## 5. Phased strategy (maps to [08 — Roadmap & Phasing](08-roadmap-and-phasing.md))

### Stage A — Runtime "Synth Mode" (NO deletions) — Phase 0
**Objective:** boot into one playable synth with the groovebox bypassed; prove the audio path is
independent (doc 08 Phase 0: *"device boots into a single synth … groovebox UI is unreachable but
code still compiles"*). Everything is behind a flag and fully revertable.

1. **Add a global mode flag** `g_synthMode` (boot setting / community feature toggle).
2. **Boot path:** when set, after init, instantiate one `SoundInstrument` + one runtime-owned
   `ParamManagerForTimeline`; set `view` to the keyboard view as home; do **not** create
   clips/sections/arrangement.
3. **`SynthTimelineCounter` + `SynthGlobals` shims** (§3.3/§3.4): populate `ModelStack` so
   `Sound`/`Voice`/`Patcher` run unchanged.
4. **Route note events** from keyboard + MIDI-in + arp into `Sound::noteOn/Off` only.
5. **Repoint the clock** (§2.6): tap-tempo/MIDI-clock drive arp + synced LFO/delay; no playhead.
6. **Hide groovebox UI**: gate session/arranger/automation/clip views behind `!g_synthMode`.
7. **Repoint the preset browser** (§4.3) to load a `Sound` into the single instrument.
8. **Acceptance tests:**
   * Plays notes from keyboard + MIDI with full patch (filters, mod matrix, FX) — *no `Clip`
     instantiated* (assert/verify via debug count of live `Clip`s == 0).
   * Arp runs; synced delay + synced LFO track tempo with nothing "playing".
   * Load/save a patch; load a *legacy song* and extract its synth patch.
   * Voice culling + `cpuDireness` behave with the single instrument under load.

**Exit criterion:** the synth makes music with the groovebox fully bypassed and zero clip/song
*content*. This is the independence proof that gates Stage B.

### Stage B — Physical deletion + resource reclamation — Phase 6
**Objective:** delete the dead surface and reclaim flash/RAM/CPU. The brief's
**feasibility-ordered removal sequence** (codebase-06 §5) is the spine here — `Clip :
TimelineCounter` and the clip-owned `ParamManager` are load-bearing, so order matters. Steps are
leaf-first so each deletion compiles before the next; the `ModelStack`/`Song` collapse is last
because it touches the most call sites.

1. **Finish Enabling Refactor A** (instrument-owned `ParamManager`): promote the Stage-A
   `backedUpParamManagers` (clip=`nullptr`) usage to the canonical store; verify `sound.cpp:3244`
   no longer needs a `Clip*`.
2. **Finish Enabling Refactor B** (live `TimelineCounter` + `ModelStack`): make the
   `SynthTimelineCounter` the sole path; `sound.cpp:1927` reads arp from the instrument.
3. **Sever the sequencer note source** (caller 1): delete `InstrumentClip`/`NoteRow` `noteOn`
   emission entirely.
4. **Delete UI views:** `arranger_view`, `instrument_clip_view`, `automation_view` (after
   cannibalizing keyboard/pad-input + per-pad colour helpers + chord-stamp), `audio_clip_view`,
   clip/timeline bases; repurpose `session_view` grid; keep `performance_view`.
5. **Remove playback modes** (`session.*`, `arrangement.*`, `playback_mode.*`); slim
   `PlaybackHandler` to clock-only (`playback_handler.h:53`); strip metronome/clip-record/resample
   from `AudioEngine`.
6. **Delete clip/note models:** `AudioClip`, `InstrumentClip`, `Clip` base + arrays/instances/minders,
   `note/*`; remove `Output::clipInstances` (`output.h:88`); `Kit`/`Drum`/`SoundDrum` (after §4.6
   check) unless repurposed; `AudioOutput`.
7. **Remove `stem_export`** + paired flags on `Clip`/`Output`/`NoteRow` (§2.3).
8. **Collapse `ModelStack` + slim `Song`** (§3.3/§3.4): remove `TimelineCounter` from the hot path;
   `Song*` → `SynthGlobals*`; drop `...WithTimelineCounter` variants; cut the
   `instrument_clip.h`/`song.h`/`playback_handler.h` includes from `voice.cpp`/`sound.cpp`. Largest
   mechanical change — **do last**.
9. **Introduce `ParamManagerForSynth`** and retire the timeline param manager.
10. **Finalize standalone patch format** (§4.2); keep a one-way **legacy-song → patch importer**.
11. **Reclaim resources** (quantify against [01 — Platform Constraints](01-platform-constraints.md)):
   * **Flash:** large UI views (session/arranger/automation/clip editor) and serialization for
     clip/arrangement/kit are sizable `.text` — biggest single reclaim.
   * **SDRAM/heap:** clip/note vectors, per-clip `ParamManager` backups, audio-clip sample
     streaming buffers, the arrangement structures — these were the heavy 64MB-SDRAM consumers;
     freeing them buys headroom for *more oscillators / longer wavetables / bigger reverb*
     (the actual product goals in [00 — Vision & Scope](00-vision-and-scope.md)).
   * **CPU:** removing the per-tick sequencer/automation evaluation and multi-output mixing loop
     frees cycles for the synth DSP and reduces `cpuDireness`-driven voice culling.

**Sequencing note:** the two *enabling refactors* (A: instrument-owned `ParamManager`; B: live
`TimelineCounter`) come **first** — they are mostly built already (§3.2) and unblock every later
deletion. UI dies before models; models before the `ModelStack`/`Song` collapse, which is last
because it touches the most call sites. Each step compiles and boots before the next, preserving
the "always playable" rule from [08 — Roadmap & Phasing](08-roadmap-and-phasing.md).

---

## 6. What this buys us (tie-back)

Removing the groovebox is not just subtraction — it is **budget transfer**. Every megabyte of
SDRAM and every percent of CPU recovered from clips/arrangement/automation/audio-tracks is
re-spent on the things in [00 — Vision & Scope](00-vision-and-scope.md): more simultaneous
oscillator architectures, deeper unison, larger wavetables, richer FX, and the Virus-Ti-class
polyphony the global voice pool can now fully serve. The two-stage plan ensures we **never ship a
half-deleted, non-bootable** firmware: Stage A is a reversible feature flag that *already plays*,
and Stage B only removes what Stage A has already proven we don't need.

---

### Cross-links
* [00 — Vision & Scope](00-vision-and-scope.md)
* [01 — Platform Constraints](01-platform-constraints.md)
* [02 — Voice & Modulation Architecture](02-voice-and-modulation-architecture.md)
* [08 — Roadmap & Phasing](08-roadmap-and-phasing.md)
* Research: [codebase-01 — Voice Engine](research/codebase-01-voice-engine.md),
  [codebase-06 — Groovebox Surface](research/codebase-06-groovebox-surface.md)
