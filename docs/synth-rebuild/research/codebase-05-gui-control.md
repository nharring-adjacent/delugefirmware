# Codebase Recon 05 — Hands-On Control Surface (7-seg + 8×16 RGB grid + encoders)

Target hardware for this rebuild: **4-digit 7-segment unit (no OLED)**. The live-performance UX must
therefore lean on the **8×16 RGB pad grid** (colour / intensity / blink) plus the encoders and gold
(mod) knobs. This brief maps exactly what each surface can do, cites the real APIs, and recommends a
concrete scheme for exposing many synth params + a mod matrix on a 4-digit display.

Grid constants (`src/definitions_cxx.hpp`): `kNumericDisplayLength = 4` (line 471). The main pad area is
`kDisplayWidth` (16) × `kDisplayHeight` (8); the sidebar adds `kSideBarWidth` columns. Buffers are sized
`[kDisplayHeight][kDisplayWidth + kSideBarWidth]` throughout.

---

## 1. The 7-Segment Display — what 4 digits can render

Driver: `deluge::hid::display::SevenSegment` (`src/deluge/hid/display/seven_segment.{h,cpp}`), a subclass
of the abstract `Display` (`src/deluge/hid/display/display.h:43`). At runtime the global `display`
(`display.h:121`) is either a `SevenSegment` or `OLED`; `have7SEG()` / `haveOLED()` (`display.h:112-113`)
branch behaviour, and `displayPopup(shortLong[2], …)` (`display.h:66`) already picks the short string on
7-seg. **Per-segment model** (comment `seven_segment.cpp:44-58`): each digit is one `uint8_t`, bit 7
(`0x80`/`128`) is the decimal dot, bits 0–6 are the segments. Fonts: `numberSegments[10]`
(`seven_segment.cpp:61`) and `letterSegments[]` (lines 63-123, upper + lower variants;
`enableLowercase()`/`disableLowercase()` at `seven_segment.h:84-85`). Special glyphs in `encodeText`'s
switch (`seven_segment.cpp:448-496`): `-` `_` `'` `!` `^` `#` (sharp) and `FLAT_CHAR`.

### Capabilities

| Capability | API / mechanism | Notes |
|---|---|---|
| Show up to 4 chars | `setText(string_view, alignRight, drawDot, …)` `seven_segment.h:35` | `encodeText` clamps to `kNumericDisplayLength` (`.cpp:374`, `limitToDisplayLength`) |
| Number | `setTextAsNumber(int16_t, drawDot, doBlink)` `.cpp:556` | right-aligned via `intToString` |
| Slot/patch number with blink cursor | `setTextAsSlot(slot, subSlot, exists, doBlink, blinkPos, …)` `.cpp:563` | builds a per-digit blink mask (`blinkMask[3 - blinkPos] = 0`, line 579) |
| Per-digit decimal dot(s) | `drawDot` arg; `putDot`/`clearDot` `.cpp:346-370`; `setTextWithMultipleDots(text, vector<dotPositions>, …)` `.cpp:163` | `drawDot < 4` = single dot at that digit; **`drawDot` with high nibble `0b1000xxxx` is a 4-bit per-digit dot bitmask** (`.cpp:350-356`) — i.e. you can independently light any subset of the 4 dots |
| Blink (whole or masked) | `doBlink` + `newBlinkMask[kNumericDisplayLength]` on `setText` `seven_segment.h:35-37` | mask ANDs against segments (`.cpp:200-203`) so you can blink **specific segments/digits**; `blinkImmediately` starts blanked |
| Blink speed | `shouldBlinkFast` → `blinkSpeed` 1 (slow) or 2 (fast) `.cpp:209-214` | popups use `blinkSpeed` arg (`displayPopup(…, blinkSpeed)` `.cpp:589`) |
| Scrolling text | `setScrollingText(text, startPos, initialDelay=600, count=-1, fixedDot=255)` `.cpp:225` | stores up to 256 encoded chars (`NumericLayerScrollingText::text[256]`); `count<0` = scroll forever; `fixedDot` pins a dot at a fixed screen position |
| Transient popup | `displayPopup(text, numFlashes=3, …)` `.cpp:589`; `popupText`/`popupTextTemporary` `seven_segment.h:69-73` | flashes `numFlashes*2+1` times |
| Slide transition | `setNextTransitionDirection(±1)` `.cpp:585` then a `setText` → `NumericLayerScrollTransition` |
| Loading animation | `displayLoadingAnimation()` `.cpp:677` |
| Mirror to host | `render()` calls `HIDSysex::sendDisplayIfChanged()` `.cpp:669` and `getLast()` returns the live 4-byte segment array `seven_segment.h:61` |

