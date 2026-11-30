# UI/UX comparison: OpenOSC (ZT703S/ZT706S) and OpenScopemeter (HDS25S)

Goal (owner): make our UI follow OpenOSC's as closely as the HDS25S hardware allows, so users and later work can
lean on its design. Written 2026-11-30 from OpenOSC's README, wiki, docs, screenshots and key handlers (read, not
copied) and from our README, AGENTS.md, UI previews and real screenshots. No hardware was touched. Statements
marked **(guess)** are not checked against code or the scope.

**Read at:** OpenOSC main `83af8b8` (2026-11-30 13:51 UTC, "DMM trend: Ω unit, break curve at OL, thicker line"; after release
v0.22.10, before v0.22.11), reconstructed from commit times: the last main commit before this file was added at 15:13 UTC.
Later reads: [openosc-prs-issues.md](openosc-prs-issues.md) (`b6f90b3`, v0.22.12) and its evening delta (`2ada125`, v0.22.13).
Since then: OpenOSC's menu plan keeps one fixed structure with every path unchanged (item 6 and per-area section 2,
"Menu structure"; see its delta, #201), and 20:1 and 200:1 probe presets shipped (section 2, "Probe"; our owner decision stands).

Licence note: OpenOSC is GPL-3.0 (its README), and our repo is GPL-3.0 too (Hardware-OpenScopemeter AGENTS.md:
chosen so OpenOSC code can be reused, with notices kept). Behaviour descriptions here are our own words either way.

Effort: S = under a day, M = a few days, L = a week or more. Priority: P1 = do first, P2 = next, P3 = later,
P4 = optional or probably never.

## Status

The study was written before the key work; the tables below describe "Ours" as it was then. **Built and merged
2026-11-30** (current behaviour: [user-guide.md](user-guide.md)): the arrow modes with cards (F1 Scale, F2 Position,
F3 Trigger, F4 Analyze/Cursor), the key event layer (hold, repeat, release) and `:SYSTem:KEY`, long-press actions,
Auto Setup on AUTO, System = Settings, the horizontal position, the shared progress bar. These are top-10 items 1, 2
and 5 and most of 6; items 3 (per-channel readouts), 4 (meter panel), 8, 9 and 10 are not built, and 7 only in part ("Run first" and similar toasts).

## Decided already (not up for change here)

- **Scope arrow-key modes from OpenOSC** (built): F1 Scale (Up/Down V/div, Left/Right time/div), F2 Position (Up/Down
  channel zero, Left/Right pan), F3 Trigger (Up/Down level, Left/Right pretrigger). Parts of OpenOSC's design that go
  with it: press the same F-key again to switch channel (F1, F2) or cycle Auto/Normal/Single (F3), cards that show
  what the arrows do, F4 Analyze/Cursor, long-press actions.
- **Meter**: big reading is the default view, CH1/2 toggles the trend, a single HOR press leaves current mode and
  a double press enters it (never selected unasked), F3 cycles Res/Cont/Diode with icons.

## Top 10 changes to make first

| # | Change | Effort | Priority | Why |
|---|---|---|---|---|
| 1 | **Key event layer**: short press, hold (1 s), repeat (after 0.4 s, every 80 ms), power-hold progress bar; `:SYSTem:KEY <name>[,<ms>]` for scripts | S | P1 | Enabler for most items below; our keys have no hold or repeat today (the 0.4 s double-step is a workaround) |
| 2 | **Scope cards and long-press actions** that go with the decided arrow modes: card text "Scale CH1 / 2V 20us", "Position / CH1 DC x1", "Trigger / CH1 AUTO", "Analyze"; hold F1 probe, hold F2 home view, hold F3 level 50 % (and pretrigger 50 %), F4 steps the cursor line | M | P1 | Same design, same muscle memory; coordinate with the other agent (see "Knock-on effects") |
| 3 | **Per-channel measurement readouts** (two per channel, channel-coloured, in the footer row) instead of the overlay panel that hides the trace | M | P1 | OpenOSC's most visible scope idea; our footer goes free once V/div moves to the F1 card |
| 4 | **Meter panel and a way to Settings from the meter**: Range Auto/Manual, Statistics, Bar, Display, Hold, Reset statistics, plus brightness/auto-off | M | P1 | Today the meter has no menu and its System key only toggles a debug line, so brightness and auto-off are reachable only from the scope |
| 5 | **Auto Setup on AUTO** (tap starts, tap cancels) and move the generator output toggle elsewhere | M-L | P2 | Handheld users expect it; OpenOSC Quick profile; needs the owner's decision on the Auto key (it is the generator toggle now) |
| 6 | **Contextual panels** (the panel of the selected control) with our dedicated keys as shortcuts, System = Settings | M | P2 | OpenOSC's structure (5-12 row panels) is shorter than our 10-entry tree; needs an owner decision on key roles |
| 7 | **"Action unavailable" and usage toasts** that say why a key did nothing (Position while stopped, current path, decode needs Run...) | S | P2 | We have many muted or limited features; silent keys read as bugs |
| 8 | **Meter extras**: HOLD modes (Manual, Delayed, Stable, Auto), mAh charge counter in DC current, numbers on the bar scale, jack hint (`COM+V`, `COM+mA`), trend span on Up/Down | S-M | P2 | All MCU-side, no hardware limit; the charge counter fits the owner's battery work |
| 9 | **Decoder table and split view**, F1-F4 decoder cards (Proto, View, Jump, Scope), UART format rows (data bits, parity, stop, idle) | M | P2 | A table needs no alignment with the trace, which fixes the running-mode mismatch we documented |
| 10 | **Settings additions**: battery display Icon/Volts/Percent, battery gain and offset trim, idle backlight level, uptime in the header | S | P3 | Our battery reading is unverified and runs about 0.1 V high; volts display and a trim make that visible and fixable |

