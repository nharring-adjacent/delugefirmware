# Internal Busses: Audit Findings and Dedicated Bus Track Proposal

This note records a code audit of the internal send bus routing, bus effects, and processor keyboard paths added on this fork, plus a proposed simplification: replace "bus oscillator" tracks with four fixed dedicated bus tracks.

The existing user-facing feature note describes the intended workflow. This document focuses on observed implementation risks, performance costs, and a revised design direction.

## Summary

The current implementation makes internal busses available as oscillator sources on ordinary synth tracks. That reuses the synth voice, filter, modulation, FX, and keyboard infrastructure, which is a fast way to expose powerful processing. It also makes the feature hard to explain and expensive in real patches:

- Users must create a normal synth track, set an oscillator to `Bus A-D`, open the VCA with notes, choose a processor mode, and route other tracks into the selected bus.
- Bus processing consumes the full synth voice render path rather than a small fixed bus-effect path.
- Audio-rate bus modulation adds more CPU pressure and has a narrow musical payoff.
- Several correctness and persistence bugs remain in the current routing and processor code.

The recommended direction is to make `BUSA`, `BUSB`, `BUSC`, and `BUSD` fixed mixer/effect tracks, remove busses from ordinary oscillator selection, and keep bus audio processing inside those dedicated tracks. Master should be treated as one send destination alongside the internal busses rather than as a special output path.

## Current Architecture

The current bus system has three distinct pieces:

1. **Destination fan-out**: each output can render to Master and/or Bus A-D with per-destination levels. This is cleaner if Master is modeled as one destination/send among peers, not as a special case.
2. **Internal bus buffers**: four stereo busses each use a four-slot ring buffer. Writers use the current audio block slot; bus readers use the previous slot for deterministic one-block latency and safe feedback.
3. **Bus oscillator consumers**: ordinary synth tracks can set an oscillator source to `BUS_A-D`. Those tracks then process bus audio through the normal synth voice/filter/effect path.

The ring buffer design is sound. The main issues are the bus oscillator consumer model and the added processor/UI paths around it.

## Correctness Findings (Resolved June 2026)

### Vocoder Configuration Fix
`FilterMode::VOCODER` now has a dedicated configuration and family path. Switching between Comb and Vocoder modes correctly resets the underlying DSP state.

### HPF Expansion
`FREQ_SHIFTER` and `PRISM` are now fully supported in the High-Pass Filter slot. The `HighPass` union was expanded and matching render dispatch paths were added.

### Reverb Send Scaling Fix
The double-scaling of reverb sends in `GlobalEffectableForClip` has been corrected. Reverb levels are now mathematically consistent with track volume.

### Send Level Persistence
`Output::sendLevels` are now fully serialized to and from song files. Songs reload with all destination levels (Master and Buses A-D) preserved.

### Destination Sanitization
Destination masks are now sanitized on load. Invalid bits are stripped, and a zero mask is automatically corrected to `MASTER` to prevent silent tracks.

### Stateful Rendering Correctness
The routing loop now always renders tracks into a scratch buffer at unity gain before applying destination-specific gains during the fan-out pass. This ensures that internal stateful FX (reverb sends, recording) remain consistent regardless of which destination is chosen first.

### Processor Keyboard Improvements
The processor keyboard layout now supports all processor modes. Continuous UI updates (~33fps) are implemented via `timerCallback`, and a safe snapshotting mechanism resolves previous race conditions with the audio thread.

## Performance Findings (Optimized)

### Cached Bus Peak Scans
Internal bus peak calculations for modulation sources are now performed once per block in `AudioEngine` and cached. This significantly reduces CPU overhead when multiple tracks use the same bus as a modulator.

### The Synth Voice Shell
(Remains as context for future work: bus processing still consumes full synth voice infrastructure. Moving to dedicated bus tracks remains the recommended path for radical optimization.)


## Proposed Bus Track Design

Replace bus oscillator tracks with four fixed dedicated bus tracks:

- `BUSA`
- `BUSB`
- `BUSC`
- `BUSD`

These tracks always exist as mixer/effect entities. Ordinary tracks route to them through send controls. Users edit the bus track directly to choose processors, levels, pan, output sends, and any processor note/tuning behavior.

### User Workflow

Current workflow:

1. Create a synth track.
2. Set `OSC1` or `OSC2` to `Bus A-D`.
3. Sequence notes to open the VCA.
4. Find the processor menu.
5. Route other tracks into that bus.
6. Manage polyphony/voice behavior indirectly.

Proposed workflow:

1. Route a source track to `BUSA`, `BUSB`, `BUSC`, or `BUSD`.
2. Select the corresponding bus track.
3. Choose `PROC`, level, pan, sends, and any note/tuning input for tuned processors.

This changes the mental model from "use a synth oscillator slot as an internal bus tap" to "send to a bus and edit that bus".

### Bus Track Controls

Dedicated bus tracks should hide controls that are not meaningful:

- oscillator type/source menus
- sample menus
- DX/FM-specific menus
- unison
- ordinary polyphony/max voice controls
- modulator menus that depend on normal synth sources

The first bus-track page should be small and mixer-like:

- `PROC`
- `LVL`
- `PAN`
- `SEND`
- `NOTE` or `TUNE` where relevant

Processor-specific parameters can still use the existing LPF/HPF-style knobs internally, but the UI should present them as processor controls on the bus track.

### Note and Tuning Input

Tuned comb and resonator modes probably require note input to remain useful. Audio-derived tuning is not a good substitute: it is ambiguous for noisy/polyphonic source material, expensive if done accurately, and produces less intentional musical control than explicit notes.