**Layer model** (`hid/display/numeric_layer/`): the display is a stack of `NumericLayer`s
(`numeric_layer.h:23`, virtual `render`/`callBack`/`isNowOnTop`, each with a `fixedDot`).
`NumericLayerBasicText` holds `segments[4]`, `blinkedSegments[4]`, `blinkCount`, `blinkSpeed`
(`numeric_layer_basic_text.h:32-39`). `timerRoutine()` (`.cpp:618`) drives blink/scroll via
`TimerName::DISPLAY`. **Implication for performance UX:** the 4 digits are essentially a *value/label
readout*, not a control matrix. It can show a 3–4 char param abbreviation OR a 0–99/0–127 value, blink
individual digits/dots to signal state, and scroll a longer name on demand. All "which parameter / which
mod-slot" addressing must live on the pads, not the display.

---

## 2. Pad grid — addressing, colour, brightness, blink

### Scanning / addressing
`MatrixDriver` (`src/deluge/hid/matrix/matrix_driver.h:27`): `padAction(int32_t x, int32_t y, int32_t
velocity)` (line 33) is the single entry point for a pad press; `padStates[kDisplayWidth +
kSideBarWidth][kDisplayHeight]` (line 37) holds current pressed state; `isPadPressed(x,y)`. Velocity is
**full-range pressure** (the pads are velocity/pressure-sensing), not just on/off — usable for expressive
momentary control. `pad.cpp` is the low-level PIC pad packet handling. Hardware index mapping is
`idx = y + (x * kDisplayHeight)` (see `PadLEDs::flashMainPad`, `pad_leds.h:121`).

### Colour buffer (per-pad RGB)
`namespace PadLEDs` (`src/deluge/hid/led/pad_leds.h`) owns the framebuffer:

```
extern RGB image[kDisplayHeight][kDisplayWidth + kSideBarWidth];      // 255 = full brightness   (pad_leds.h:36)
extern uint8_t occupancyMask[kDisplayHeight][kDisplayWidth + kSideBarWidth]; // 64 = full occupancy (line 37)
extern RGB imageStore[kDisplayHeight*2][...];   // off-screen store for transitions/snapshots (line 38)
```

Each pad is a full 8-bit-per-channel `RGB` (`gui/colour/rgb.h`); the comment "255 = full brightness"
confirms **per-pad RGB with per-channel intensity is fully available** — colour AND brightness are the
same knob (scale the RGB triple). Key write/refresh API:

| Function | Purpose | Ref |
|---|---|---|
| `set(Cartesian pad, RGB colour)` | set one pad | `pad_leds.h:62` |
| `sortLedsForCol(x)` | push one column to hardware | `pad_leds.h:61` |
| `sendOutMainPadColours()` / `…Soon()` | flush main 16 cols | `pad_leds.h:70-71` |
| `sendOutSidebarColours()` / `…Soon()` | flush sidebar | `pad_leds.h:72-73` |
| `clearMainPadsWithoutSending()` / `clearColumnWithoutSending(x)` | clear | `pad_leds.h:67-68` |
| `prepareColour(x, y, RGB)` | apply greyout/dim before send | `pad_leds.h:105` |
| `setBrightnessLevel(uint8_t)` | global pad brightness | `pad_leds.h:83` |
| `setDimmerInterval` / `changeDimmerInterval` | global PWM dimming | `pad_leds.h:81-82` |
| `setGreyoutAmount(float)` / `reassessGreyout()` | fade "inactive" pads | `pad_leds.h:76,118` |

