# 05 — Performance UX for the 7-Segment Unit (the differentiator)

> **The wager of this whole project.** A Virus Ti 2 has a 2×20 LCD, an HD knob, and ~80 dedicated panel
> controls. We have **four 7-segment digits, two endless gold (mod) knobs, four function encoders, and a
> 128-pad RGB grid + 2-wide sidebar**. The bet is that the pad grid is *not a worse panel* but a *different and
> in places better* one: it shows ~128 states **in parallel, in colour**, where a panel shows you one knob
> position at a time. This doc designs how to put a **Virus-class parameter set + a Hydrasynth-class mod matrix**
> under the hands of someone who never has to read the four digits if they don't want to.
>
> Reads: [00 — vision](00-vision-and-scope.md), [01 — platform](01-platform-constraints.md),
> [02 — voice/mod](02-voice-and-modulation-architecture.md), [08 — roadmap](08-roadmap-and-phasing.md).
> Source briefs: `research/codebase-05-gui-control.md` (every API below is verified there + first-hand in the
> tree), `research/external-02-hydra-peak-iridium.md` (external UX, with source URLs).

---

## 1. The hardware control surface inventory (what we actually have to spend)

Everything below is a real API/type, verified against the tree. We design *only* against these — no invented
hardware.

### 1.1 The 7-segment display — `deluge::hid::display::SevenSegment`

`src/deluge/hid/display/seven_segment.h:31` subclasses the abstract `Display`
(`src/deluge/hid/display/display.h:43`). The runtime global `display` (`display.h`) is a `SevenSegment` on this
unit; `have7SEG()`/`haveOLED()` (`display.h:112-113`) branch behaviour, and the two-string popup overload
`displayPopup(char const* shortLong[2], …)` already auto-picks the *short* string on 7-seg
(`display.h:66-68`). The entire output vocabulary is in these signatures:

| Capability | API | Notes |
|---|---|---|
| 4 characters, hard wall | `kNumericDisplayLength = 4` (`definitions_cxx.hpp:471`) | `encodeText` clamps to 4 (`limitToDisplayLength`). |
| Set text | `setText(string_view, alignRight=false, drawDot=255, doBlink=false, newBlinkMask=nullptr, blinkImmediately=false, shouldBlinkFast=false, scrollPos=0, blinkAddition=nullptr, justReplaceBottomLayer=false)` (`seven_segment.h:35-37`) | the whole vocabulary lives in these args. |
| Per-digit dots | `drawDot`: a value `<4` lights one dot; **high-nibble `0b1000xxxx` is a 4-bit per-digit dot bitmask** (`putDot`, `seven_segment.cpp:350-356`) | → **4 independent boolean indicators "for free"**. |
| Multi-dot | `setTextWithMultipleDots(text, vector<dotPositions>, …)` (`seven_segment.h:49-51`) | arbitrary dot set. |
| Per-digit blink | `newBlinkMask[kNumericDisplayLength]` ANDs against segments (`.cpp:200-203`); `blinkImmediately` starts blanked | blink **specific** digits. |
| Blink speed | `shouldBlinkFast` → `blinkSpeed` 1 (slow) / 2 (fast) (`.cpp:209-214`) | fast vs slow phases carry distinct meanings (§2). |
| Layered blink | `blinkAddition` + `justReplaceBottomLayer` (`seven_segment.h:37`) | two text layers, one blinking over the other (e.g. value steady, unit blinking). |
| Numeric helpers | `setTextAsNumber(int16_t, drawDot, doBlink)` (`:46`), `setTextAsSlot(slot, subSlot, exists, doBlink, blinkPos, …)` (`:47`) | slot builds a per-digit blink-cursor mask (`.cpp:579`). |
| Scroll | `setScrollingText(text, startAtPos=0, initialDelay=600, count=-1, fixedDot=255)` (`:55-56`) | up to 256 chars; `count<0` = scroll forever; `fixedDot` pins a dot. |
| Popups | `displayPopup(text, numFlashes=3, alignRight, drawDot=255, blinkSpeed=1, …)` (`:40-41`); `popupText`/`popupTextTemporary` (`:69-73`) | transient value feedback; layers over the live display via `popupActive`. |
| Special glyphs | `-` `_` `'` `!` `^` `#`(sharp) + `FLAT_CHAR` in `encodeText` switch (`.cpp:448-496`) | the only non-alphanumerics that render. |
| Mirror to host | `render()` → `HIDSysex::sendDisplayIfChanged()`; `getLast()` returns the live 4-byte segment array (`:61`) | an external editor can mirror the display. |

**Design consequence.** The four digits are a *label/confirm/spotlight* channel, **not** a *global-state*
channel. The player never has to read four digits to know what's happening. The dots + per-digit blink masks
are a small but real bonus signalling layer (4 dots + per-digit blink phase) we spend deliberately in §4.

### 1.2 The RGB pad grid — `PadLEDs` (the real estate)

`namespace PadLEDs` (`src/deluge/hid/led/pad_leds.h`) owns the framebuffer. Geometry:
`kDisplayHeight = 8`, `kDisplayWidth = 16`, `kSideBarWidth = 2` (`definitions_cxx.hpp:89,91,130`); buffers are
`[kDisplayHeight][kDisplayWidth + kSideBarWidth]` (`pad_leds.h:36`). Each pad is a full 8-bit-per-channel
`RGB`, comment-documented "**255 = full brightness**" — so **colour and brightness are the same knob** (you
scale the triple). Views don't poke `image[][]` directly; they implement `renderMainPads(...)` /
`renderSidebar(...)` returning colours into the supplied buffer.