Next after these (in the tables): colour schemes (High contrast, Daylight, Amber) by palette swap; generator
frequency steps on the 1-2-...-9 grid and a Hz/kHz/MHz unit key; Mode hold for scope/generator; Bode first as a
host tool; FFT, X-Y and MATH only as MCU-drawn full-screen views, later.

## Hardware limits that decide what can be adopted

| Limit | Effect on the UI |
|---|---|
| Stock FPGA bitstream draws graticule and trace (x 10-311, y 19-220) | We cannot restyle the grid, add persistence, density, glow, square grid or X-Y drawing; the MCU can only overlay opaque pixels (non-zero values) |
| 4 bits per pixel, 13 usable colours; the same palette registers colour the FPGA trace and grid | Themes are palette swaps only (cheap); no anti-aliased fonts, no per-element RGB themes with 13+ colours |
| 8K record (4000 or 8000 points), deep read stops/restarts the acquisition | No 64K-512K record choice, no Zoom & Pan beyond the FPGA's own window (research item), FFT/MATH/decode only on stopped or short reads |
| Measurements come from FPGA registers (12 items per channel) | Footer readouts are possible; OpenOSC's computed items (duty, pulse count, AC RMS) and counter are not, unless computed from the 8K read |
| Edge trigger only in our code (stock FPGA trigger word) | No Pulse width, Runt, Rise/fall, Video trigger types, no noise-reject row (already removed, stock has none) |
| Keys: 18 plus power | Key layer built 2026-11-30 (hold, repeat, release); the power-hold progress bar is the shared progress box |
| Generator through FPGA, 1 Hz-10 MHz, amplitude and offset set | No AWG, Level profiles or DAC-code rows; amplitude and offset rows stay |
| Meter chip U15: commands step range upward (0x03), no per-key group model | Range Down is "step until the frames show it" (as `:DMM:RANGE` does); current stays a deliberate two-press |
| No file system we may use (`1:` is off limits) | No on-device CSV, screenshots, sessions, waveform files, theme JSON, AWG files; use USB/BLE and host tools |
| RAM about 7.8 KB above the stack reservation | Table views and decode lists must reuse the record buffer |

## Keypad mapping

OpenOSC has 13 keys: F1-F4, MENU, Up/Down/Left/Right, MODE, HOLD/SAVE, AUTO/RANGE, REL (power on hold). We have 18
plus power, so five of ours have no OpenOSC counterpart.

| OpenOSC key (short / hold) | Our nearest key | Notes |
|---|---|---|
| F1-F4 | F1-F4 | Scope: Scale, Position, Trigger, Analyze/Cursor. Meter: function groups. Generator: Wave, Frequency, Params, Output. Holds need item 1 |
| MENU (panel of the selected control / Settings) | System (and Measure) | Our System opens the whole tree today. See item 6 |
| Arrows (repeat 0.4 s, then 80 ms) | Arrows | Repeat needs item 1 |
| MODE (cycle; hold 1 s: scope <-> generator) | Mode | Same cycle already; hold needs item 1 |
| HOLD/SAVE (scope Run/Stop, meter Hold, generator output; hold: screenshot) | Play/Pause (and Save) | Ours: Play/Pause = Run/Stop, meter Hold, generator output. Save takes a screenshot into the scope's data flash (20 PNGs, 2026-11-30), on any screen |
| AUTO/RANGE (scope Auto Setup or Zoom&Pan hold; meter range step, hold: autorange) | Auto (scope/generator), Measure (meter range step), Auto (meter autorange) | Our Auto is the generator toggle on the scope today |
| REL (scope footer pages, meter REL; hold: power) | Trig on the meter (REL); Power | No footer pages needed if readouts fit (item 3) |
| none | CH1/2 | Scope: CH2 on/off today; meter: trend (decided) |
| none | HOR | Scope: next timebase today (duplicates F1 Left/Right once Scale mode exists); meter: current guard (decided) |
| none | Trig | Scope: edge toggle today; meter: REL |
| none | Back | Scope: cursor select today; menus: leave. With F4 cycling the cursor line, Back is free again |
| none | Measure | Scope: measurement menu; meter: range step |
| none | Save | Screenshot (PNG) into the data flash, on every screen |