Views don't poke `image[][]` directly during normal redraw — they implement
`renderMainPads(whichRows, RGB image[][...], uint8_t occupancyMask[][...], drawUndefinedArea)` and
`renderSidebar(...)` (signature visible at `performance_view.h:75-78`), returning their colours into the
provided buffer.

### Brightness / intensity
`RGB` (`gui/colour/rgb.h`) is a plain 8-bit triple (`r,g,b`, `channel_max=255`), so **intensity = scaling
the triple** (no separate brightness byte per pad). The class supplies all the transforms you need, all
`constexpr`:
- `dim(level=1)` (`rgb.h:123`) — right-shifts each channel by `level` (so 8 discrete brightness steps; ideal for value = pad-row).
- `adjust(intensity, brightnessDivider)` (`rgb.h:259`) and `adjustFractional(num, div)` (`rgb.h:269`) — continuous intensity scaling, the cleanest "value→brightness" knob.
- `forTail()` (`rgb.h:84`) — derives the dim companion used as `rowTailColour`; `forBlur()` (`rgb.h:96`); `greyOut(proportion)` (`rgb.h:148`) — the inactive/greyed look.
- `blend(a, b, index)` / `blend2(...)` (`rgb.h:166,181`) and `average(a, b)` (`rgb.h:110`) — for scene-morph cross-fades (R5).
- `fromHue(hue)` / `fromHuePastel(hue)` (`rgb.h:55,63`), `monochrome(brightness)` (`rgb.h:45`), `rotate()` (`rgb.h:279`, complementary colour at equal brightness).

The codebase models a bright/dim pair explicitly: `ParamsForPerformance` carries both a `rowColour` and a
`rowTailColour` (`performance_view.h:54-55`). `PadLEDs::prepareColour(x,y,RGB)` (`pad_leds.h:105`) applies
greyout/dim before sending. Net: you have **continuous per-pad intensity** by choosing/scaling the RGB
value, with ready-made helpers for every case above.

### Blink / flash
Two distinct mechanisms:
1. **Hardware momentary flash** — `PadLEDs::flashMainPad(x, y, colour=0)` (`pad_leds.h:120-127`) → PIC
   `flashMainPad` / `flashMainPadWithColourIdx`. One-shot highlight of a single pad.
2. **Software periodic blink** — driven by views on the UI timer. `SoundEditor` is the canonical example:
   `setupShortcutBlink(x, y, frequency, colour)` (`sound_editor.h:90`), `blinkShortcut()` (line 124),
   `shortcutBlinkCounter` (line 101), and per-row source-blink tables
   `sourceShortcutBlinkFrequencies[2][kDisplayHeight]` / `sourceShortcutBlinkColours[2][kDisplayHeight]`
   (lines 185-186). So **per-pad blink at chosen frequency and colour already exists** as a reusable
   pattern (timer toggles the pad between its colour and off/another colour in the render path).
3. **Tick / playhead squares** — `setTickSquares(squares, colours)` / `clearTickSquares()`
   (`pad_leds.h:106-107`) animate a moving column (useful for an LFO/step playhead overlay).

There is also `flashCursor` (`pad_leds.h:50`, `FLASH_CURSOR_FAST/OFF/SLOW` macros lines 24-26).

---

## 3. Existing hands-on parameter control

### 3a. Performance View — the existing "synth performance" surface
`PerformanceView` (`src/deluge/gui/views/performance_view.{h,cpp}`, ~2080 lines of cpp). It is the
closest thing to what this rebuild wants and the best template.

- **Layout**: 16 columns × 8 rows. Each of the 16 columns is bound to **one parameter**; the 8 pads in
  the column are 8 discrete values (top = high). State per column: `FXColumnPress fxPress[kDisplayWidth]`
  (`performance_view.h:119`) with `previousKnobPosition`, `currentKnobPosition`, `yDisplay`,
  `timeLastPadPress`, `padPressHeld` (struct at `performance_view.h:41-47`).
