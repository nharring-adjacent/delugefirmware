# Codebase Recon 06 — Groovebox / Sequencer Surface (REMOVE vs REPURPOSE vs KEEP)

> Scope: `src/deluge/model/clip/`, `model/song/`, `model/instrument/` (Kit, MIDIInstrument, CVInstrument), `model/drum/`, `model/note/`, `playback/` (incl. `mode/` = session vs arrangement), `gui/views/`, `processing/stem_export/`.
>
> All class hierarchies, member fields, and coupling edges below are **verified from full source reads** of the relevant headers plus targeted greps into `sound.cpp` / `voice.cpp`. File:line citations are to the real tree.

---

## 0. Scale & file inventory (verified from `ls -la`)

The biggest files are the deepest coupling and the most code to delete/refactor.

| File | Size | Role |
|---|---|---|
| `model/song/song.cpp` | **199 KB** | Document root: owns clips, outputs, sections, arranger state, tempo, scale, reverb. The spine. |
| `model/clip/instrument_clip.cpp` | **170 KB** | Step-sequenced clip (note rows). Core sequencer. |
| `processing/sound/sound.cpp` | **192 KB** | The synth engine (KEEP). Currently `#include`s clip/song/playback — see §2. |
| `model/note/note_row.cpp` | **156 KB** | Per-row note storage + probability/iterance/euclid/MPE. Core sequencer. |
| `gui/views/instrument_clip_view.cpp` | **284 KB** | Piano-roll / step grid editor. Largest view. |
| `gui/views/session_view.cpp` | 156 KB | Clip-launch grid / song view. |
| `gui/views/automation_view.cpp` | 129 KB | Timeline automation lane editor. |
| `playback/playback_handler.cpp` | **117 KB** | Master transport/clock/sync (NOT pure groovebox — KEEP slim). |
| `gui/views/arranger_view.cpp` | 109 KB | Song/arrangement timeline editor. |
| `gui/views/view.cpp` | 103 KB | Shared non-timeline UI base (knobs, mod, display) — KEEP. |
| `playback/mode/session.cpp` | 98 KB | Session (clip-launch) playback mode. |
| `model/instrument/kit.cpp` | 80 KB | Drum-kit instrument (multi-drum). |
| `gui/views/performance_view.cpp` | 80 KB | Morph/macro pads — already a perf feature, KEEP/expand. |
| `model/clip/audio_clip.cpp` | 52 KB | Audio clip = looped/recorded sample on the timeline. |
| `processing/stem_export/stem_export.cpp` | 43 KB | Render clips/tracks to disk as stems. |
| `model/instrument/midi_instrument.cpp` | 44 KB | External MIDI-out instrument. |
| `model/instrument/melodic_instrument.cpp` | 32 KB | Base for pitched instruments. |
| `gui/views/audio_clip_view.cpp` | 29 KB | Audio-clip editor. |
| `processing/sound/sound_instrument.cpp` | 19 KB | The internal synth instrument (KEEP). |
| `processing/sound/sound_drum.cpp` | 7 KB | Per-pad synth/sample voice in a Kit (KEEP if Kit repurposed). |
| `model/instrument/cv_instrument.cpp` | 7 KB | CV/Gate-out instrument. |

---

## 1. What constitutes "the groovebox"

Five interlocking subsystems. None is independent: all hang off `Song` and the `Clip : public TimelineCounter` abstraction.

### (a) Step sequencing — `model/clip/instrument_clip.*`, `model/note/*`
- `InstrumentClip final : public Clip` (instrument_clip.h:48). Holds `NoteRowVector noteRows` (instrument_clip.h:120) and an embedded `ArpeggiatorSettings arpSettings` (line 102).
- `NoteRow` (note_row.h:99) owns `NoteVector notes`, per-row `paramManager` (line 143), `Drum* drum` (line 144), probability/iterance/fill, `sequenceDirectionMode`, and is the *engine that actually emits noteOn/noteOff* via `NoteRow::processCurrentPos` (line 178) → `playNote`/`playNextNote` (lines 245-248) → `SoundInstrument*` (note_row.h:251 references `check_for_note_still_sounding(... SoundInstrument* output)`).
- `Note : public Positionable` (note.h:23) — length/velocity/probability/iterance/fill/lift.
- Supporting: `NoteVector`, `NoteRowVector`, `CopiedNoteRow` (clipboard).
- This IS the step sequencer. **REMOVE**, but it is the current source of timed noteOn to the synth (§2).