## Per-area comparison

### 1. Scope screen layout

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Status bar | Left pill with run state in colour (TRIG'D green, AUTO amber, STOP/HOLD/SINGLE red); trigger summary (edge icon, channel number, level); fps or sample rate (optional); record-memory bar with trigger position; USB; battery. 20 px | RUN/STOP pill, then trigger state text, `H` timebase, `T` source/edge/level, sample rate, `USB`, `GEN`, battery. 20 px | Yes, all MCU | Keep ours; it already follows closely. Optionally fold the trigger state into the pill (TRIG'D/AUTO/WAIT/STOP) to free about 40 px | S | P4 |
| Record bar | Shows how much of the memory budget this capture uses and where the trigger sits | None; record is a fixed 8K | Fixed record, so little to show | Skip | - | P4 |
| Plot area | Own renderer, full control of grid (full/major/axes/none, brightness), square grid | FPGA grid and trace, MCU overlays only | No | Keep ours (hardware) | - | - |
| Channel readouts | Per channel, two measurements in a channel-coloured strip under the status bar (frequency and Vpp by default; REL cycles pages to 3-4) | Overlay box top right for one channel (4 items), hides the trace; footer shows V/div, coupling, probe per channel | Yes: FPGA registers for each channel, refreshed at 2 Hz (reading both channels doubles the reads, **guess**: cheap) | Adapt: put two readouts per channel in our footer row (x 0-159 CH1, 160-319 CH2, 7x13 font fits about 22 chars per channel), channel-coloured; drop the overlay box; show V/div on the F1 card instead. Measure key keeps choosing the items | M | P1 |
| Soft keys | Four two-line cards at the bottom: title and value (`Scale CH1` / `2V 20us`), selected card outlined and tinted with the channel colour; in menus the cards show what the key does now | One-line strip over the grid's lowest rows (`CH1 1V DC`, `CH2 500mV`, `Trig Auto`, `Gen OFF`); menus use two-line 30 px cards over the footer | Yes (cards are overlay pixels). A 30 px card from y 210 covers only the grid's bottom 10 px | Adapt: keep our strip height but use OpenOSC's card semantics (title + value, selected state, channel tint); consider two-line cards if the footer readouts move into them | M | P1 (with decided arrow modes) |
| Cursors readout | Small strip at the plot's bottom left: `dT 500ns 1/dT 2MHz`; markers labelled A, B (a, b for level) | Box top left with dT, 1/dT, V1, V2, dV; markers numbered 1, 2 | Yes | Keep ours (more information); adopt A/B labels only if wanted | S | P4 |
| Fonts | IBM Plex Sans (proportional, antialiased) 11-24 px, mono and 7-segment faces for digits | X11 misc-fixed 6x10, 7x13 bold, own 36x64 seven-segment | 4 bpp: no antialiasing | Keep ours | - | - |
| Frame rate counter | Optional "Top bar counter" (Off, FPS, Sample rate) | Sample rate shown always | Yes | Keep ours | - | - |
| Battery in status bar | Icon with 5 bars, optional volts or percent, red when low, `+` when charging | Icon, green, yellow under 40 %, red under 3.80 V; percent on the meter | Charging detection unknown (VBUS sense not checked, **guess**) | Adopt the Icon/Volts/Percent choice (item 10); charging mark only if VBUS can be read | S | P3 |