- **Param binding**: `ParamsForPerformance { params::Kind paramKind; params::ParamType paramID; xDisplay;
  yDisplay; RGB rowColour; RGB rowTailColour; }` (`performance_view.h:49-56`). The default layout is a
  hard-coded table in `performance_view.cpp` (≈line 78 onward) mapping columns to global unpatched FX
  params, each with its own colour, e.g.
  `{Kind::UNPATCHED_GLOBAL, UNPATCHED_LPF_FREQ, 8, 7, colours::red, …}`,
  `UNPATCHED_LPF_RES`, `UNPATCHED_HPF_FREQ`, `UNPATCHED_REVERB_SEND_AMOUNT`, `UNPATCHED_DELAY_AMOUNT/RATE`,
  `UNPATCHED_MOD_FX_RATE/DEPTH/FEEDBACK/OFFSET`, `UNPATCHED_SAMPLE_RATE_REDUCTION`, etc.
- **Momentary vs latch**: `padPressHeld` (struct) distinguishes a held (momentary) press from a latched
  value; `timeLastPadPress` enables hold detection. A press computes a knob position from the pad row
  (pad row → 0..max value). `editingParam` (`performance_view.h:115`) toggles between *performing* and
  *editing which param a column controls*.
- **Colour coding**: column colour = parameter identity; the lit pad in a column = current value level;
  unlit/tail colour = the rest of the range (the `rowColour`/`rowTailColour` pair).
- **Persistence**: per-column defaults are serialised (`writeDefaultFXParamToFile`,
  `readDefaultFXParamFromFile`, `backupXMLDefaultFXPress[kDisplayWidth]`, `performance_view.h:164-183`),
  and there is a "Performance Editor" menu (`gui/menu_item/performance_session_view/editing_mode.h`).
- **Doc**: `docs/features/performance_view.md` describes the column model and a **morph/value-recall**
  flow — directly relevant to the snapshot/morph recommendation below.

### 3b. Keyboard layouts + column controls
`src/deluge/gui/ui/keyboard/` — `keyboard_screen.{h,cpp}` host; layouts in `layout/`: `isomorphic`,
`in_key`, `piano`, `chord_keyboard`, `chord_library`, `norns`, `velocity_drums`. The reusable pattern of
interest is **column controls**: dedicated leftmost/rightmost pad columns that act as continuous faders /
mode selectors while the rest of the grid plays notes.

- Base class `ControlColumn` (`gui/ui/keyboard/column_controls/control_column.h:32`, namespace
  `deluge::gui::ui::keyboard::controls`) has four pure-virtuals (`control_column.h:34-39`):
  `renderColumn(RGB image[][kDisplayWidth + kSideBarWidth], int32_t column, KeyboardLayout*)`,
  `handlePad(ModelStackWithTimelineCounter*, PressedPad, KeyboardLayout*)`,
  `handleVerticalEncoder(int8_t pad, int32_t offset)`, and `handleLeavingColumn(...)`. So a column owns its
  8 pads' colours and its own press + encoder handling. Subclasses (`column_controls/`): `ModColumn`
  (mod-wheel fader — `mod.h:24`, with `modMax/modMin/modStep/storedMod`, 7-step fader over a 0..127 range),
  `VelocityColumn` (`velocity.*`), `ChordColumn`/`ChordMemColumn`/`SongChordMemColumn` (`chord*.*`),
  `ScaleModeColumn` (`scale_mode.*`), `DXColumn` (`dx.*`), `SessionColumn` (`session.*`).
- The host mixin is `ColumnControlsKeyboard : public KeyboardLayout`
  (`gui/ui/keyboard/layout/column_controls.h:46`); it tracks `leftColHeld`/`rightColHeld`
  (`column_controls.h:78-79`), renders the sidebar (`renderSidebarPads`, line 72), and cycles the active
  `ColumnControlFunction` (`nextControlFunction`/`prevControlFunction`/`stepControlFunction`, lines 68-70).
  The selection/placement state lives in `column_control_state.h` — a clean, extensible registry of
  "a pad column = one continuous control" that any new performance layout can subclass.