### (b) Song / arranger — `model/song/song.*`, `playback/mode/arrangement.*`, `gui/views/arranger_view.*`
- `Song final : public TimelineCounter` (song.h:103) is the document root. Verified ownership:
  - `ClipArray sessionClips; ClipArray arrangementOnlyClips;` (song.h:189-190)
  - `Output* firstOutput;` + `Instrument* firstHibernatingInstrument;` (song.h:192-194) — the instrument list.
  - `OrderedResizeableArrayWithMultiWordKey backedUpParamManagers;` (song.h:196) — **the off-clip param store** (see §2).
  - `Section sections[kMaxNumSections];` (song.h:222), each with a `launchMIDICommand` (song.h:74) — clip-launch sections.
  - Tempo/clock state (`timePerTimerTickBig`, `insideWorldTickMagnitude`, swing) lines 205-220.
  - Scale/key state: `MusicalKey key`, `disabledPresetScales`, `ScaleMapper scaleMapper`, `userScaleNotes` (song.h:224-225, 467-468) — KEEP.
  - Reverb model + sidechain params (song.h:400-411) — KEEP.
  - Chord memory `chordMem[kDisplayHeight][MAX_NOTES_CHORD_MEM]` (song.h:436-437) — KEEP (live chord feature).
  - `masterTransposeInterval` / `transposeOffset` (song.h:424-431) — KEEP.
  - `std::array<SessionMacro, 8> sessionMacros` (song.h:260) — clip-launch/section macros; repurpose-able.
- `clip_iterators.h/.cpp` (in `song/`) — iterate the song's clips.
- `ClipInstance : public Positionable` (clip_instance.h:28) = a clip placed on the arranger timeline, stored in `ClipInstanceVector : public OrderedResizeableArrayWith32bitKey` (clip_instance_vector.h:23). These live on **`Output::clipInstances`** (output.h:88) — verified: every Output carries an arranger lane.
- `Arrangement final : public PlaybackMode` (arrangement.h:27) + `ArrangerView final : public TimelineView` (arranger_view.h:37). **REMOVE the whole arranger.**

### (c) Kits / drums — `model/instrument/kit.*`, `model/drum/*`
- `Kit final : public Instrument, public GlobalEffectableForClip` (kit.h:34): linked list `Drum* firstDrum` (kit.h:148), `ArpeggiatorForKit arpeggiator` (kit.h:38), kit-arp render (`setupAndRenderArpPreOutput`, kit.h:184).
- `Drum : public virtual Voiced` (drum.h:44): base + `GateDrum`, `MidiDrum`, `NonAudioDrum`, `DrumName` (in `model/drum/`). Each Drum embeds `ArpeggiatorForDrum arpeggiator` (drum.h:66). The **audio drum is `SoundDrum`**, which lives under `processing/sound/sound_drum.*`, NOT in `model/drum/` — confirming the model/drum dir is only the non-audio glue.
- Kit = "one clip, many one-shot lanes." **REMOVE drum-kit semantics; optionally REPURPOSE** Kit's multi-`Sound` ownership into a layer/split/multi rack.

### (d) Audio clips / audio tracks — `model/clip/audio_clip.*`, `gui/views/audio_clip_view.*`, `processing/audio_output.*`
- `AudioClip final : public Clip` (audio_clip.h:35): plays/records a `Sample` via `SampleHolderForClip sampleHolder` + `SamplePlaybackGuide guide` + `VoiceSample* voiceSample` (audio_clip.h:98-102), backed by an `AudioOutput` (`((AudioOutput*)output)->mode`, audio_clip.h:65). Looper/audio-track feature. **REMOVE** (the `Sample` subsystem stays for sample-based oscillators).
- `AudioClipView final : public ClipView, public ClipMinder` (audio_clip_view.h:26).