| Capability | API | Notes |
|---|---|---|
| 128 main pads + 2×8 sidebar | `image[8][16+2]` (`pad_leds.h:36`) | 144 RGB cells total. |
| Push to hardware | `sortLedsForCol(x)`, `sendOutMainPadColours()/…Soon()`, `sendOutSidebarColours()/…Soon()` (`:61,70-73`) | column or whole-grid flush. |
| Apply dim/greyout pre-send | `prepareColour(x,y,RGB)` (`:105`) | the canonical "render this pad dimmed" call. |
| Greyout inactive pads | `setGreyoutAmount(float)`, `reassessGreyout()` (`:118`) | fade non-relevant regions. |
| Off-screen store / snapshots | `imageStore[8*2][16+2]` (`:38`) | the buffer behind transitions **and** scene snapshots (§3.4). |
| Cross-fade render | `renderFade(progress)` (`:111`) | linear grid cross-fade — the morph renderer (§3.4). |
| One-shot pad flash | `flashMainPad(x,y,colour=0)` (`:120-127`) | hardware momentary highlight; idx = `y + x*8`. |
| Moving column / playhead | `setTickSquares(squares, colours)` / `clearTickSquares()` (`:107`) | an LFO/step playhead overlay. |

**Per-pad periodic blink** is *not* a `PadLEDs` primitive — it is a reusable **view-side timer pattern**, and
`SoundEditor` is the canonical implementation: `setupShortcutBlink(x, y, frequency, colour)`
(`sound_editor.h:90`), `blinkShortcut()` (`:124`), `shortcutBlinkCounter` (`:101`), and per-row tables
`sourceShortcutBlinkFrequencies[2][8]` / `sourceShortcutBlinkColours[2][8]` (`:185-186`). The timer toggles a
pad between its colour and off/another colour in the render path. **Every "blink = X" recommendation below
reuses this exact mechanism**, not a new primitive.

### 1.3 Colour primitives — `RGB` (`src/deluge/gui/colour/rgb.h`)

All `constexpr`, all verified in the header. This is where "hue / brightness / blink" stops being a metaphor
and becomes three real method families:

- **HUE → family.** `RGB::fromHue(int32_t)` (`rgb.h:55`), `RGB::fromHuePastel(int32_t)` (`:63`),
  `RGB::monochrome(uint8_t)` (`:45`). Named palettes in `palette.h`: ~70 `colours::*`, `colours::pastel::*`,
  and the **maximally-distinct `colours::kelly::*`** set (vivid_yellow, strong_purple, vivid_orange …) — built
  for "one colour per family, told apart at a glance."
- **BRIGHTNESS → value.** `RGB::dim(level=1)` (`:123`, right-shift → 8 discrete steps, ideal for value =
  pad-row), `RGB::adjust(intensity, brightnessDivider)` (`:259`) and `RGB::adjustFractional(num, div)`
  (`:269`) for continuous value→brightness.
- **TAIL / inactive.** `RGB::forTail()` (`:84`) — the dim companion used as `rowTailColour`;
  `RGB::greyOut(proportion)` (`:148`) — the unavailable/greyed look; `RGB::forBlur()` (`:96`).
- **MORPH.** `RGB::blend(a, b, index)` / `blend2(...)` (`:166,181`), `RGB::average(a, b)` (`:110`) — scene-morph
  cross-fades.

So the three perceptual axes the brief mandates — **hue, brightness, blink** — are already first-class. We are
not asking for new rendering primitives; we are assigning **meaning** to existing ones.

> **Note on the brief vs the tree.** The recon brief sometimes writes `RGB::dull()`/`fromHueAndSaturation`;
> the *actual* header exposes `greyOut()`/`forTail()` for "dim/inactive" and `fromHue`/`fromHuePastel` for hue.
> This doc uses the real method names.

### 1.4 Encoders, gold (mod) knobs, ModKnobs — `Encoders` / `View`

`EncoderName` (`src/deluge/hid/encoders.h:28`): `SCROLL_Y, SCROLL_X, TEMPO, SELECT, MAX_FUNCTION_ENCODERS,
MOD_0, MAX_ENCODER` — four function encoders plus the gold (mod) encoders from `MOD_0`. Each gold knob has a
push-button (`Button::MOD_ENCODER_0/1`, `button.h:50-51`).

| Control | Role (per `docs/dev/ux_principles.md`) | API |
|---|---|---|
| **2 gold (mod) knobs**, endless | primary continuous value editors; twist = change frequent param, **press = mode switch** | `View::modEncoderAction(which, offset)`, `modEncoderButtonAction(...)`, `modButtonAction(...)` (`gui/views/view.h`) |
| **Gold-knob ring LEDs** | a **second, always-visible value readout** independent of the 4 digits | `indicator_leds::setKnobIndicatorLevel`, `setLedState`, `blinkLed` (`hid/led/indicator_leds.{h,cpp}`) |
| **Select encoder** | menu scroll + click | `EncoderName::SELECT` |
| **Shift** | universal modifier / fine mode (shift+turn) | `Buttons::isShiftButtonPressed()` (`buttons.h:29`), sticky `isShiftStuck()` |
| **AFFECT_ENTIRE** | "whole instrument vs one note" — reusable as a performance scope modifier | `Button::AFFECT_ENTIRE` (`button.h`) |
| **Pads** | velocity/pressure-sensing (full-range, not on/off) | `MatrixDriver::padAction(x,y,velocity)` (`matrix_driver.h:33`), `isPadPressed(x,y)` |