**This `ControlColumn` abstraction is the single most reusable building block for a performance synth:**
each column already self-renders an 8-step fader with its own colour and handles its own presses.

### 3c. The param→pad shortcut grid (menu shortcuts / automation / MIDI-follow)
`src/deluge/modulation/params/param.h:302-388` defines four `[kDisplayWidth][kDisplayHeight]` tables that
map **every editable synth parameter to a fixed (x,y) pad**:
`patchedParamShortcuts`, `patchedParamShortcutsSecondLayer`, `unpatchedNonGlobalParamShortcuts`,
`unpatchedGlobalParamShortcuts` (e.g. `patchedParamShortcuts[..] = { Param::Local::OSC_A_VOLUME, … }`).
This is the same grid the gold display uses for "hold shift + tap a pad to jump to that param's menu". It
is consumed by:
- `SoundEditor` (`gui/ui/sound_editor.{h,cpp}`) — `potentialShortcutPadAction(x,y,on)`
  (`sound_editor.h:125`), `setupShortcutsBlinkFromTable(currentItem, items[kDisplayWidth][kDisplayHeight])`
  (line 174), and blink state described in §2. **Holding a shortcut pad enters that param; the grid blinks
  to show where things are.** `secondLayerShortcutsToggled` (line 114) flips to the second-layer grid.
- `AutomationView` (`gui/views/automation_view.cpp`) — same shortcut grid for choosing which param to
  automate, then the 16×8 grid becomes a value/automation lane editor.
- `io/midi/midi_follow.cpp` — same grid maps incoming CCs to params.

**This is the existing canonical "params on pads" map** and the natural backbone for a mod-matrix / macro
overlay: the firmware already agrees on *which pad means which parameter*.

### 3d. Gold (mod) knobs and encoders
Encoders enum `EncoderName` (`src/deluge/hid/encoders.h:28`): `SCROLL_Y, SCROLL_X, TEMPO, SELECT,
MAX_FUNCTION_ENCODERS, MOD_0, MAX_ENCODER` — i.e. the four function encoders (two scroll, tempo, select)
plus the mod (gold) encoders starting at `MOD_0`. There are `kNumModButtons` gold knobs (used in
`processing/sound/sound.cpp:2912+` loops); each gold knob has a push-button (`Button::MOD_ENCODER_0/1`,
`button.h:50-51`).

- **Gold-knob editing** runs through `View::modEncoderAction(whichModEncoder, offset)` and
  `View::modEncoderButtonAction(...)` / `modButtonAction(...)` (`gui/views/view.h`), with
  `setKnobIndicatorLevel(...)` / `setModLedStates(...)` driving the ring LEDs around each knob. The two
  gold knobs are normally bound to a *pair* of params chosen by which "mod button" row is selected
  (`sound.cpp` maintains the mapping over `kNumModButtons`).
- **Knob indicator LEDs**: `hid/led/indicator_leds.{h,cpp}` — `setKnobIndicatorLevel`, `setLedState`,
  `blinkLed`, `ledBlinkTimeout` (the last is called from `displayPopup`, `seven_segment.cpp:604`). These
  rings give a second, always-visible value readout per gold knob, independent of the 4 digits.
- **Buttons / shift / sidebar**: `hid/buttons.{h,cpp}` — `isShiftButtonPressed()` (`buttons.h:29`),
  `isShiftStuck()` (sticky shift), `isAnyOfButtonsPressed({...})`, `buttonAction(Button, on, …)`.
  `Button` constants (`hid/button.h`) include `SHIFT`, `AFFECT_ENTIRE`, `SYNTH`, `KEYBOARD`,
  `MOD_ENCODER_0/1`, `SELECT_ENC`. Shift is the universal modifier (doubles every pad/encoder), and
  `AFFECT_ENTIRE` already means "apply to the whole instrument vs one note" — both directly reusable as
  performance modifiers.