### (e) Clip launching / sessions — `model/clip/clip.*`, `playback/mode/session.*`, `gui/views/session_view.*`
- `Clip : public TimelineCounter` (clip.h:46). Pure clip-launch state (verified clip.h:165-199): `ArmState armState`, `LaunchStyle launchStyle`, `bool soloingInSessionMode`, `bool activeIfNoSolo`, `uint8_t section`, `LearnedMIDI muteMIDICommand`, plus stem-export fields `activeIfNoSoloBeforeStemExport`/`exportStem` (clip.h:172-173).
- `Session final : public PlaybackMode` (session.h:36): all the arm/quantized-launch logic (`armClipsToStartOrSoloWithQuantization`, `doLaunch`, `toggleClipStatus`, `soloClipAction`, session.h:40-114).
- `SessionView final : public ClipNavigationTimelineView` (session_view.h:44): the 8×16 clip grid, with a fully built **grid-render layer** (`gridRenderMainPads`, `gridRenderClipColor`, `gridRenderSidebar`, pulse/blink helpers `gridSelectClipForPulsing`, `kMaxProgressFull` etc., session_view.h:207-318). **REMOVE the launcher; REPURPOSE the grid-render scaffolding** (§3).

### Adjacent (in `gui/views/`, not strictly groovebox)
- `performance_view.cpp` (80 KB): morph/macro pads — **KEEP & expand** (already the right paradigm).
- `automation_view.cpp` (129 KB): timeline param automation — keep the modulation concept, drop the timeline lane.
- `clip_view.*`, `clip_navigation_timeline_view.*`, `timeline_view.*`: shared timeline UI bases. Die with clips.
- `view.cpp`/`view.h`: global UI base (knobs/mod/display/MIDI-learn) — **KEEP**.

---

## 2. The dependency web — can we strip the sequencer without gutting the synth?

**Answer (high confidence, verified): YES, the synth DSP can be kept, but it is currently (a) DRIVEN through the clip/note layer, (b) OWNED through `Song`→`Output`, and (c) COMPILE-TIME COUPLED to clip/song/playback. Two enabling refactors are needed; one is already half-built.**

### Coupling spine: `Clip : TimelineCounter` + `ModelStack`
- `Clip : public TimelineCounter` (clip.h:46). `TimelineCounter` (timeline_counter.h:28) is the interface for "a thing with a play position + a `ParamManagerForTimeline paramManager` (timeline_counter.h:51)." Both `Clip` and `Song` implement it (song.h:103).
- Nearly every Clip/NoteRow/Instrument method takes a `ModelStackWithTimelineCounter*` (verified pervasively). The ModelStack threads Song→Clip(=TimelineCounter)→NoteRow→ParamManager→ModControllable through the engine. **The synth's parameter/automation addressing always centers on a TimelineCounter — today that is a Clip.** This is the #1 coupling to engineer around.

### Ownership: who holds the synth? (verified hierarchy)
```
Output (output.h:81)                         // owns ClipInstanceVector clipInstances; activeClip
 └─ Instrument (instrument.h:45)             // preset slot/dir, midiInput, defaultVelocity
     └─ MelodicInstrument (melodic_instrument.h:30)   // sendNote(), offerReceivedNote(), Arpeggiator arpeggiator (line 88)
         ├─ SoundInstrument (processing/sound/sound_instrument.h:30)  // = the internal SYNTH
         │     → "final : public Sound, public MelodicInstrument"
         └─ NonAudioInstrument (non_audio_instrument.h:27) : public MelodicInstrument, public ModControllable
               ├─ MIDIInstrument (midi_instrument.h:37)   // external MIDI out
               └─ CVInstrument (cv_instrument.h:31)       // CV/Gate out
 └─ Kit (kit.h:34) : public Instrument, public GlobalEffectableForClip   // owns Drum* list
AudioOutput (processing/audio_output.h) : public Output                  // audio track

Sound (processing/sound/sound.h:71) : public ModControllableAudio, public virtual Voiced
Voice (model/voice/voice.h) — the per-note DSP, owned by Sound
SoundDrum (processing/sound/sound_drum.h) — Sound wearing a Drum hat
```
- `Song` owns the `Output` list (`firstOutput`, song.h:192). The synth is reachable as `currentSong->firstOutput…`. **KEEP `Output`/`Instrument`/`MelodicInstrument`/`SoundInstrument` + the entire `processing/` DSP tree. Drop `AudioOutput`/`AudioClip`; drop or repurpose `Kit`/`Drum`.**