**Design consequence.** Pads are for *selection and coarse/instant jumps*; encoders are for *continuous/fine*;
the gold-knob **rings** are a persistent second readout so the 4 digits never have to show two numbers at once.
The canonical interaction in every layout is **hold a pad (select param), turn a gold knob (edit it)** — the
existing `PerformanceView` idiom (§1.5) generalised. Because pads sense pressure, momentary pads double as
expressive controllers.

### 1.5 The three reusable substrates (do not reinvent)

The codebase already ships three structures that *are* most of this doc. We extend, not replace.

**(a) `PerformanceView`** — `src/deluge/gui/views/performance_view.h` (~2080 lines of cpp). The closest thing
to what we want and the best template. Key types:

```c
struct ParamsForPerformance {                       // performance_view.h:49
    params::Kind paramKind = params::Kind::NONE;    // which param namespace
    params::ParamType paramID;                      // which param
    int32_t xDisplay, yDisplay;                     // its column/home cell
    RGB rowColour     = colours::black;             // <-- per-column colour = the FAMILY/identity
    RGB rowTailColour = colours::black;             // <-- the dim "rest of range / inactive" colour
};
struct FXColumnPress {                              // performance_view.h:41
    /* previous/currentKnobPosition, yDisplay, */ uint32_t timeLastPadPress; bool padPressHeld;
};
```

Semantics (verified): **16 columns = 16 params, 8 pads/column = 8 values low→high**; `rowColour` identifies the
column, the lit pad = current value, `rowTailColour` paints the rest of the range so it stays readable. The
default table maps columns to unpatched FX params with per-column colours
(e.g. `{Kind::UNPATCHED_GLOBAL, UNPATCHED_LPF_FREQ, 8, 7, colours::red, …}`, plus `UNPATCHED_LPF_RES`,
`UNPATCHED_REVERB_SEND_AMOUNT`, `UNPATCHED_DELAY_AMOUNT/RATE`, `UNPATCHED_MOD_FX_*`, …). `padPressHeld` +
`timeLastPadPress` already distinguish a **held (momentary)** press from a **latched** value; `editingParam`
(`:115`) toggles between *performing* and *editing which param a column controls*; per-column defaults
serialise (`backupXMLDefaultFXPress[kDisplayWidth]`, `:182`). `docs/features/performance_view.md` already
documents a **value-recall/morph** flow. Every layout in §3 is a re-skin of `ParamsForPerformance` with a
different `{paramKind, paramID}` map.

**(b) The param→pad shortcut grid** — `param.h:303-388`. Four `[kDisplayWidth][kDisplayHeight]` tables map
**every editable param to a fixed (x,y) pad**: `patchedParamShortcuts` (`:303`),
`patchedParamShortcutsSecondLayer` (`:322`), `unpatchedNonGlobalParamShortcuts` (`:345`),
`unpatchedGlobalParamShortcuts` (`:368`). This is the same grid the gold display uses for "shift + tap a pad →
jump to that param's menu" and is consumed identically by `SoundEditor::potentialShortcutPadAction(x,y,on)`
(`sound_editor.h:125`), `AutomationView`, and `io/midi/midi_follow.cpp`. `secondLayerShortcutsToggled`
(`sound_editor.h:114`) pages to the second-layer grid. **The firmware already agrees on which pad means which
param** — we reuse those coordinates verbatim so muscle memory transfers from stock firmware, and so "every
param has a pad" (vision non-negotiable #4) is true by construction.

**(c) `ControlColumn`** — `src/deluge/gui/ui/keyboard/column_controls/control_column.h:32` (namespace
`deluge::gui::ui::keyboard::controls`). The single most reusable building block: a self-rendering 8-step fader
column with its own colour and press/encoder handling. Four pure-virtuals (`:34-38`):
`renderColumn(RGB image[][kDisplayWidth+kSideBarWidth], column, KeyboardLayout*)`,
`handleVerticalEncoder(int8_t pad, int32_t offset)`,
`handleLeavingColumn(...)`, `handlePad(ModelStack*, PressedPad, KeyboardLayout*)`. Subclasses already exist:
`ModColumn` (mod-wheel fader, `mod.h:24`, with `modMax/modMin/modStep/storedMod`, a 7-step fader over 0..127),
`VelocityColumn`, `ChordColumn`/`ChordMemColumn`, `ScaleModeColumn`, `DXColumn`, `SessionColumn`. The host
mixin `ColumnControlsKeyboard : public KeyboardLayout` (`layout/column_controls.h:46`) tracks
`leftColHeld`/`rightColHeld` (`:78-79`), renders the sidebar (`renderSidebarPads`, `:72`), and cycles the
active `ColumnControlFunction` (`nextControlFunction`, `:68`). **Macros (§3.2), scenes (§3.4), and the matrix
source rail (§3.3) are each a new `ControlColumn` subclass.**

### 1.6 Keyboard / isomorphic substrate — `KeyboardScreen` + `KeyboardLayout`