### 3e. Colour palette / intensity model
`src/deluge/gui/colour/`:
- `RGB` struct + transforms in `rgb.h`/`rgb.cpp` (8-bit per channel; "255 = full brightness"). Intensity
  is achieved by scaling the triple; `rowColour`/`rowTailColour` (§3a) is the established bright/dim pair.
- `palette.h` — ~70 named `Colour`s in `deluge::gui::colours` (`black, grey, red, red_dull, orange,
  yellow, lime, green, turquoise, cyan, blue, purple, magenta, pink, amber, enabled, midi_command,
  selected_drum, …`), plus `colours::pastel::{orange,yellow,green,blue,pink,…}` (good for "dim/tail"
  variants) and a large `colours::kelly::*` set of **maximally-distinct** colours (vivid_yellow,
  strong_purple, vivid_orange, …) — ideal for "one colour per parameter family" where pads must be told
  apart at a glance.

---

## 4. Recommendations — many params + mod matrix on a 4-digit unit

Design rule from `docs/dev/ux_principles.md` and the existing code: **the grid is the addressing/visual
layer; the 4 digits are a transient value/label readout; the gold-knob rings are a second persistent
readout.** Encode meaning on pads as the task suggests — **colour = parameter family, intensity = value,
blink = actively modulated.** All of the following reuse APIs found above.

### R1 — Param-family colour map (colour = family, intensity = value)
Extend the Performance-View column model (`ParamsForPerformance`, `FXColumnPress`) but assign **colour by
family** using `colours::kelly::*` for distinctness: OSC = vivid_yellow, FILTER = vivid_red, ENV =
vivid_green, LFO = strong_blue, FX = vivid_orange, AMP = strong_purple, etc. Within a column the lit pad =
value (reuse the pad-row→value math already in `performance_view.cpp`), and use `rowColour`/`rowTailColour`
(bright vs `pastel::` dim) so the *whole* range stays readable. This gives 16 simultaneous continuous
controls with zero display dependence; the 4 digits only echo the value of the **last-touched** pad via
`setTextAsNumber(value, drawDot)` (`seven_segment.cpp:556`) and the family abbreviation via
`setScrollingText` on a long-press.