### Who calls noteOn on the synth today? (three callers)
1. **The sequencer**: `InstrumentClip::processCurrentPos` (instrument_clip.h:58) → `NoteRow::processCurrentPos` (note_row.h:178) → `playNote` → `SoundInstrument`. **REMOVE this caller.**
2. **Live keyboard/pad/MIDI input**: `MelodicInstrument::offerReceivedNote`/`receivedNote` (melodic_instrument.h:46-50) and `beginAuditioningForNote` (line 68); Kit equivalents (`receivedNoteForKit`, kit.h:99). These flow into `MelodicInstrument::sendNote(ModelStackWithThreeMainThings*, ...)` (melodic_instrument.h:36). **KEEP — this is the performance path.**
3. **The arpeggiator**: embedded per-instrument (`Arpeggiator arpeggiator` melodic_instrument.h:88; `ArpeggiatorForKit` kit.h:38; `ArpeggiatorForDrum` drum.h:66), driven by `doTickForwardForArp` (output.h:150, non_audio_instrument.h:40, kit.h:119). **KEEP & expand.** NOTE: arp is owned by the *instrument*, not the clip — a big win for stripping clips.
- **Conclusion:** caller (2) already exists and is clip-independent in spirit. But it takes a `ModelStackWithThreeMainThings` and the auditioning entry points take `ModelStack*` — and where they get their ParamManager from is the crux (next point).

### ParamManager: clip-owned vs instrument-owned — **the mechanism to live off-clip ALREADY EXISTS**
- Clips carry the live params: `Clip` IS-A `TimelineCounter` which holds `ParamManagerForTimeline paramManager` (timeline_counter.h:51); `InstrumentClip` also has `backedUpParamManagerMIDI` (instrument_clip.h:104); `NoteRow` has its own `paramManager` (note_row.h:143).
- BUT Song already maintains an **off-clip backup store**: `OrderedResizeableArrayWithMultiWordKey backedUpParamManagers` (song.h:196), with `struct BackedUpParamManager { ModControllableAudio* modControllable; Clip* clip; ParamManager paramManager; }` (song.h:80-84) and accessors `getBackedUpParamManagerForExactClip` / `getBackedUpParamManagerPreferablyWithClip` / `backUpParamManager` (song.h:299-304). There is also `Output::getParamManager(Song*)` (output.h:173) and `NonAudioInstrument::getParamManager(Song*) final` (non_audio_instrument.h:41), plus `ensureAllInstrumentsHaveAClipOrBackedUpParamManager` (song.h:340) and `setupWithoutActiveClip(ModelStack*)` (output.h:119; CVInstrument overrides it, cv_instrument.h:43).
- **Implication:** the codebase ALREADY supports an instrument having a ParamManager when it has no active clip (that is how hibernating/clip-less instruments keep their patch). Enabling Refactor A is therefore **migration + simplification of an existing mechanism**, not green-field. The `BackedUpParamManager.clip` key would become `nullptr`/instrument-keyed.

### Compile-time coupling of the DSP to the sequencer (verified)
- `processing/sound/voice.cpp` includes `model/clip/instrument_clip.h` (line 29), `model/song/song.h` (line 34), `playback/playback_handler.h` (line 38).
- `processing/sound/sound.cpp` includes `model/clip/instrument_clip.h` (line 34), `model/song/song.h` (line 40), `playback/playback_handler.h` (line 51).
- So the kept DSP currently has source-level dependencies on the removed layer. These `#include`s + their use sites must be cut/adapted, OR Song/PlaybackHandler must remain (slimmed) so the includes still resolve. Recommend keeping slimmed Song + PlaybackHandler precisely so these stay valid (see §4).