`KeyboardScreen : public RootUI` (`keyboard_screen.h:35`) hosts an active `KeyboardLayout` (`layout.h:42`,
virtuals `evaluatePads(...)`, `handleVerticalEncoder(...)`, `renderPads(RGB image[][...])`). Concrete layouts
all exist: `KeyboardLayoutIsomorphic` (`layout/isomorphic.h:24`), `KeyboardLayoutInKey` (`in_key.h:28`),
`KeyboardLayoutChord` (`chord_keyboard.h:43`), `KeyboardLayoutChordLibrary` (`chord_library.h:31`),
`KeyboardLayoutPiano` (`piano.h:40`), `KeyboardLayoutNorns`, `KeyboardLayoutVelocityDrums` — most inherit
`ColumnControlsKeyboard`, so they already paint control strips beside the keys. MPE per-pad X/Y/pressure is
wired when MPE is enabled (pads are pressure-sensing, §1.4). This is the §3.5 expressive layout, mostly built.

---

## 2. The core scheme — one perceptual language across every layout

> Learn it once, read every screen. This is the spec the renderers in §3 all obey.

### 2.1 The three-axis colour language (binds to real `RGB` / blink calls)

| Axis | Means | Real API |
|---|---|---|
| **HUE** | **parameter *family*** (osc / filter / env / LFO / FX / amp / mod-source / mod-dest) | `RGB::fromHue`/`fromHuePastel` (`rgb.h:55,63`) or `colours::kelly::*`; stored in `ParamsForPerformance::rowColour` (`performance_view.h:54`). |
| **INTENSITY (brightness)** | **the param's current value** (dark = min … bright = max) | `RGB::dim` / `adjust` / `adjustFractional` (`rgb.h:123,259,269`) over the column colour. |
| **BLINK (slow)** | **"this param is *alive*"** — currently being modulated by the matrix | `SoundEditor::setupShortcutBlink` pattern (`sound_editor.h:90`). |
| **BLINK (fast)** | out of legal range / clipping / at hard limit | same pattern, fast frequency. |
| **TAIL (mid-dim)** | set-but-not-selected (the resting value when you're not holding it) | `RGB::forTail()` (`rgb.h:84`) → `rowTailColour` (`performance_view.h:55`). |
| **GREYED / desat** | unavailable in this engine mode (e.g. FM-only dest in Subtractive) | `RGB::greyOut()` (`rgb.h:148`) / `PadLEDs::setGreyoutAmount` (`pad_leds.h:118`). |

This is exactly the brief's mandate — *colour = family, intensity = value, blink = actively-modulated /
out-of-range* — mapped onto methods that already exist. No new rendering code is required to express it.

### 2.2 The fixed family→hue palette (one table, used everywhere)

Defined once (proposal: a `static constexpr FamilyHue` table beside `palette.h`, drawing from `colours::kelly::*`
for distinctness) and referenced by every layout, so a hue *always* means the same family no matter the screen:

| Family | Suggested `colours::kelly` / hue | Example params/dests |
|---|---|---|
| **Oscillator / source** | vivid_orange / red-orange | osc1/2 wave, pitch, PW/shape, FM/ring depth, supersaw detune/mix |
| **Filter** | vivid_yellow / amber | cutoff, res, drive, SVF morph, slot-2 routing |
| **Envelope** (×4, `kNumEnvelopes=4`) | vivid_green | A/D/S/R per env |
| **LFO** (×4, `LFO_COUNT=4`) | strong_blue / cyan | rate/shape/depth per LFO |
| **FX** | strong_purple-violet | delay, reverb, mod-fx, distortion/fold, EQ |
| **Amp / global** | white–grey (`monochrome`) | level, pan, portamento, voice count |
| **Mod-source** (matrix screen) | magenta/pink | the `PatchSource` set (§3.3) |
| **Mod-destination** (matrix screen) | the *destination's own family hue* | a route inherits the colour of what it modulates |

The last row is the clever bit, borrowed conceptually from Iridium's colour-coded UI
(`research/external-02-hydra-peak-iridium.md` §3): on the matrix screen a route cell takes the **hue of its
destination family**, so a magenta source bending a *yellow* cell visibly means "this is hitting the filter" —
no digit needed.

### 2.3 The universal gesture grammar

| Gesture | Action | Backed by |
|---|---|---|
| **Tap pad** | jump param to that pad's value (coarse, instant) | `PerformanceView` pad-row→value math; `padPressAction` (`performance_view.h:152`) |
| **Hold pad + turn gold knob** | fine-edit the held param continuously | `padPressHeld`/`timeLastPadPress` (`:45-46`) + `View::modEncoderAction` |
| **Shift + turn** | fine / bipolar sub-step | `Buttons::isShiftButtonPressed()` |
| **Press gold knob** | cycle that knob's *function* (mode switch) | `modEncoderButtonAction` (ux_principles) |
| **Shift + pad** | jump to that param's editor at its home coord | `param.h` shortcut tables + `SoundEditor::potentialShortcutPadAction` |
| **Two-finger pad chord** (matrix view only) | quick-assign a route: source pad + dest pad | §3.3; generalises Peak's "knob-grab" (`external-02` §2) |

---

## 3. Concrete layouts

Each is a `RootUI`/view that fills `image[8][16+2]` via `renderMainPads`/`renderSidebar` and reuses
`ParamsForPerformance` mapping. The four digits never gate any of them. The active layout is chosen by a
**layout-picker** — a press of a fixed sidebar "mode" pad, or the existing view-switch buttons.

### 3.1 SYNTH-EDIT layout — the whole voice on the grid by family

Goal: see and grab every important osc/filter/env/LFO param at once, organised by **hue-banded column groups**.
We keep the stock home coordinates from `param.h`'s shortcut tables (`patchedParamShortcuts`, `:303`) so muscle
memory holds, but recolour columns by §2.2 family hue and use the 8 rows as the value ramp.

```
 SYNTH EDIT          col: 0   1   2   3   4   5   6   7   8   9  10  11  12  13  14  15  | SIDEBAR
                          |---OSC----|--FILTER---|----ENV 1-4----|----LFO 1-4----|-FX--| |  16 17
  row7 (max)              ▓O  ▓O  ▓O | ▓Y  ▓Y  ▓Y | ▓G ▓G ▓G ▓G  | ▓B ▓B ▓B ▓B  | ▓V ▓V| | [M][S]
  row6                    ▒O  ▒O  ░O | ▓Y  ▒Y  ░Y | ▒G ░G ▓G ▒G  | ▒B ░B ▒B ░B  | ▒V ░V| | [M][S]
  row5                    ▒O  ░O  ░O | ▒Y  ░Y  ░Y | ░G ░G ▒G ░G  | ░B ░B ░B ░B  | ░V ░V| | [M][.]
  row4                    ░O  ░O  ·  | ░Y  ·   ·  | ·  ·  ░G ·   | ·  ·  ·  ·   | ░V ·  | | [M][.]
  row3                    ░O  ·   ·  | ░Y  ·   ·  | ·  ·  ·  ·   | ·  ·  ·  ·   | ·  ·  | | [M][.]
  ...      (lit height + brightness within a column = that param's current value, dark→bright)
  legend:  ▓ bright(high)  ▒ mid  ░ low   O osc  Y filter  G env  B lfo  V fx     M macro-mode  S scene-mode
           a BLINKING column = that param is a live mod destination (the matrix is driving it right now)
```

- **Family banding.** Cols 0–2 osc (orange), 3–5 filter (amber), 6–9 env ×4 (green), 10–13 LFO ×4 (blue),
  14–15 FX (violet). The eye parses "what kind of thing" by hue before reading anything.
- **Value at a glance.** Within each column the lit height + brightness (`dim`) = current value over
  `rowColour`/`rowTailColour`. You read a patch's gross shape — bright filter, dark resonance, fat envelopes —
  in one look. No panel does this.
- **Live modulation is *visible*.** Any destination the matrix is currently driving **blinks slowly**
  (`setupShortcutBlink` pattern). Cutoff swept by an LFO literally pulses. This is the feature a Virus panel
  cannot give you and four digits certainly cannot.
- **Edit.** Hold a pad → its abbreviation appears on the 7-seg (§4), gold knob fine-edits; or shift+pad jumps
  to the full menu entry (every param has one — non-negotiable #4).

CPU cost class: **cheap** (render-only; one grid repaint per UI tick, same as `PerformanceView` today).

### 3.2 MACRO layout — Hydrasynth-style performance macros

Borrowed from Hydrasynth's 8 macros, each driving multiple destinations with independent depth/curve
(`external-02` §1, §5.5). Implement as a new `ControlColumn` subclass `MacroColumn` mirroring `ModColumn`
(`column_controls/mod.h:24`).

| Element | Mapping | Backed by |
|---|---|---|
| 8 macro faders | 8 columns, 8 pads tall = an 8-step fader each; brightness = macro position | `ParamsForPerformance` + `ControlColumn::renderColumn` |
| Macro identity | each macro a distinct hue (8 via `fromHue`) | `rgb.h:55` |
| Macro → many dests | a macro is a synthetic `PatchSource`-like fan-out with per-dest depth/curve | mod matrix, [02](02-voice-and-modulation-architecture.md) |
| Live position | gold knob drives the held macro; pad tap snaps to a step | `ControlColumn::handlePad`/`handleVerticalEncoder` + `modEncoderAction` |
| at-limit | pad blinks fast | `setupShortcutBlink` (fast) |
| Depth/curve edit | hold macro pad → opens that macro's destination list as routes in §3.3 | reuse matrix editor |

Macros are the **live-performance core** ("assign 8, perform the whole patch from 8 controls"). On the 7-seg a
macro shows as a friendly 3-char name (e.g. `GRO`, `AIR`, `MPH`) via `setScrollingText`, never a raw param ID —
which is also the escape hatch for params whose names can't render literally (§4.3). This is where a
non-technical performer lives.

CPU cost class: **cheap** to render; macro fan-out cost is in the patcher ([02](02-voice-and-modulation-architecture.md)).

### 3.3 MOD-MATRIX-ON-PADS editor — the headline screen

The doc's centrepiece: put a **Hydrasynth-class matrix (source × destination × bipolar depth)** onto pads so
routings are *seen*, not menu-dived. The Deluge mod matrix is the **patcher + patch cables**; sources are the
`PatchSource` enum from HARD CONTEXT (`LFO_GLOBAL/LOCAL/GLOBAL2/LOCAL2`, `ENVELOPE_0/1`, `VELOCITY`, `NOTE`,
`SIDECHAIN`, `RANDOM`, `AFTERTOUCH`, `X`, `Y`). Destinations reuse the `param.h` shortcut coordinates (`:303`).

**Layout: sources down the left rail, destinations across, depth at the intersection.**

```
 MOD MATRIX     destinations (cell hue = destination's OWN family colour) ─────────────►
              | OSC  | FILTER | ENV  | LFO  | FX   | AMP  |                        | SIDEBAR
 src rail      c0 c1   c2 c3    c4 c5  c6 c7  c8 c9  c10 c11 c12 c13 c14 c15        |  16 17
 ┌─────────────────────────────────────────────────────────────────────────────  |
 LFO1  (mag)   ·  ·    ▓▼ ·     ·  ·   ·  ·   ·  ·   ░  ·    ·   ·   ·   ·          | [L1][+]
 LFO2  (mag)   ·  ·    ·  ·      ·  ·   ·  ·   ·  ·   ▒▲ ·    ·   ·   ·   ·          | [L2][+]
 ENV2  (mag)   ▓▲ ·    ·  ·      ·  ·   ·  ·   ·  ·   ·   ·   ·   ·   ·   ·          | [E2][+]
 VELO  (mag)   ·  ·    ░▲ ·      ·  ·   ·  ·   ·  ·   ·   ·   ·   ·   ·   ·          | [VL][+]
 AFTT  (mag)   ·  ·    ·  ·      ·  ·   ▒▲ ·   ·  ·   ·   ·   ·   ·   ·   ·          | [AT][+]
 NOTE  (mag)   ·  ·    ▒▲ ·      ·  ·   ·  ·   ·  ·   ·   ·   ·   ·   ·   ·          | [NT][+]
 RAND  (mag)   ·  ·    ·  ·      ·  ·   ·  ·   ·  ·   ·   ·   ·   ·   ·   ·          | [RN][+]
 X / Y (mag)   ·  ·    ·  ·      ·  ·   ·  ·   ·  ·   ·   ·   ·   ·   ·   ·          | [XY][+]
 ───────────────────────────────────────────────────────────────────────────────  |
 lit cell = an active patch cable;  cell hue = dest family;  brightness = |depth|;  ▲ positive / ▼ negative
 a BLINKING cell = the route the gold knob is currently editing
```

| Rule | Encoding | Backed by |
|---|---|---|
| A cell = a patch cable | lit pad at (source-row, dest-col) | patcher patch-cable set ([02](02-voice-and-modulation-architecture.md)) |
| Depth magnitude | **brightness** of the cell | `RGB::dim`/`adjustFractional` over the dest family colour |
| Depth sign (bipolar) | a **per-digit dot** + `-` glyph on the 7-seg; ▲/▼ in the mockup is the mental model | `drawDot` bitmask (`.cpp:350-356`); `-` glyph (`encodeText`) |
| The cell I'm editing | **blinks** while gold knob sets depth | `setupShortcutBlink` + `modEncoderAction` |
| Create a route | **two-finger chord**: tap a source pad in the left rail, then a dest pad; cell lights, gold knob sets depth | reuses pad chord + `param.h` dest map; "knob-grab" idea (`external-02` §2) |
| Delete a route | hold cell + shift, or turn depth to 0 | depth 0 ⇒ remove cable |
| Dest unavailable in mode | `RGB::greyOut()` | `rgb.h:148` |
| Page destination banks | `secondLayerShortcutsToggled` | `sound_editor.h:114` |

Why this beats the competitors' matrix UX: on the Virus/Hydra you scroll a *list* of routes one line at a time
on a small screen. Here **all live routes are visible simultaneously, colour-coded by what they touch, with
depth shown as brightness** — the entire modulation state of the patch is one glance. Pair it with §3.1 (where
the *destination* column blinks because it's being modulated) and cause/effect is legible from across a stage.

Borrow the Hydra "**mod-slots-as-destinations**" idea (`external-02` §1): allow a route's depth to itself be a
matrix destination (mod-of-mod). On this grid that is just another lit cell whose dest-column is a route — no
new UI.

CPU cost class: **cheap** to render; the patcher already evaluates these routes per block, we only draw them.
(Per-voice fan-out cost is the [02](02-voice-and-modulation-architecture.md) budget concern, not a UX one.)

### 3.4 PERFORMANCE / SCENE layout — snapshots + morph

Borrowed from Novation "Animate" live-mod and the scene-morph idiom (`external-02` §2), and from the
value-recall/morph flow already documented in `docs/features/performance_view.md`. Implemented as a sidebar
`ControlColumn` (`SceneColumn`) plus the existing snapshot plumbing.

- **8 scene pads** in a sidebar column: each captures a *snapshot* of the full param vector (the same
  `{paramKind, paramID, value}` set the edit/matrix views read/write) into an `imageStore`-style buffer
  (`pad_leds.h:38`).
- **Tap a scene** = instant recall. **Hold + turn gold knob** = **morph** between current state and that scene
  (linear interpolation of every `currentKnobPosition` across the throw). The grid cross-fades via
  `PadLEDs::renderFade(progress)` (`pad_leds.h:111`); param values cross-fade via `RGB::blend`/`average` for the
  visual and the real per-block param interpolation for the audio ([01](01-platform-constraints.md)).
- **Animate pads.** Borrow Peak/Summit "Animate" (`external-02` §2): 1–2 sidebar pads = **momentary mod
  sources** held live (armed = lit, active = bright pulse via `flashMainPad`/blink). Latch vs momentary reuses
  `padPressHeld`.
- 7-seg shows scene number + 3-char name; morph shows a `0`–`99` you can ignore.

CPU cost class: **moderate** during a morph (re-interpolating the param vector per block), **cheap** at rest.
The interpolation rides the existing per-block param-update path ([01](01-platform-constraints.md)).

### 3.5 EXPRESSIVE KEYBOARD layout — isomorphic / in-key / chord / MPE

Almost entirely built (§1.6). We add performance polish, not infrastructure.

| Feature | Reuse | Add |
|---|---|---|
| Isomorphic grid | `KeyboardLayoutIsomorphic` (`isomorphic.h:24`) | per-note hue = scale degree; root brighter via `dim()` |
| In-scale (no wrong notes) | `KeyboardLayoutInKey` (`in_key.h:28`) | brightness ramp up the octaves |
| Chord modes | `KeyboardLayoutChord`/`ChordLibrary` (`chord_keyboard.h:43`, `chord_library.h:31`) | chord-type shown on 7-seg (3 chars) |
| MPE X/Y/pressure | pressure-sensing pads, MPE when enabled (`kNumExpressionDimensions=3`) | optional X/Y heat overlay: pads brighten with pressure as you play |
| Control strips beside keys | `ColumnControlsKeyboard` + existing `ControlColumn`s | bind those strips to the §3.2 macros |

A sidebar mode-pad flips between the keyboard and the §3.1–3.4 design/perform layouts without leaving the note
context — the "playable instrument" and "perform-the-mod" halves of the Virus-Ti experience side by side.

CPU cost class: **cheap** (existing keyboard render path).

---

## 4. The four digits — labelling param/value without becoming the bottleneck

> Rule: **the digits *confirm*; the pads *show*; the gold-knob rings *persist*.** You can mix an entire patch
> with the display off.

### 4.1 What the four digits do (and don't)

| Situation | 7-seg content | API |
|---|---|---|
| Resting in any layout | layout/patch name, scrolled once then idle | `setScrollingText(name, count=-1)` (`:55`) |
| Hold a pad / turn a knob | 3–4-char **param abbreviation**, then **value** | `setText` (`:35`) → `displayPopup`/`popupTextTemporary` (`:40,72`) |
| Editing a matrix depth | source/dest abbreviations alternate via `blinkAddition` two-layer text; **dot = sign** | `blinkAddition`+`justReplaceBottomLayer` (`:37`); `drawDot` |
| Out of range / clipping | value blinks **fast** | `doBlink` + `shouldBlinkFast` (`:36`) |
| Bipolar value sign | leading `-` glyph and/or a dot for negative (e.g. `-50`) | `encodeText` `-` case; `drawDot` |

The digits are **pull**, not **push**: they only ever describe the *one thing you just touched*. Global state
lives on the 128-pad parallel display and the two ring-LED readouts. This operationalises vision
non-negotiable #1 ("the display is a bonus, not a requirement").

### 4.2 The dots & per-digit blink as a free side-channel

`drawDot`'s high-nibble form is a 4-bit per-digit mask (`putDot`, `.cpp:350-356`), so we get **up to 4 boolean
indicators in parallel** with the value, plus `newBlinkMask` for per-digit blink phase. Spent deliberately:

| Indicator | Encoding |
|---|---|
| Value is bipolar-negative | dot on digit 0 (or `-` glyph) |
| Param is a live mod target | a digit blinks slowly (`newBlinkMask`, slow) |
| Value at hard limit | digits blink fast (`shouldBlinkFast`) |
| Fine-edit mode (shift held) | dot on digit 3 |

### 4.3 7-segment abbreviation conventions (the glyph reality)

The glyph set is `numberSegments[10]` + `letterSegments[]` (`seven_segment.cpp:61-123`, upper/lower via
`enableLowercase()`/`disableLowercase()`, `seven_segment.h:84-85`) plus the `encodeText` specials
(`-_'!^#` + flat, `.cpp:448-496`). 7-seg renders a clean `A b C d E F H L P U` etc., but **K, M, V, W, X, Z
have no honest glyph** and `S`≈`5`, `B`≈`8`, `O`≈`0`, `I`≈`1`. The abbreviation table must therefore be chosen
from *renderable, unambiguous* tokens (extend the param-name abbreviations already in firmware rather than
inventing fresh ones). Examples:

| Param | Abbrev | Param | Abbrev |
|---|---|---|---|
| Cutoff | `CUT` | LFO1 rate | `LF1` |
| Resonance | `RES` | LFO2 rate | `LF2` |
| Filter drive | `dRU` (V→U) | Env1 attack | `A1` |
| Osc1 pitch | `OS1` | Env1 release | `R1` |
| Osc2 pitch | `OS2` | Reverb | `RU` / `rEU` |
| Pulse width | `PUL` | Delay | `dLY` |
| FM amount | `FA` | Distortion/fold | `FLd` |
| Detune (supersaw) | `dEt` | Level | `LEU` |
| SVF morph | `MPH`→ render `oPH`/`PHA` | Pan | `PAn` |

Where a true letter is impossible (V, M, W) **prefer the macro name** — a designer-chosen renderable word —
which is exactly why §3.2 macros carry friendly 3-char names. When even that fails, fall back to a **numbered
family code** using the dot as a family/index separator: `F.1` (filter 1), `o.2` (osc 2), `L.3` (LFO 3). Long
names just `setScrollingText` once on long-press.

---

## 5. Borrowed ideas, mapped to our APIs (translation table)

| Source synth | Idea (`external-02`) | Our translation | Backed by |
|---|---|---|---|
| **Hydrasynth** | 8 macros, each → many dests, independent depth/curve | §3.2 `MacroColumn`; macro = synthetic fan-out source | `ControlColumn` + patcher |
| **Hydrasynth** | bipolar depth with visual feedback | §3.3 cell brightness = \|depth\|, dot/`-` = sign | `RGB::dim`, `drawDot` |
| **Hydrasynth** | 32-route flat matrix, ~35 src × ~191 dest, FX/arp as dests | §3.3 matrix-on-pads; all live routes visible at once; reuse `param.h` dest map | patch cables |
| **Hydrasynth** | mod-slots-as-destinations (mod-of-mod) | §3.3 a route's depth is itself a dest cell | patcher (no new UI) |
| **Peak/Summit** | quick-assign via "knob-grab" | §2.3 two-finger source+dest pad chord | pad chord + gold knob |
| **Peak/Summit** | "Animate" momentary live-mod buttons | §3.4 Animate pads (armed=lit, active=pulse) | `flashMainPad` + `padPressHeld` |
| **Iridium/Quantum** | per-pad colour feedback for routing/state | §2.2 destination-hued cells; §3.1 family banding | `RGB::fromHue` / `kelly` |
| **Iridium/Quantum** | front panel reconfigures to selected osc model | encoder/abbrev meanings switch with model; layout-picker | `displayPopup` + per-model param set |
| **Virus Ti** | one panel knob per frequent param | §2.3 hold-pad + gold-knob = a *temporary* dedicated knob for *any* param | gold knob + held-pad |

The throughline: where the reference synths spend **physical panel** or **screen lines**, we spend **pad
colour + brightness + blink in parallel**. We come out *ahead* on "see the whole modulation state at once" and
behind only on "instantaneous dedicated knob per param" — which §2.3's hold-to-grab gesture largely recovers.

---

## 6. What this needs from the engine (cross-doc dependencies)

- **Mod-matrix breadth** (more sources/dests, bipolar depth, macros-as-sources, mod-of-mod):
  [02 — voice/mod](02-voice-and-modulation-architecture.md).
- **Param families & IDs** to colour-band correctly: the `params::Kind`/`ParamType` taxonomy in
  `src/deluge/modulation/params/` consumed by `ParamsForPerformance` (`performance_view.h:49-51`) and the
  `param.h` shortcut tables (`:303-388`).
- **Per-block param interpolation** for scene morph: [01 — platform](01-platform-constraints.md).
- **Phasing.** This is **Phase 4** of [08 — roadmap](08-roadmap-and-phasing.md). Build order within Phase 4:
  (1) recolour/extend `PerformanceView` family banding (§3.1); (2) **matrix-on-pads (§3.3, the differentiator)**;
  (3) `MacroColumn` (§3.2); (4) scenes/morph + Animate (§3.4); (5) keyboard polish (§3.5).

## 7. Open questions / trade-offs

- **Blink overload.** Many simultaneously-modulated destinations = a forest of blinking pads = noise.
  Mitigation: blink only the *selected family's* live routes, or cap concurrent blinks; render the rest as a
  steady dim tint via `forTail()`.
- **8 values is coarse.** Columns are 8 pads → 8 visible steps (`dim`'s 8 right-shift levels). Fine value lives
  on the gold knob + ring LED + `displayPopup`; pads are coarse-by-design, per the existing `PerformanceView`
  precedent.
- **Two-finger route-create** vs accidental chords on the keyboard layout: gate route-creation to the matrix
  view only; never on `KeyboardScreen`.
- **Glyph honesty (§4.3).** Some param names will never render literally. The macro-naming escape hatch and
  numbered family codes are the answer; this constrains how we *name* things, not what we can *do*.
- **Sidebar contention.** Scenes, Animate, latch, and layout-mode all want the 2 sidebar columns
  (`renderSidebarPads`, `sendOutSidebarColours`). Resolve: make the **rightmost** sidebar column the global
  layout/mode switch, and the **inner** sidebar column context-dependent (scenes/Animate in §3.4, matrix
  source-rail in §3.3, aux elsewhere).

---

*Planning document — no engine code yet. Every recommendation is anchored to a verified type/method:
`SevenSegment` (`seven_segment.h`), `PadLEDs`/`imageStore`/`renderFade` (`pad_leds.h`), `RGB`
(`rgb.h:45-279`), `ParamsForPerformance`/`FXColumnPress`/`editingParam` (`performance_view.h:41-115`),
`SoundEditor::setupShortcutBlink`/`potentialShortcutPadAction` (`sound_editor.h:90,125`), the `param.h`
shortcut tables (`:303-388`), `ControlColumn`/`ModColumn` (`column_controls/`), `KeyboardLayout`
(`keyboard/layout.h`), `View::modEncoderAction` + `indicator_leds` ring LEDs. External UX claims carry their
source URLs via `research/external-02-hydra-peak-iridium.md`.*