### R2 — "Blink = actively modulated" overlay
Reuse the SoundEditor blink machinery (`setupShortcutBlink`/`blinkShortcut`/`shortcutBlinkCounter`,
`sound_editor.h:90,101,124`) in the performance grid: any pad/column whose param currently has a live
modulation routing **blinks slowly** in its family colour; blink *fast* when the modulation is at a peak
(drive `blinkLed`/per-pad toggle from the mod source's current value). On the 4 digits, mirror this with a
blinking dot: `setText(value, drawDot=…, doBlink=true, shouldBlinkFast=…)` — and remember the dot field
accepts a **4-bit per-digit bitmask** (`putDot`, `seven_segment.cpp:350-356`), so e.g. the rightmost dot
can blink to mean "this value is being modulated right now."

### R3 — Mod-matrix-on-pads editor (the centerpiece)
Model the Virus/Hydra mod matrix as a **source × destination grid**, reusing the existing param→pad map
(`param.h` shortcut tables, §3c) for destinations:
- **Pick a source**: dedicate the sidebar (or a `ControlColumn`, §3b) to the mod sources (LFO1/2,
  ENV1/2, velocity, modwheel, aftertouch, random…), one pad each, coloured by source.
- **Pick a destination**: with a source held, the main 16×8 grid lights every routable param at its
  `patchedParamShortcuts[x][y]` position; tap a destination pad to create/select that routing. The pad's
  **intensity = current routing depth**; **blink = bipolar/negative depth**.
- **Set depth**: turn a **gold knob** to set depth (`View::modEncoderAction`), with the knob's ring LED
  (`setKnobIndicatorLevel`) and the 4 digits (`setTextAsNumber` with sign via the `-` glyph,
  `encodeText` case `'-'`) showing the value. This needs zero new display tech — it is exactly the
  shortcut-grid + gold-knob flow already in `SoundEditor`, re-skinned as a matrix.
- Use the existing `secondLayerShortcutsToggled` toggle (`sound_editor.h:114`) to page between
  destination banks if >128 destinations are needed.

### R4 — Macro pads (Virus-style)
Add a `ControlColumn` subclass `MacroColumn` (mirror `ModColumn`, `column_controls/mod.{h,cpp}`): 8 pads =
8 macros, each macro fans out to several (param, depth) pairs stored like `ParamsForPerformance`. Pad
intensity = macro position; a held macro pad + the gold knob nudges all its targets. Macros are the
answer to "many params, 4 digits": one gesture moves a curated bundle, and the digits just name the macro
(`setScrollingText`).

### R5 — Scene / snapshot morph
The Performance View already serialises full column state and `docs/features/performance_view.md`
documents a value-recall/morph. Generalise to **8 scene pads** (a sidebar `ControlColumn`): each scene
captures the full param set into an `imageStore`-style snapshot (the `imageStore[kDisplayHeight*2][…]`
buffer, `pad_leds.h:38`, already exists for off-screen state and transition rendering). A gold knob
**morphs** between the current state and a target scene (linear interp of every `currentKnobPosition`);
the grid cross-fades colours via `renderFade(progress)` (`pad_leds.h:111`) and the 4 digits show
`"50"`-style morph percent. This delivers Virus-Ti-class "snapshot morph" with the existing
snapshot/transition plumbing.

### R6 — Display-budget conventions (4 digits)
- **Idle**: scroll the patch name (`setScrollingText`, count=-1) or show a 4-char abbrev.
- **On touch**: `displayPopup`/`popupTextTemporary` the value for a beat, then revert — popups already
  layer over the live display (`popupActive`, `seven_segment.cpp`).
- **Editing param**: blink the chosen digit (`setTextAsSlot`-style masked blink, `.cpp:563`) to confirm
  edit focus.
- **Persistent state lives on LEDs, not digits**: gold-knob rings (`indicator_leds`) for the two focused
  values; pad colour/intensity/blink for everything else. The digits are a *spotlight*, never the map.

### Key reuse summary
| Need | Reuse |
|---|---|
| 16 continuous controls | `PerformanceView` `FXColumnPress` + `ParamsForPerformance` |
| Self-rendering fader columns | `ControlColumn`/`ModColumn` (`column_controls/`) |
| Param→pad addressing | `param.h` shortcut tables + `SoundEditor::potentialShortcutPadAction` |
| Per-pad blink (modulated/selected) | `SoundEditor::setupShortcutBlink` + `blinkShortcut` |
| Depth editing + 2nd readout | `View::modEncoderAction` + `indicator_leds::setKnobIndicatorLevel` |
| Distinct family colours / dim tails | `colours::kelly::*` + `colours::pastel::*` + `rowTailColour` |
| Snapshot / morph | `imageStore` + `renderFade` + Performance View serialisation |
| Value/label readout | `SevenSegment::setText/setTextAsNumber/setScrollingText` + per-digit dot bitmask |

---

### File index
- 7-seg: `src/deluge/hid/display/seven_segment.{h,cpp}`, `display.h`, `numeric_layer/*`
- Pads/LEDs: `src/deluge/hid/matrix/matrix_driver.{h,cpp}`, `pad.cpp`, `src/deluge/hid/led/pad_leds.{h,cpp}`, `indicator_leds.{h,cpp}`
- Colour: `src/deluge/gui/colour/{rgb.h,rgb.cpp,palette.h}`
- Encoders/buttons: `src/deluge/hid/{encoders.h,buttons.{h,cpp},button.h}`
- Performance View: `src/deluge/gui/views/performance_view.{h,cpp}`; doc `docs/features/performance_view.md`
- Keyboard/column controls: `src/deluge/gui/ui/keyboard/{keyboard_screen.*,layout/*,column_controls/*}`
- Param→pad map: `src/deluge/modulation/params/param.h:302-388`; `src/deluge/gui/ui/sound_editor.{h,cpp}`; `src/deluge/gui/views/automation_view.cpp`
- UX: `docs/dev/ux_principles.md`