### Playback / clock coupling — PlaybackHandler is the MASTER CLOCK, not groovebox
- `PlaybackHandler` (playback_handler.h:53) owns: transport (`playButtonPressed`, `setupPlaybackUsingInternalClock`/`...ExternalClock`), internal/MIDI/analog clock + sync (`clockMessageReceived`, `doMIDIClockOutTick`, `analogClockRisingEdge`, scheduling of swung/timer/trigger/MIDI-out ticks), tempo (`tempoEncoderAction`, `calculateBPM`, swing commands), count-in, and record. It dispatches ticks to `currentPlaybackMode` (Session/Arrangement) and reads `currentSong`.
- The arpeggiator and tempo-synced LFOs subscribe to this clock (LFO/sync via `model/sync.*`, `Song::resyncLFOs` song.h:287, `clock_output_scheduler.*`). **KEEP the clock/transport/sync core; REMOVE only the PlaybackMode dispatch + record-to-clip + count-in-to-clip.**

### Stem export — pure DAW deliverable
- `StemExport` (stem_export.h:29) iterates outputs/clips/drums (`exportInstrumentStems`, `exportClipStems`, `exportDrumStems`, `disarmAll*ForStemExport`) and depends on per-Clip flags `exportStem`/`activeIfNoSoloBeforeStemExport` (clip.h:172-173), per-Output `exportStem`/`mutedInArrangementModeBeforeStemExport` (output.h:97-98), per-NoteRow `exportStem`/`mutedBeforeStemExport` (note_row.h:129-130). **REMOVE entirely, and remove those paired flags from Clip/Output/NoteRow with it.**

---

## 3. What to REPURPOSE (the wins)

| Asset | Today | Repurpose to |
|---|---|---|
| **8×16 RGB pad grid + SessionView grid-render** (session_view.h:207-318) | Clip-launch matrix | Performance control surface: param banks, mod/macro pads, chord pads, scene/snapshot morph, oscillator-source select — using color/intensity/blink (the existing `gridRenderClipColor` + pulse engine `kPulseRate`/`kBlendRate`/blend-slider is directly reusable; critical for the 7-seg unit). Keep the render plumbing, gut launch semantics. |
| **Keyboard view** (`gui/ui/keyboard/`, referenced from `InstrumentClip::keyboardState`, instrument_clip.h:112) | Play notes into the current clip | Primary performance play surface; route straight to the live instrument via `MelodicInstrument::sendNote`. |
| **PlaybackHandler clock/transport** (playback_handler.h) | Sequencer master clock | Performance master clock for tempo-synced LFO/arp/FX + MIDI clock I/O. KEEP. |
| **Arpeggiator** (`modulation/arpeggiator.*`, `arp_flatten.*`, `arpeggiator_rhythms.h`; embedded in MelodicInstrument/Kit/Drum) | Per-instrument arp, recently extended (git: "Flatten Arp") | Centerpiece performance feature. KEEP & expand. Already instrument-owned, so it survives clip removal cleanly. |
| **PerformanceView** (performance_view.cpp) | Morph/macro pad layout | Main performance paradigm — expand. |
| **ParamManager / patch cables / `backedUpParamManagers`** | Clip-timeline automation + off-clip backup | Keep modulation/patching engine + the off-clip param store; drop the *timeline lane editor*, keep live macro/LFO/env modulation. |
| **Scale/key system** (`model/scale/`, Song `key`/`scaleMapper`/`userScaleNotes`, chord mem) | Constrain sequenced notes | Live keyboard scale-lock + chord modes (Song already has `chordMem`). |
| **Kit / multi-Drum container** | Drum kit | Optional layer/split/multitimbral "rack" of `Sound` voices (Virus multi-mode). `SoundDrum` voices = same engine kept. |
| **`Song` document root** | Clips + arrangement + instruments | Slim into a "Patch/Performance" document: instrument(s), global FX (`GlobalEffectableForSong globalEffectable`, song.h:187), scenes/snapshots, tempo, scale, mod matrix. **Refactor, do NOT delete.** |
| **SessionMacro (8 macros)** (song.h:260) | Clip-launch/output-cycle/section macros | Repurpose the 8-macro slot system for performance macros. |