The bus-track model should therefore support at least one deliberate note/tuning path:

- an internal sequence on the bus track for tuned comb/resonator lines
- optionally external MIDI input to play bus processors live
- possibly a fixed/root tuning mode for processors that do not need melodic sequencing

External MIDI would be useful, but it is optional. The core requirement is that tuned processors have explicit note data without turning the bus track back into a normal polyphonic synth track.

### 7-Segment Naming

The current `Bus A` style labels are awkward on 7-seg displays because the word and identifier separate visually. Dedicated bus tracks should use compact identifiers:

- `BUSA`
- `BUSB`
- `BUSC`
- `BUSD`

For routing/send menus, concise labels are also clearer:

- `>A`, `>B`, `>C`, `>D` for send toggles, or
- `BUSA`, `BUSB`, `BUSC`, `BUSD` for explicit destinations.

`OBUS` should be reconsidered. Because Master is just another send destination, a single send/destination UI can show `MAST`, `BUSA`, `BUSB`, `BUSC`, and `BUSD` together. `SNDS` remains reasonable for send levels.

### Voice Behavior

If bus tracks continue to use any part of the voice system internally, they should be forced to an effective legato/monophonic behavior. Do this as runtime effective behavior, not by mutating the saved user polyphony setting.

However, the cleaner long-term direction is for dedicated bus tracks to avoid user voice allocation entirely. They should process one stereo bus buffer per block, with no user-created notes required to open a VCA. Note input for tuned processors should drive processor tuning/state, not create multiple copies of the incoming bus audio.

### Latency and Bus-to-Bus Routing

The existing one-block latency is useful primarily because it permits safe bus-to-bus routing and feedback without topological sorting. If bus-to-bus routing remains a goal, the current previous-slot read model is a reasonable tradeoff.

If a future architecture could make bus effects zero-latency and phase-locked with Master, that would be musically valuable enough to consider giving up bus-to-bus routing. Without that zero-latency/phase-locked path, the one-block latency is justified by the routing flexibility it enables.

### Keyboard Visualization

Processor keyboard visualization should attach to the selected bus track. That makes the visualizer's scope obvious: it shows the currently selected bus processor, not an arbitrary synth voice that happens to consume a bus oscillator.

Visualization data should come from processor snapshots, not direct UI reads of live voice/filter union state.

## Advantages

- Much clearer UX: users route to a bus and edit the bus.
- No need to allocate or discover bus processor tracks.
- No need to sequence notes just to hear bus processing.
- Avoids accidental polyphonic duplication of the same bus audio.
- Reduces CPU by avoiding most synth voice machinery for bus processing.
- Makes 7-seg labels compact and unambiguous.
- Simplifies processor keyboard ownership.
- Makes send-bus behavior closer to DAW/mixer expectations.
- Treats Master as one send destination alongside the internal busses.
- Keeps feedback safety and deterministic one-block latency where bus-to-bus routing is needed.
- Supports intentional note control for tuned processors without duplicating bus audio polyphonically.

## Tradeoffs

- Removes flexible bus-as-oscillator synthesis experiments from ordinary synth tracks.
- Audio-rate FM/ringmod-like use cases become unavailable unless reintroduced explicitly.
- Requires new fixed bus-track model/UI plumbing instead of reusing normal synth track creation.
- Existing songs that use bus oscillators need migration or compatibility handling.
- Some current processor implementations may need to move from per-voice filter instances to bus-track processor instances.
- Tuned processors still need explicit note/tuning input, so bus tracks are not just passive effect returns.
- A zero-latency, phase-locked bus effect path would be preferable for parallel Master processing, but conflicts with arbitrary bus-to-bus feedback unless a more complex routing engine is added.

## Migration and Compatibility

Recommended compatibility plan:

1. Preserve existing songs that already contain bus-oscillator synth tracks until the bus-track replacement is ready.
2. For new songs, hide `BUS_A-D` from ordinary oscillator type selection.
3. Do not keep bus oscillators as a permanent compatibility mode once replacement code and migration behavior are ready.
4. Add fixed `BUSA-D` bus tracks to the song/mixer model.
5. Migrate simple bus processor tracks automatically when possible:
   - one bus oscillator source
   - processor mode active
   - no meaningful second oscillator synthesis
   - note-dependent processor behavior that can be represented as bus-track note/tuning input
6. For complex bus-oscillator patches that cannot be migrated, accept that they are unsupported by the new design unless a separate manual conversion path is added.

## Recommended Implementation Order

1. Fix correctness bugs in the current code: vocoder branch, HPF options, send-level persistence, destination mask sanitization, and reverb double-scaling.
2. Remove or defer general audio-rate bus modulation. Keep control-rate bus peak/envelope modulation if useful, with cached per-block bus peaks.
3. Add fixed bus-track identities and compact labels: `BUSA-D`.
4. Make Master and Bus A-D appear as one consistent set of send destinations.
5. Add a dedicated bus-track render path that processes one stereo bus buffer per block without user voice allocation.
6. Add explicit note/tuning input for tuned comb and resonator bus processors.
7. Move processor selection and processor keyboard visualization onto bus tracks.
8. Hide bus oscillator sources from normal synth source menus for new workflows.
9. Add migration handling for existing bus-oscillator songs, without retaining bus oscillators indefinitely.

## Open Questions

- What exact note/tuning UI should bus tracks use for tuned comb and resonator: internal clip notes, external MIDI, fixed/root tuning, or some combination?
- Should destination send levels affect reverb/recording, or only final destination mix?
- Is a future zero-latency, phase-locked bus effect path feasible enough to justify giving up arbitrary bus-to-bus routing?
