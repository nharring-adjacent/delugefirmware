# External Research 01 — Access Virus TI2 Architecture (North-Star Featureset)

**Purpose:** Define the Access Virus TI2 synth engine as the target featureset for the Deluge "performance synthesizer" rebuild. This is a recon brief, not a design — it is a checklist of *what the Virus does* so the plan can decide *what we port, approximate, or skip*.

**Status of sourcing:** The Virus TI2 is a closed commercial product; Access never published a full DSP whitepaper. The numbers below are triangulated from the official *Virus TI Operation Manual* (Access Music GmbH), Sound on Sound reviews, Sonic State, German press (Amazona.de), and the well-documented Virus Control / Virus C heritage. Where a figure is firmware-version-dependent (TI OS grew substantially over its life), I flag it. Treat exact counts as "target ≈" not "spec-sheet exact" unless marked **[confirmed]**.

---

## 0. Top-Level System Summary

| Domain | Virus TI2 |
|---|---|
| Class | DSP virtual-analog + wavetable/grain/formant/FM hybrid |
| DSP | Dual Motorola/Freescale 24-bit DSPs (TI2 ~2x the DSP power of TI Desktop; the source of "TI2 has more voices") |
| Max polyphony | ~80 voices (TI2; TI1 ~25-ish typical, marketing said "up to 80" on TI2 depending on patch complexity) |
| Voice architecture | 3 main oscillators + 1 sub osc per voice |
| Filters | 2 multimode filters per voice + saturation/shaper stage |
| Envelopes | 3 envelopes (Filter, Amp, + 1 assignable), ADSTR-style (5 controls) |
| LFOs | 3 LFOs, each with ~68 selectable shapes incl. wavetables |
| Mod matrix | 6 assignable slots, each 1 source → up to 3 destinations (+ many hardwired mod paths) |
| Unison | Up to ~9 voices unison per note, with detune + stereo spread |
| Multitimbral | 16 parts (Multi mode) |
| Effects | Per-part insert FX chain + global FX, plus dedicated Vocoder mode |
| Host integration | "Total Integration" (TI): USB acts as audio interface + MIDI + VST/AU plugin "Virus Control" with sample-accurate sync and patch automation |
| Arpeggiator | Per-part arp (we will likely DROP this for the "no groovebox" goal — noted for completeness) |

---

## 1. Oscillator Model

### 1.1 Voice structure
Each voice = **3 oscillators (Osc 1, Osc 2, Osc 3) + Sub Oscillator + Noise + Ring Modulator output**, summed into the filter section. Osc 3 was added in the Virus C generation and carried into TI; it is slightly less full-featured than Osc 1/2 (fewer modes in some firmwares) but offers Saw/Pulse/Sine/Triangle and a "slave to Osc 2" option plus its own detune/semitone.

### 1.2 Oscillator MODES (per oscillator, selectable)
This is the crown jewel and the main thing to clone. Osc 1 and Osc 2 each have a **Mode** selector:

| Mode | What it is | Key params |
|---|---|---|
| **Classic** (VA) | Morphing single-cycle wave: continuously sweeps Sine → Triangle → Saw → Pulse via the "Wave Select" / Shape knob; plus separate "Wave" param | Wave Select (morph), Pulse Width, Semitone, Detune |
| **HyperSaw** | Stack of up to 9 detuned saws in ONE oscillator (the Virus's "supersaw"); the signature trance sound | **Density** (number of saws), **Spread** (detune amount), Sub-osc-within-hypersaw blend, Keyfollow |
| **WaveTable** | Plays from a bank of **single-cycle wavetables** (TI shipped ~64+ wavetables), scannable | **Wave Index** (position in table, modulatable), Wavetable select |
| **Grain Simple** | Granular-ish FM/sync hybrid — a "grain" mode producing metallic/formant-y timbres from a simple grain engine | Grain pitch / formant offset, modulatable |
| **Grain Complex** | Richer grain mode with extra spectral controls | Grain index, formant, spread |
| **Formant Simple** | Formant/vowel-flavored oscillator (spectral peaks) | Formant shift, local filter character |
| **Formant Complex** | Extended formant oscillator with more morph | Formant index/morph |
| **(FM)** | FM is implemented as a *modulation routing*, not a separate "mode": Osc 2 (and others) can FM-modulate the filter or another osc; there is an **FM Amount** + **FM Mode** per oscillator | FM Amount, FM Mode (Pos/Neg, etc.) |

> Practical note: On TI, the mode menu on Osc 1/2 lists Classic, HyperSaw, WaveTable, Grain Simple, Grain Complex, Formant Simple, Formant Complex. Osc 3 is the simpler "extra" oscillator.

### 1.3 Sub oscillator
- One **Sub Oscillator**, square or triangle, **-1 octave** below Osc 1.
- Has its own **Volume** in the mix.
- In HyperSaw mode there is also an internal sub-blend control (different from the global sub osc).

### 1.4 Inter-oscillator features (port these explicitly)
| Feature | Detail |
|---|---|
| **Oscillator Sync** | Osc 2 (and 3) hard-sync to Osc 1. "Sync" on/off + the master/slave relationship; produces classic sync sweeps when slave pitch is modulated. |
| **PWM** | Pulse Width + Pulse Width Modulation on Classic-mode pulse waves (modulate PW from LFO/env). |
| **FM between oscs** | Osc 1 → Osc 2 FM (and filter FM). FM Amount knob + FM Mode. Enables DX-style metallic/bell timbres on top of VA. |
| **Osc Balance / Mix** | OscVol / Osc Balance crossfade between Osc 1 and Osc 2 (a single "Osc Balance" param plus individual volumes). |
| **Semitone / Detune** | Per-osc Semitone (coarse) + Detune (fine). Osc 2/3 keyfollow + sync options. |
| **Phase init** | Oscillator phase reset on note-on (free / fixed phase). |

---

## 2. Noise + Ring Modulation

| Block | Detail |
|---|---|
| **Noise** | White noise generator with **Noise Volume** and a **Noise Color** control (tilts spectrum from dark→bright; effectively a filtered noise). Routed into the filter section. |
| **Ring Modulator** | Ring mod of Osc 1 × Osc 2. **Osc Volume / Ring level** balances the ring-mod product into the mix. Classic metallic/clangorous tones. |

---

## 3. Filter Section (two filters + shaper)

### 3.1 The two filters
- **2 independent multimode filters** per voice.
- **Filter types:** Low-Pass, High-Pass, Band-Pass, **Band-Stop / Notch**. (Filter 1 and Filter 2 each independently selectable.)
- **Slopes:** **12 dB/oct and 24 dB/oct** selectable per filter.
- **Resonance** per filter, self-oscillating at high settings.
- **Cutoff** per filter, with **Key Follow** (positive/negative tracking) and **Cutoff Link** (link Filter 2 cutoff to Filter 1 offset).
- A dedicated **"Analog" / classic 4-pole emulation** option exists (Filter Mode includes a smoother analog-modeled LP).

### 3.2 The four Filter Routings **[confirmed concept]**
The Virus exposes a **Filter Routing** selector with four modes:
1. **Serial 4** — both filters in series, 4-pole feel, second filter after first.
2. **Serial 6** — series routing yielding up to 6-pole-ish steepness (12+24 stacked).
3. **Parallel 4** — both filters in parallel, summed.
4. **Split** — Filter 1 and Filter 2 split across stereo / signal, allowing independent processing; "Split" also enables keyboard/signal splitting between the two filters.

- **Filter Balance** knob crossfades between Filter 1 and Filter 2 output (especially meaningful in parallel/split routings).

### 3.3 Saturation / Distortion stage
- A **Saturation** stage sits in the filter path with selectable **curve types**: e.g. **Light/Soft/Medium/Hard, Digital, Shaper, Rectifier, Bit Reducer, Rate Reducer, Low-Pass / High-Pass saturation** variants. (This is the per-voice waveshaper, distinct from the global Distortion effect.)
- Saturation has an amount/intensity control and is part of the signal chain between/after the filters.

---

## 4. Amplifier + Envelopes

### 4.1 Envelopes
- **3 envelopes total** in the standard architecture:
  1. **Filter Envelope** → filter cutoff (with bipolar amount, and a separate amount to Filter 2).
  2. **Amplifier Envelope** → VCA.
  3. **Assignable Envelope(s)** — additional envelope available as a mod source (some firmwares expose this via the mod matrix; effectively a 3rd freely-routable envelope).
- **Envelope stages: "ADSTR"** style = **Attack, Decay, Sustain, Sustain Time (Slope), Release** (5 controls). The "Sustain Time" / decay-to-second-level gives the Virus its characteristic decaying-sustain shape (sustain level can ramp toward a second value over "Sustain Time"). This is richer than a plain ADSR — port the **Sustain Slope/Time** stage.
- Velocity → envelope amount, keyfollow on envelope times.

### 4.2 Amp
- Per-voice **VCA** driven by Amp Envelope.
- **Patch Volume**, **Panorama** (with pan spread in unison), **Keyfollow** on amp.

---

## 5. LFOs

- **3 LFOs.**
- **Shapes:** each LFO selects from **~68 waveforms** — the basic set (Sine, Triangle, Saw, Square/Pulse, Sample & Hold / random) **plus a large bank of wavetable LFO shapes** (the same wavetable concept reused for modulation contours).
- **Rate:** free-running Hz **or clock-synced** to tempo (note divisions).
- **Modes per LFO:**
  - **Mono vs Poly** (one LFO phase shared across voices, or independent per voice).
  - **Env Mode** — LFO runs as a one-shot envelope (single cycle) instead of cycling.
  - **Key-trigger / phase reset** on note-on, adjustable start phase.
  - **Fade-in / Delay** (LFO amount ramps in).
- **Destinations (per LFO):** each LFO has a set of **hardwired quick-assign destinations** plus full availability in the mod matrix:
  - LFO 1: typically Osc 1/2 pitch, PWM, filter — with dedicated amount knobs.
  - LFO 2: filter cutoff, filter resonance, panorama, FM amount — dedicated knobs.
  - LFO 3: assignable (osc shape, pitch, etc.).
  - All three are also selectable as **mod-matrix sources** for arbitrary destinations.

---

## 6. Modulation Matrix

- **6 freely-assignable modulation slots** **[confirmed concept]**.
- Each slot: **1 Source → up to 3 Destinations**, each destination with its own **bipolar amount**. (So 6 slots × 3 = up to 18 routings, on top of all the hardwired paths.)
- **Sources (typical list):** LFO 1/2/3, Filter Env, Amp Env, (assignable Env), Velocity, Key Follow / Note, Pitch Bend, Mod Wheel, Aftertouch (channel pressure), Breath / CC controllers, Random, and the "Modifiers" (a small set of logic/combine sources in later firmware).
- **Destinations:** essentially **every continuous patch parameter** — osc pitch/shape/PW/FM/sync, wavetable index, hypersaw density/spread, grain/formant params, filter cutoff/res/balance, saturation, all envelope times, all LFO rates/amounts, FX parameters, pan, volume, etc.
- **Hardwired modulation** (outside the 6 slots): the dedicated LFO destination knobs, env→filter, env→amp, velocity→amp, keyfollow paths — these don't consume matrix slots.

**Design implication:** Virus's power comes from *many hardwired "fast" mod paths with knobs* PLUS a *deep matrix*. For a 7-seg Deluge, the hardwired-knob layer maps well to gold encoders / pad shortcuts; the matrix maps to a menu.

---

## 7. Unison & Voice Count

| Feature | Detail |
|---|---|
| **Unison voices** | **Up to ~9** voices stacked per note (Unison 2…9 / "Twin"+). |
| **Unison Detune** | Spread detune across the stacked voices. |
| **Unison Pan Spread** | Stereo spread of stacked voices. |
| **Unison LFO Phase** | Phase offset between unison voices for movement. |
| **Polyphony** | TI2 ~80 voices total (shared across multimode parts); patch complexity (hypersaw density, unison, FX) reduces effective polyphony dynamically. |

---

## 8. Effects Section

The Virus FX is split into **per-patch (insert) FX** and **global FX**, with a defined chain order. Each Single patch carries its own FX settings.

### 8.1 Per-patch / insert effects
| Effect | Notes |
|---|---|
| **Distortion** | Separate from filter saturation; multiple curve types (overdrive, fuzz, rectifier, bit/rate reducer, etc.), wet/intensity. |
| **Chorus / Flanger** | Combined chorus-flanger with rate, depth, feedback, delay, mix; can do flange via short delay + feedback. |
| **Phaser** | Multi-stage phaser (selectable stages), rate, depth, feedback, freq, spread. |
| **Ring Modulator (FX)** | (Distinct from osc ring mod in some routings.) |
| **EQ** | Per-patch parametric **EQ** — low shelf, mid (freq/gain/Q), high shelf. |
| **Analog Boost** | A bass/low-end "boost" EQ tilt — the signature Virus low-end enhancer. |
| **Character** | "Character" effect = combined tone-shaping (analog-feel saturation/EQ macro). |
| **Punch** | Transient/attack emphasis on the amp. |
| **Vowel / Filter FX** | Vowel filter / talk-style filter in FX (formant FX). |

### 8.2 Delay & Reverb
- **Delay** with tempo sync, feedback, multiple modes (stereo, ping-pong, pattern delays), and...
- **Reverb** — delay and reverb share a slot/engine on Virus (you choose Delay **or** Reverb, or a combined Delay+Reverb in later firmware). Reverb types: hall/room/plate-ish with size, damping, predelay.

### 8.3 Global effects
- A **global EQ** and master-level processing applied across the multi/output.
- Clock/tempo master shared across patches.

### 8.4 Vocoder
- **Dedicated Vocoder mode** (replaces the filter section when engaged): up to **32 bands** (band count selectable), with separate **Carrier** (the synth) and **Modulator** (external input or another osc) signal paths, band frequency spread, resonance, and the usual vocoder controls (attack/release of bands, freq offset).

### 8.5 Arpeggiator (note for exclusion)
- Per-part arpeggiator with patterns, octaves, swing, hold. **GOAL CONFLICT:** the rebuild explicitly removes groovebox features — the arp is borderline (it's a performance tool, not a sequencer). Flag as a *keep/drop decision* for the plan.

---

## 9. Multimode (16 Parts)

- **16 multitimbral parts** in Multi mode.
- Each part: own patch, MIDI channel, key/velocity zone (for splits/layers), volume, pan, transpose, FX state, output routing.
- Shared global FX + master clock.
- Used for splits, layers, and (originally) multitrack sequencing — for our performance-synth goal, the relevant use is **splits/layers and per-part performance**, not 16-track sequencing.

---

## 10. Total Integration (TI) — Host Plugin Concept

"Total Integration" is the defining TI-series feature and worth understanding even though the Deluge can't replicate the VST host side:
- The Virus connects to a computer over **USB** and acts simultaneously as:
  - A **USB audio interface** (streams the Virus's audio into the DAW with low latency),
  - A **USB MIDI** interface,
  - A **VST/AU/RTAS plugin "Virus Control"** that appears as a software instrument in the DAW but is really a remote-control + audio-bridge for the hardware.
- Benefits: **total recall** of patches inside the project, **sample-accurate sync** to host tempo, parameter automation from the DAW, and the hardware's audio appearing on plugin channels.
- **Relevance to Deluge rebuild:** out of scope to clone the VST. The *idea worth stealing*: tight USB-MIDI patch recall/automation and treating the device as a recallable, host-syncable instrument. Lower priority.

---

## 11. TARGET FEATURESET CHECKLIST (for the plan)

Legend: **[CORE]** = signature Virus identity, port first · **[NICE]** = high value, second wave · **[SKIP?]** = conflicts with "no groovebox" or low ROI on 7-seg.

### Oscillators
- [CORE] 3 main oscillators + 1 sub osc per voice
- [CORE] Osc Mode: **Classic VA morph** (Sine→Tri→Saw→Pulse), per osc
- [CORE] **HyperSaw** with Density + Spread (signature sound) — *note: Deluge already has SuperSaw/HyperSaw work in recent commits; align with it*
- [CORE] **WaveTable** osc with modulatable Wave Index + wavetable bank
- [NICE] **Grain Simple / Grain Complex** oscillators
- [NICE] **Formant Simple / Formant Complex** oscillators
- [CORE] **Oscillator Sync** (Osc2/3 → Osc1)
- [CORE] **PWM** on pulse waves
- [CORE] **FM** between oscillators + Osc→Filter FM (Amount + Mode)
- [CORE] Per-osc Semitone + Detune; Osc Balance/mix
- [CORE] Sub osc (square/tri, -1 oct, own volume)

### Noise / Ring
- [CORE] White noise + **Noise Color** control
- [CORE] **Ring Modulator** (Osc1 × Osc2) with mix level

### Filters
- [CORE] **2 multimode filters**, types LP/HP/BP/**Notch**
- [CORE] **12 / 24 dB** slope select per filter
- [CORE] **4 Filter Routings:** Serial 4, Serial 6, Parallel 4, Split
- [CORE] **Filter Balance** crossfade
- [CORE] **Saturation/shaper stage** with curve types (soft/hard/digital/rectifier/bit reduce/rate reduce)
- [NICE] Cutoff Link, bipolar keyfollow

### Envelopes / Amp
- [CORE] **3 envelopes** (Filter, Amp, +1 assignable)
- [CORE] **ADSTR** stages incl. **Sustain Time/Slope** (decaying sustain) — not just ADSR
- [CORE] Velocity + keyfollow on env amount/times
- [CORE] VCA with pan + pan spread

### LFOs
- [CORE] **3 LFOs**
- [CORE] Shapes: basic + S&H + **wavetable LFO shapes** (~68)
- [CORE] **Clock sync** + free Hz
- [CORE] **Mono/Poly**, **Env mode** (one-shot), key-trigger/phase, fade-in
- [CORE] Dedicated quick-destination knobs per LFO + full matrix availability

### Modulation
- [CORE] **6 matrix slots**, each Source → up to 3 Destinations w/ bipolar amounts
- [CORE] Sources: LFO1-3, envs, velocity, keyfollow/note, pitchbend, modwheel, aftertouch, CCs, random
- [CORE] Destinations: ~every continuous parameter
- [CORE] Layer of **hardwired fast mod paths** (map to encoders/pads on 7-seg)

### Voicing
- [CORE] **Unison up to 9** with detune + pan spread + LFO phase
- [NICE] High dynamic polyphony (constrained by RZ/A1L — realistically far below 80)

### Effects
- [CORE] Distortion (multi-curve), Chorus/Flanger, Phaser, Delay (sync), Reverb
- [CORE] Per-patch EQ + **Analog Boost** + **Character**
- [NICE] Vocoder (up to 32 bands, carrier/modulator)
- [NICE] Punch, Vowel/formant FX
- [NICE] Global EQ/master

### System
- [NICE] 16-part multimode → realistically **splits/layers** for performance
- [SKIP?] Arpeggiator (keep as performance tool OR drop per "no groovebox")
- [SKIP] Total Integration VST host (out of scope; steal the USB recall idea only)

---

## 12. Deluge-Specific Reality Checks (for downstream planners)

- **CPU:** RZ/A1L ~400 MHz single Cortex-A9 vs Virus's dual dedicated DSPs. Virus's 80 voices / 9-way hypersaw unison / 3 osc + 2 filter + FX-per-patch is **far** beyond what the Deluge can run at full Virus voice counts. Expect to port the *architecture and parameters* but with much lower polyphony and possibly LUT/approximated grain/formant modes.
- **7-seg display:** the Virus is knob-per-function with an LCD; on a 7-seg Deluge the **mod-matrix and mode menus must be driven via encoders + RGB pad metaphors**. The Virus's split of "hardwired knob mods" vs "deep matrix" is a good model: surface the high-value mods on pads/encoders, bury the matrix.
- **Already in-tree:** recent commits (`[Super|Hyper]Saw fixes`, hypersaw level matching) show the Deluge already has a HyperSaw — confirm parameter parity (Density/Spread) with Virus before adding more.

---

## 13. Sources

- **Access Virus TI Operation Manual** (Access Music GmbH) — primary reference for oscillator modes, filter routings (Serial 4/6, Parallel 4, Split), envelope ADSTR stages, LFO shapes/modes, 6-slot mod matrix, FX list, vocoder, multimode.
- **Sound on Sound — Access Virus TI review** (https://www.soundonsound.com/reviews/access-virus-ti) — oscillator modes, filters, envelopes/LFOs, effects, TI/Total Integration concept.
- **Wikipedia — Access Virus** (https://en.wikipedia.org/wiki/Access_Virus) — model lineage (Virus C added 3rd osc; TI/TI2 voice counts, Total Integration, DSP).
- **Sonic State synth DB — Access Virus** (https://sonicstate.com/synth/details.cfm?id=255) — spec summary.
- **Amazona.de — Access Virus TI2 test** (https://amazona.de/test-access-virus-ti2/) — German review with detailed engine/effects/voice specs.
- General Virus community knowledge (HyperSaw Density/Spread, ADSTR, saturation curve types, vocoder 32 bands) corroborated across the above.

> **Confidence note:** Filter routing names (Serial 4 / Serial 6 / Parallel 4 / Split), 3 osc + sub, 2 filters + saturation, 3 envelopes, 3 LFOs, 6 mod slots, 16 parts, ~9-way unison, and the FX list are well-attested and should be treated as the target. Exact wavetable count (~64), LFO shape count (~68), and TI2 max voices (~80) are firmware/marketing figures — use as ballpark, verify against the manual PDF before locking spec numbers.