---

## 4. REMOVE / KEEP / REPURPOSE table

| Subsystem / files | Verdict | Coupling notes |
|---|---|---|
| `model/note/*` (note_row 156KB, note, vectors, copied_note_row) | **REMOVE** | Source of sequenced noteOn/Off. `NoteRow::check_for_note_still_sounding(SoundInstrument*)` directly references the synth — that call dies; the live path replaces it. |
| `model/clip/instrument_clip.*` (170KB) | **REMOVE** | The step-seq clip. Its `getCurrentParamManager()`/`paramManager` role moves to the instrument first. |
| `model/clip/audio_clip.*` + `gui/views/audio_clip_view.*` + `processing/audio_output.*` | **REMOVE** | Looper/audio track. `Sample` subsystem stays for sample oscillators. |
| `model/clip/clip.*`, `clip_array`, `clip_instance*`, `clip_minder*`, `instrument_clip_minder*` | **REMOVE (after refactor)** | `Clip : TimelineCounter` is the coupling hub; `Output::clipInstances` (output.h:88) must go too. Cannot delete until a live TimelineCounter + instrument-owned ParamManager exist. **Order matters.** |
| `model/song/clip_iterators.*` | **REMOVE** | Iterates clips. |
| `model/song/song.*` (199KB) | **REFACTOR (KEEP slim)** | Strip `sessionClips`/`arrangementOnlyClips`/`sections`/`sessionMacros`(repurpose)/arranger fields; KEEP outputs list, tempo/clock, scale/key, reverb, chordMem, transpose, `backedUpParamManagers`. Highest-effort refactor; do LAST. Keep enough that voice.cpp/sound.cpp `#include "model/song/song.h"` still resolves. |
| `playback/mode/session.*`, `arrangement.*`, `playback_mode.*` | **REMOVE** | Launch + linear-song engines; `currentPlaybackMode` dispatch removed with them. |
| `playback/playback_handler.*` (117KB) | **KEEP (slim)** | Master clock/transport/sync. Remove PlaybackMode dispatch + record-to-clip + count-in-to-clip; KEEP tempo, MIDI/analog clock I/O, arp/LFO sync. voice.cpp/sound.cpp `#include` it. |
| `playback/clock_output_scheduler.*`, `model/sync.*` | **KEEP** | Clock output + sync ratios for synced LFO/arp/FX. |
| `gui/views/session_view.*` (156KB) | **REPURPOSE** | Keep grid-render + pulse engine for performance pads; gut launch logic. |
| `gui/views/arranger_view.*` (109KB) | **REMOVE** | Pure arranger. |
| `gui/views/instrument_clip_view.*` (284KB) | **REMOVE / cannibalize** | Piano-roll. Salvage keyboard/pad-input + per-pad color helpers + chord-stamp logic, then remove. |
| `gui/views/automation_view.*` (129KB) | **REPURPOSE/trim** | Keep modulation editing; drop timeline lanes. |
| `gui/views/clip_view`, `clip_navigation_timeline_view`, `timeline_view` | **REMOVE** | Timeline UI bases. |
| `gui/views/performance_view.*` (80KB) | **KEEP & EXPAND** | Already a perf feature. |
| `gui/views/view.*` (103KB) | **KEEP** | Global UI base. Not groovebox. |
| `model/instrument/instrument.*`, `melodic_instrument.*`, `non_audio_instrument.*` | **KEEP** | The synth IS-A these. |
| `model/instrument/midi_instrument.*`, `cv_instrument.*` | **KEEP (optional)** | External MIDI/CV out; useful as performance master/aux. Low sequencer coupling. |
| `model/instrument/kit.*` + `model/drum/*` | **REMOVE or REPURPOSE** | Drop drum-kit semantics; optionally repurpose multi-`Sound` ownership into layer/split rack. |
| `model/output.*` | **KEEP (trim)** | Base of all instruments; remove `clipInstances` + arrangement-recording + stem-export members. |
| `model/timeline_counter.*` | **KEEP (host the live stub)** | Implement a minimal live-performance `TimelineCounter` so the param engine works without Clips. **Linchpin.** |
| `model/model_stack.*` | **KEEP (adjust)** | Universal context; must be constructible for the live path without a real Clip (`setupModelStackWith...` helpers on Song, song.h:381-386). |
| `processing/stem_export/*` | **REMOVE** | DAW render; also remove paired `exportStem`/`*BeforeStemExport` flags on Clip/Output/NoteRow. |
| `processing/sound/*`, `model/voice/*`, `processing/source.*`, engines/fx/filters | **KEEP — the prize** | The synth engine. voice.cpp/sound.cpp must drop or adapt their clip/song/playback includes. |
| `modulation/arpeggiator*`, `arp_flatten*` | **KEEP & EXPAND** | Instrument-owned; recently extended. |
| `model/scale/*` | **KEEP** | Live scale-lock/chord. |