### 2. Scope keys and menus

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| F1 Scale | Select; Up/Down V/div, Left/Right time/div (1-2-5); again: other channel; hold: Probe picker | F1 opens Channel 1 menu; Left/Right CH1 V/div directly; HOR next timebase (wrapping) | Yes; V/div 10 mV-10 V (the attenuator relay is pulsed as stock does); timebase 35 steps | **Decided.** Note the limits on the card, hold F1 = probe picker (needs item 1) | S | P1 |
| F2 Position | Select; Up/Down channel zero, Left/Right pan; again: other channel; hold: Home view (centre zeros, reset zoom/pan) or Reset zoom & pan (setting) | F2 opens Channel 2 menu; position only in the menu, only while running | Position works only while running (stopped display shift `6E`/`6F` not decoded); pan = horizontal position, stock model in `horizontal-position.md` | **Decided.** Pan while stopped is not possible yet: say so with an "unavailable" toast; hold F2 = zero both positions (S) | S-M | P1 |
| F3 Trigger | Select; again: cycle Auto, Normal, Single; Up/Down level (steps double up to 8x when held); Left/Right pretrigger 1 % (5 % held); hold: level to signal midpoint and pretrigger 50 % | F3 opens Trigger menu; Up/Down level 0.2 div; Trig key toggles edge | Sweep modes yes; level midpoint from (max + min) / 2 of the FPGA readings (yes); pretrigger = stock horizontal position, only known at 1 ms/div so far | **Decided** for the mode; adopt midpoint (S). Pretrigger waits on the horizontal-position work (M) | S + M | P1 / P2 |
| F4 Analyze / Cursor | Analyze menu when cursors are off; with cursors on, tap steps A, B, a, b; hold: configurable panel (default Cursor settings) | F4 Gen menu; cursors move with arrows and Back selects 1/2/both | Yes | Adopt: F4 = Analyze/Cursor and tap steps the cursor line; arrows move it; frees Back. Generator reachable by Mode or menu | S | P1 |
| Run/Stop | HOLD key | Play/Pause | Yes | Same | - | - |
| AUTO key | Quick: tap = Auto Setup (tap again cancels), hold 2 s = Zoom & Pan; Classic: tap = reset pan, hold = Auto Setup (setting) | Generator output on/off | Auto Setup is MCU logic (steps V/div and time/div from Vpp and frequency); limited by the V/div range | Adopt Auto Setup on a tap (see item 5), generator toggle moves to Generator screen/F-card and a menu item. Owner decision needed | M-L | P2 |
| Zoom & Pan | Hold AUTO; Up/Down zoom, Left/Right pan on the held record | None | Likely via the FPGA window registers on a stopped record (our decode work shows the window arithmetic), but stock's stopped redraw is unproven (**guess**) | Research first; do not promise | L | P3 |
| Menu structure | MENU opens the panel of the selected control (Channel from Scale/Position, Trigger from F3, Analyze from Cursor); panels have 5-12 rows with pages; hold MENU = Settings | System opens one tree: Channel 1, 2, Timebase, Trigger, Acquire, Measure, Decode, Generator, Display, System (10 entries) | Yes | Adapt: System = Settings (Display, Power, Calibration, About); Measure, Trig, HOR, CH1/2 and the cards open their own panel; keep the tree reachable from Settings or hold System. Owner decision (stock's per-key menus may be the reference) | M | P2 |
| Menu look | Title with page counter, rows name left/value right, selected row outlined, popup list with current value marked `<`, F4 Back card | Title or breadcrumb with `n/10`, rows name/value, selected row blue with orange bar, card keys Open/Back/Edit | Yes | Already follows; adopt the `<` current marker in choice lists if ours lacks it | S | P4 |
| Menu keys | MENU or Right opens/steps; F4 or Left goes back (setting "Left key in menus": Back or Step); list choice applies at once; numbers apply on MENU | Right/F1 opens/steps, Left/F2 steps back, Back/F4 leaves; changes apply as made | Yes | Keep ours; no need for a Left-key setting | - | - |
| Number editing | Left/Right (and Up/Down) step the value; MENU keeps, F4 restores | Digit editor: Left/Right pick digit, Up/Down change, F2 sign, F1 apply, Back restores | Yes | Keep ours (better over wide ranges) | - | - |
| Timebase/V-div display | On the Scale card; status bar has no `H` | `H` in status bar and V/div in footer | Yes | Move V/div to the card with item 3; keep `H` | S | P1 |
| Probe | 1:1, 10:1, 50:1, 100:1, 500:1, 1000:1, 10000:1 (`X10K`), hold F1 | 1X, 10X, 100X (software, as stock) | Software only | Add 50, 500, 1000, 10000 (S); hold F1 | S | P3 |
| Channel on/off | Channel panel (Enabled) | CH1/2 key toggles CH2 | Yes | Keep the key, also add Enabled to the panel | S | P3 |
| Pan direction, Swap CH1/CH2, shortcut settings | Settings > Display rows | None | Yes | Skip until arrow modes exist; add Pan direction if users ask | S | P4 |
| Interleave, run profiles, record memory | Performance page | Not applicable | No | Skip | - | - |

### 3. Measurements and cursors

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Items | Frequency, period, Vpp, RMS, AC RMS, mean, min, max, duty, pulse count, hardware counter, amplitude/top/bottom, 4 per channel, "screen" or "full record" | Freq, Period, Pk-pk, Max, Min, Mean, RMS, Rise, Fall (live); Span, Counter, Duty muted | FPGA registers give the live set | Keep ours; unmute Duty if the registers have it (check) | S | P3 |
| Item selection | Analyze > Measurements: CH1 readout 1-4, CH2 readout 1-4 | Measure menu: source channel, item toggles | Yes | Adapt to two items per channel (item 3) | S | P1 |
| Time/level cursors | Time A/B, level a/b, F4 steps lines, arrows move, double step on hold, readout strip | Time 1/2, voltage 1/2, arrows move 1 px, doubling within 0.4 s, Back selects | Yes | Adopt F4-step and key repeat (items 1 and 2); keep our readout | S | P1 |
| Frequency counter overlay | Hardware counter with averaging and timed edges | Not used | HDS25S has FPGA frequency register only (counter register meaning **unknown**) | Skip | - | P4 |
| Auto-scaling of readout units | Unit prefix changes only after a clear change of the value | Plain formatting | Yes | Adopt: hysteresis on prefix changes (flicker fix) | S | P3 |

### 4. Trigger UI

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Mode cycle | F3 again: Auto, Normal, Single; `AUTO/NORM/SNGL` on the card; held record: staged for next Run | Trigger menu Sweep row (Auto/Normal/Single); toast on Trig edge | Yes | Adopt via F3 (decided arrow mode) | S | P1 |
| Types | Edge, Pulse width, Runt, Rise/fall, Video | Edge | Qualification of pulses needs samples from the 8K record, rising rate low; stock FPGA trigger word unknown beyond edge (**guess**: no) | Skip | - | P4 |
| Level | Up/Down with acceleration; limit pulses the arrow, warning triangle; `(min)`/`(max)` in menu | Up/Down 0.2 div, clamp +-4 div | Yes | Adopt acceleration (item 1) and a limit hint (S) | S | P2 |
| Set level to 50 % | Hold F3 and menu action | None | Midpoint from FPGA max/min (**guess**: good enough when a signal is present) | Adopt | S | P2 |
| Pretrigger / centre trigger | Left/Right on card, Center trigger action | Horizontal position muted ("known only at 1 ms/div") | Depends on `horizontal-position.md` work | Adopt when the position model is done | M | P2 |
| Source, edge, coupling | In the trigger panel | Menu rows Source, Edge, Coupling (DC/AC) | Yes | Same; keep | - | - |
| Noise reject | Row, on by default | Removed (stock has none) | No | Skip | - | - |
| Trigger marker | Arrow at the right edge, mark on top edge | Same (T at right, orange triangle top) | Yes | Same | - | - |

### 5. Decode UI

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Entry | Analyze > Decoder (Protocol, View, Update, line-specific rows) | System > Decode (Protocol, Source, Baud) | Yes | Move under the new Analyze (F4) with item 6 | S | P2 |
| Protocols | UART, RS-232, RS-485, I2C, SPI, LIN, CAN, CAN FD, DMX512 | UART, I2C, SPI | 8K record: UART/I2C/SPI fit; CAN, LIN, RS-232 (UART with inverted idle) are portable; RS-485 needs CH1 - CH2 (both reads, RAM tight); DMX512 packets too long for 8K at its rate (**guess**) | Add RS-232 (idle polarity row exists in SCPI), LIN and CAN later | S, M | P3 |
| UART format | Data bits 5-9, parity none/even/odd/mark/space, stop 1/1.5/2, bit order, idle level, autobaud button | Baud (Auto or fixed) in menu; format and polarity only over SCPI | Yes | Add the rows to the menu | S | P2 |
| Views | Wave + annotations, Split (wave over table), Decoder only (table with `t,us ID DATA ST`, cov %, event count, age) | Strip of boxes above the soft keys; running: frames listed in order from the left (not aligned to the trace) | Table and detail are MCU text over the opaque plot area; Split likely feasible by moving the channel position to the top half (**guess**) | Adopt a table view first (no alignment needed, works running), then Split | M | P2 |
| Cards while decoding | F1 Proto, F2 View, F3 Jump (to event on the held record), F4 Scope | The usual scope cards | Yes | Adopt for the decoder screen only | S | P2 |
| Event detail | MENU on a row shows the event's full detail | None | Yes | Adopt after the table | S | P3 |
| Export | Save CSV to flash drive | `:DECode:LIST?` over SCPI | No storage | Keep SCPI/host | - | - |
| Status | `cov100% 9ev age3s`, "rate? MENU" hint | Tag `UART 9600` or reason; `EMU`/`CAL` flags | Yes | Adopt coverage and age text in the table header | S | P3 |

### 6. Meter screen

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Top bar | Pill `LIVE`/`HOLD`/`REC`, fps, USB, battery | Pill with function (`DC V`), `AUTO`/`MANUAL`, `HOLD`, `REL`, link state, USB, battery % | Yes | Keep (the function pill is useful); optional state pill for consistency with the scope | S | P4 |
| Function selection | F1 voltage group (DC/AC per press), F2 Ω/continuity/diode/capacitance, F3 current group, F4 mV/mA/Type K; each card shows its whole group with the current member highlighted | F1 DC V / mV, F2 AC V / mV, F3 Res / Cont / Diode (icons), F4 Cap; HOR twice for current; names row shows the function cycle | Chip supports all; our current rule is a safety decision | **Keep ours** (decided: F3 icons, HOR guard). Adopt: highlight the active member on each card | S | P3 |
| Reading size | Large (default) unit above digits, 72/80 px when bar and statistics are off; Normal layout available | Big view default (1.5x tall, as wide as fits), trend view on CH1/2 | Yes | Already aligned: same idea as their large layout | - | - |
| Jack hint | `COM+V`, `COM+mA` beside the reading | Red `CURRENT` band in current; none otherwise | Yes | Adopt a small jack hint (S); keep the band | S | P2 |
| Range line | `Range 2.5V` (limit in the function's unit), AC frequency, `AUTO`/`MANUAL` | Range at right of function row, `AUTO`/`MANUAL` at left | AC frequency: **unknown** whether U15 frames carry it | Keep; add frequency only if frames provide it | S | P4 |
| Ranges | Up/Down change manual range; AUTO/RANGE short = manual then next; hold 2 s = autorange | Measure = range step (command 0x03), Auto = autorange | Chip steps upward only; Down = repeated steps (as `:DMM:RANGE` does) | Adopt Up = same as Measure; Down only if the wrap cost is acceptable (up to 5 steps, 500 ms each); keep keys | S | P3 |
| Hold | Manual, Delayed (countdown), Stable, Auto (re-arming); settings in panel | Manual only (Play/Pause), freezes trend | MCU-only (statistics exist) | Adopt all four modes with a Hold page in the meter panel (item 8) | M | P2 |
| REL | REL key toggles | Trig toggles | Yes | Same | - | - |
| Statistics | MIN/MAX/AVG with units, reset action, accumulates through OL and range changes, Statistics display (large digits + stats) | Min, Max, Avg, n; Back clears min/max/avg and trend | Yes | Keep; add Reset to the meter panel | S | P2 |
| Bar graph | Scale numbers aligned to the active range, units optional | Thin bar with ticks, no numbers | Yes | Adopt numbers (S) | S | P2 |
| Trend | Span selectable with Up/Down; session log to file | 60 s fixed, autoscaled, OL marks | Span yes; files no | Adopt span steps (60 s, 5 min, 30 min within RAM, **guess**: trend buffer is borrowed from the record buffer) | S | P3 |
| Analog dial view | Dial with ticks, selectable by Left/Right | None | MCU drawing | Optional; only if the owner wants it | M | P4 |
| Charge counter | mAh in DC mA/A, signed, pauses over gaps over 2 s | None | Yes | Adopt (integrate readings) | S | P2 |
| Type K | Junction source, units | F1 group: DC V, DC mV, °C (types K, J, T, E; junction from the MCU sensor plus an offset, or fixed; normal and high-resolution views; °C or °F) | Yes | Built 2026-11-30 (`user-guide.md`, "Thermocouple mode") | - | - |
| Logging | CSV to storage, session log | None on device | No storage | Host side: `hds.py dmm` streams already | - | - |
| Menu | MENU opens a panel (Range, Display, Appearance, Layout, Statistics, Bar, Relative, Hold, Logging, Serial) | None; System = debug line | Yes | Adopt a small panel (item 4); move the debug line into it | M | P1 |
| Reading states | `LIVE`, `NO VALUE`, `OVERLOAD`, `INVALID`, `NO DATA/STALE` | `LINK`, `STARTING`, `STALLED`, `NO LINK`, `OL` | Yes | Keep | - | - |

### 7. Generator screen

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Layout | Big `SET FREQUENCY 1.00000 kHz`, `Applied` actual frequency, preview, hardware note; arrangeable blocks | Preview first (two periods, +-5 V scale, High/Low/Period), then rows Shape, Frequency, Amplitude, Offset, Output | Our generator has amplitude and offset, so rows are needed | Keep rows; adopt "Applied" only if the set and actual frequency differ (**guess**: check at high frequency) | S | P4 |
| Cards | F1 Wave, F2 Frequency, F3 Params, F4 Output | F1 Shape (next), F2 Freq edit, F3 Ampl edit, F4 Output | Yes | Adopt names (Wave, Frequency, Params, Output) and F3 = Params panel (duty/symmetry, offset); small change | S | P3 |
| Frequency steps | Left/Right step on the 1-2-...-9 x 10^n grid; Up/Down duty or amplitude | Left/Right change shape, Up/Down select row; digit editor on Right | Yes | Adapt: Left/Right on the Frequency row steps the decade grid (reversible); keep row selection | S | P3 |
| Frequency editor | Digit by digit, F2 cycles Hz/kHz/MHz, MENU applies | Digit editor, F2 sign | Range 1 Hz-10 MHz: unit key is helpful | Adopt the unit key (S) | S | P3 |
| Output | F4 or HOLD; output off at start (option: restore) | F4, Play/Pause or Auto; always off at start | Yes | Keep (output-off rule is ours, owner safety) | - | - |
| Background running | Keeps running while scope/meter shown, `GEN` note on scope | Same, `GEN` in status bar | Yes | Same | - | - |
| Probe compensation square | While output is OFF, scope screen drives 1 kHz square | Not present | HDS25S Gen Out is a separate BNC; changing output state unasked breaks our rule | Skip | - | - |
| AWG, layout editor | CSV or SCPI tables, block order | None | No storage/hardware unknown | Skip | - | P4 |

### 8. Settings and system menu

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Entry | Hold MENU (works on every screen); header shows `Up HH:MM:SS` | System > System page inside scope menu only | Yes | Hold System (item 1) opens Settings from any screen; add uptime | S | P1 |
| Display | Brightness, top bar counter, battery display, clock indicator, pan direction, left key, swap channels, scope shortcuts, tooltips, menu contrast, appearance | Brightness (1-10) | Yes | Add battery display and menu contrast (palette) first | S | P3 |
| Power | Backlight timeout, idle level, auto power off, wake on measurement, power-off hold (1/1.5/2 s), generator at startup, battery gain and offset | Dim after (Never/30 s/1/5 min, duty 60), Auto off (Never/10/30/60 min), Power key hold | Yes; wake on measurement is MCU logic | Add idle level and battery trim (item 10). Skip wake on measurement unless wanted (S, P4) | S | P3 |
| Calibration | Zero (hardware PWM and software), gain wizard, interleave | None; unit's own record used read-only | Calibration writes forbidden (never touch `0x0807D000-0x0807FFFF`) | Skip, host tools only | - | - |
| About/Storage/Restore | About, storage, restore settings (asks first) | About (box), restore defaults asks first | Yes | Same | - | - |
| Language | English, Chinese, Russian, Spanish with font packs | English | Flash budget, font packs need storage | Skip | - | P4 |
| Files and USB | USB controller Enabled/Disabled/Auto, Remote lock, screenshots, waveforms | USB always on | USB mode choice likely possible; files no | Optional: USB Remote lock to stop keys during scripts (our `:KEY` already works) | S | P4 |

### 9. Colours, themes, fonts

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Schemes | Current, High contrast, Daylight, Amber, custom RGB per element, theme JSON; separate Multimeter looks (Custom, Hybrid) | One palette (13 colours), FPGA trace and grid colours kept at stock | Palette registers `C0`-`CC` also recolour the FPGA layer; schemes are a table swap | Adopt High contrast, Daylight and Amber as built-in palettes in Display (apply live). No JSON | S | P3 |
| Menu contrast | Theme or High contrast (black, white text) | Not offered | Palette | Fold into the High contrast scheme | S | P3 |
| Per-channel colour | CH1 yellow, CH2 cyan, MATH green, cursor orange/pink, generator orange | CH1 yellow, CH2 light blue, cursors pink, accent orange | Same | Same look; keep | - | - |
| Trace brightness, density, persistence, glow | Per-channel brightness, colour-graded density, persistence | None | FPGA draws the trace | Skip | - | - |
| Meter digit faces | Seven-segment, IBM, mono, numeric, 52-80 px | Own 36x64 seven-segment (big view 1.5x) | Yes | Keep | - | - |

### 10. Toasts, dialogs, notices

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Notice model | Tooltips by kind: Done, Unavailable, Usage, Progress, Advisory, Critical; each switchable except Critical; text says what happened or why not | One toast (1.5 s) for direct-key changes; message box for About; power-off box; low-battery toast and box | Yes | Adopt "Unavailable" and "Usage" messages (item 7); skip the per-kind settings | S | P2 |
| Hold progress | Bar that starts at 0.5 s and fills to the power-off hold time; release cancels | Power key held 1-2 s then a box | Needs item 1 | Adopt the bar | S | P2 |
| Confirmations | Confirm with F3, cancel F2/F4 (Recovery); settings restore asks first | Restore asks first: F1 Restore, any other cancels | Yes | Same idea | - | - |
| Auto-off warning | Notice 20 s before idle power-off and low-battery power-off | Low-battery box 10 s before cut; no idle warning documented | Yes | Add a 20 s warning before auto-off (any key cancels) | S | P3 |

### 11. Power and battery indication

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Indicator | Bar icon (5 levels), red when low, `+` when charging, optional V or % | Green icon, yellow under 40 %, red under 3.80 V; percent on the meter | Charging detection unverified | Add the V/% choice and trim (item 10) | S | P3 |
| Low battery | Notice "power off in 20 s", then off | Toast at 3.80 V, box and clean off below 3.68 V for 10 s | Yes | Keep; thresholds stay **unverified** (our AGENTS note) | - | - |
| Backlight idle | Timeout and idle level | Dim after, fixed duty | Yes | Add idle level (item 10) | S | P3 |

### 12. Mode switching between instruments

| Aspect | OpenOSC | Ours | Hardware? | Recommendation | Effort | Prio |
|---|---|---|---|---|---|---|
| Cycle | MODE: scope, meter, generator; closes an open panel | Mode: scope, meter, generator | Yes | Same | - | - |
| Hold | Hold MODE 1 s: scope <-> generator; from meter: scope | None | Needs item 1 | Adopt | S | P3 |
| State kept | Generator runs on; scope and meter state kept | Same; scope run state kept; meter volts first on leaving | Yes | Same | - | - |
| Remote lock | USB Remote locks MODE and keys | `:KEY` works any time | Yes | Optional | S | P4 |

### 13. SCPI naming where users see it

| Aspect | OpenOSC | Ours | Recommendation | Effort | Prio |
|---|---|---|---|---|---|
| Scope/meter set | Rigol DS-style names and an OWON XDM1041 profile, so PC software works | Owon HDS stock names (`:HORizontal:SCALe`, `:CHn:SCALe`, `:DMM:*`, `:FUNCtion:*`) | Keep stock names (compat with stock software and Tools-Bench); a profile for ngscopeclient is possible later (**guess**: HDS is its own driver there) | - | P4 |
| Key injection | `SYSTem:KEY <name>[,<ms>]` with names `F1`..`F4`, `MENU`, arrows, `MODE`, `HOLD`, `AUTO`, `REL`, `*OPC?` when handled | `:KEY <n>` (1-18 numbers) | Add `:SYSTem:KEY <name>[,<ms>]` beside it once holds exist (item 1) | S | P1 |
| Decoder | `DECode` extensions, `TRIG:MODE` etc. | `:DECode:*`, `:TRIGger:*` stock-like | Keep; names fine | - | - |
| Status | `*IDN?`; USB TMC and CDC | `*IDN?` `OpenScopemeter,HDS25S,...`; USBTMC | Same | - | - |

## Knock-on effects of the decided scope arrow modes

These touched other keys. As built (2026-11-30): F4 is Analyze and the generator output moved to the generator screen,
the Play/Pause hold and Settings > Generator (points 1, 5); the arrows follow the selected mode and cursors sit on F4
(points 2, 3); AUTO is Auto Setup; HOR stays a wrap-around next-timebase shortcut (point 4); System opens Settings,
Measure the Measure page, Trig toggles the edge, CH1/2 toggles CH2, Back closes what is open and Save takes a screenshot
(point 6). The original list:

1. **F4 Gen card goes** (F4 becomes Analyze/Cursor). The generator output toggle needs a new home on the scope
   screen: Generator screen only, or Mode hold, or a menu item. The `GEN` flag in the status bar stays.
2. **Left/Right and Up/Down** lose their direct meaning (CH1 V/div and trigger level) and follow the selected
   card instead.
3. **Cursors** move to the F4 card; Back stops selecting cursor lines.
4. **HOR (next timebase)** duplicates F1 Left/Right; HOR could instead select a horizontal-position mode (stock's
   HOR menu adjusts it with Left/Right, `horizontal-position.md`) or stay as a wrap-around shortcut.
5. **Auto key** is the generator toggle today; OpenOSC makes it Auto Setup (item 5).
6. **System, Measure, Trig, CH1/2, Back, Save** have no OpenOSC counterpart; their roles are the open design
   question (item 6). Suggested starting point: Measure opens the Measurements panel, Trig opens the Trigger
   panel, CH1/2 stays channel on/off (with a toast), System opens Settings, Back leaves panels and cancels,
   Save stays reserved.

## Conflicts with owner decisions already made

- Meter big view default, CH1/2 trend, HOR guard for current, F3 Res/Cont/Diode icons: no conflict. OpenOSC's
  function groups differ (it selects current directly on F3, which our safety rule forbids) and we keep ours.
  Its "Large reading when bar and statistics are off" is the same idea as our big view.
- Scope arrow modes: no conflict, but see the knock-on effects above, which need decisions.
- Our rule "generator output starts off" stays against OpenOSC's optional restore-last.

## Sources

OpenOSC (https://github.com/bve/OpenOSC, GPL-3.0):

- `README.md` (local copy in the session scratchpad), wiki pages Controls, Menu-Map, Oscilloscope, Multimeter,
  Signal-Generator, Settings-Menu (https://github.com/bve/OpenOSC/wiki).
- `docs/SCOPE_TRIGGERS.md`, `docs/DMM_SESSION_LOGGING.md`.
- `src/application/instruments/scope_keys.cpp`, `meter_keys.cpp`, `meter_hold.cpp`, `generator_keys.cpp`,
  `generator_editor_keys.cpp`, `analyze_keys.cpp`, `decoder_keys.cpp`, `editor_keys.cpp`, `layout_keys.cpp`;
  `src/application/power_policy.cpp`, `run_mode_switch.cpp`; `include/openosc/platform/input.hpp` (key list);
  `include/openosc/settings/scope_keys.hpp`; `include/openosc/ui/components/soft_keys.hpp`.
- `src/ui/screens/scope_screen.cpp`, `meter_screen.cpp`, `generator_screen.cpp`; `src/ui/components/battery_indicator.cpp`;
  `src/ui/settings/catalog.cpp`.
- Screenshots `.github/images/*.png` (scope, scope-readouts, menu, multimeter, multimeter-large, multimeter-analog,
  multimeter-charge, multimeter-hold-modes, generator, decoder-split, decoder-uart, scheme-daylight,
  settings-uptime and others).

Ours (~/Projects/Repos/Hardware-OpenScopemeter):

- `docs/user-guide.md` (scope, meter, generator, keys tables, menus, power), `docs/internals.md` (UI toolkit), `AGENTS.md` (rules, hardware limits).
- UI previews in `build-host/ui-preview/` (scope, scope-cursors, scope-decode, menu-root, menu-trigger,
  menu-edit, meter, meter-big, meter-current, gen, toast), rebuilt for this study with `ui_preview`.
- Real screenshots in `out/screens/` (git-ignored) (`final.png`, `decode-115200-50us-stopped.png`,
  `meter-trend-after.png`), `src/keys.h` (key list) and `src/keyev.h` (hold, repeat).
- `docs/re/horizontal-position.md`, `feature-wishlist.md`, `todo.md`, `plan-open-firmware.md` (all moved here from Tools-Bench).