---

## 5. Recommended removal sequence (feasibility-ordered)

`Clip : TimelineCounter` and the clip-owned ParamManager are load-bearing, so order matters:

1. **Enabling Refactor A — Instrument-owned ParamManager.** Lean on the EXISTING `backedUpParamManagers` + `Output::getParamManager(Song*)` + `setupWithoutActiveClip` machinery; make the synth patch params live on the Instrument with the `BackedUpParamManager.clip` key set to null/instrument. (Half-built already.)
2. **Enabling Refactor B — Live `TimelineCounter` + ModelStack.** Add a minimal performance TimelineCounter so `view.cpp`/keyboard/MIDI build a valid `ModelStackWithTimelineCounter`/`ModelStackWithThreeMainThings` with no Clip. Point the live note path (caller 2) at it.
3. **Sever sequencer note source (caller 1):** stop `InstrumentClip`/`NoteRow` from emitting noteOn; route everything through arp + live input.
4. **Remove views:** arranger_view, instrument_clip_view, audio_clip_view, clip/timeline bases. Repurpose session_view grid; keep performance_view.
5. **Remove playback modes** (session/arrangement/playback_mode); slim PlaybackHandler to clock-only.
6. **Remove clips & notes:** audio_clip, instrument_clip, clip base + arrays/instances/minders; note/*. Remove `Output::clipInstances`.
7. **Remove stem_export** + its paired flags on Clip/Output/NoteRow.
8. **Slim Song** into the Patch/Performance document (last — everything references it; keep it compilable for voice.cpp/sound.cpp).
9. **Decide Kit/Drum fate** (remove vs repurpose to layer/split/multi rack).

---

## 6. Open questions for the plan

1. **How does the live keyboard/pad path build its ModelStack today, and which ParamManager does it use when no clip is active?** Trace `view.cpp` note-input + keyboard view + `MelodicInstrument::beginAuditioningForNote`/`sendNote`. The `backedUpParamManagers` + `setupWithoutActiveClip` mechanism suggests it can already run clip-less, but confirm the exact path to size Refactor A precisely.
2. **How tightly do voice.cpp / sound.cpp actually USE the clip/song/playback includes?** They `#include` instrument_clip.h, song.h, playback_handler.h — determine whether those are deep (per-sample) or shallow (a few lookups like tempo/sync) to decide cut-vs-keep-slim.
3. **Kit decision:** is multitimbral/layer/split a goal (Virus multi-mode) → repurpose Kit + SoundDrum; or strictly single-patch → remove Kit.
4. **Save/load format:** `Song::readFromFile`/`writeToFile` (song.h:279-280) + per-Output/Clip serialization is large; the new Patch format reuses much of it (`Instrument::writeDataToFile`, `MelodicInstrument::writeMelodicInstrument*ToFile`). Scope separately.
5. **PlaybackHandler slim line:** enumerate which methods are clock/sync (keep) vs clip/record/PlaybackMode-bound (remove) — large file, draw the cut cleanly.
6. **GlobalEffectableForSong** (song.h:187) and `GlobalEffectableForClip` (Kit base): confirm the song-global FX chain survives the Song slim (it should — KEEP).
