# Hardware-OpenScopemeter

Open-source replacement firmware for the Owon HDS25S handheld oscilloscope, multimeter and signal generator
(GD32F303VET6 microcontroller, Anlogic EG4X20 FPGA). It replaces Owon's application and leaves Owon's bootloader
and the unit's calibration untouched. Modelled on [OpenOSC](https://github.com/bve/OpenOSC) for the ZOYI
ZT703S/ZT706S, but an independent project: the hardware is too different to fork.

## Status

Bring-up, started 2026-11-29. Image 0 held power and fed the watchdog; image 1 added the display and the keys.
Image 2 is a working multimeter: it drives the meter chip (U15, on USART1) and the input-path lines itself, the
way Owon's firmware does, and shows the live reading. Image 3 is the oscilloscope screen. **They are now one
image** (not yet run on the scope): the Mode key cycles scope → meter → generator → scope, as stock does (Modes,
below). The plan and all research notes are in the owner's Tools-Bench repo (`hds25s/docs/plan-open-firmware.md`,
the FPGA map in `hds25s/docs/fpga-registers.md`, the meter link in `hds25s/docs/protocol.md`).

### Modes

`src/modes.c` switches the screens: the Mode key (5) steps scope → meter → generator → scope, and `:MODe
OSC|DMM|AG` picks one (stock's names; `:MODe?` replies with them). It boots into the screen last shown, as
stock does (stored settings, below); without them into the scope (`BOOT_MODE` in `src/main.c`). Each switch
leaves one screen, then enters the next. What stock
does, from its `:MODe` handler (`0801C3A8`, mode byte `20001C70`) and Mode-key paths (`0803515E`, `0803D74E`):

| Switch | Stock | Ours |
|---|---|---|
| Leaving the scope | Acquisition stopped (`0801050C(1)`): PB9 high, Play/Pause light off | The same (`0x2D` = 1); the run state is kept for the return |
| Entering the scope | Acquisition running (`0801050C(0)`), USART1 RX interrupt off | Both front ends, trigger and levels rewritten, then the run state it had (stock: always Run); stopped, the screen's window over the kept record |
| Entering the meter | RX interrupt on; U15 started (`0xAA` bit 0, 500 ms, `EE`, volts: `08019C08(1)`) only if its 300 s keep-alive (`200003C0`, set by `0803F5C4`) has run out | The same, then the last function used, never current; the trend restarts |
| Leaving the meter | Keep-alive reloaded (`0803516C`); nothing sent to U15 | Volts first (no shunt across the leads behind another screen), RX interrupt off, keep-alive from now |
| Outside the meter | `0xAA` bit 0 cleared once the keep-alive is over (`08035A78`, from the loop `0801834C`) | The same (`meter_poll` in every mode) |
| Generator | Output left as it is by every switch | The same |

The Play/Pause light is lit only while the scope runs on its screen. Every SCPI command set answers in every mode,
as stock's table does, with two limits: meter changes (function, range, autorange) are refused off the meter
screen, so a current path is never selected without its red band showing, and deep reads and decodes are refused
off the scope screen (the meter's trend borrows their record buffer). `:RUNNing RUN|STOP` off the scope sets the
state the scope returns to.

**Generator screen** (`src/gen_ui.c` filling `src/ui/gen_screen.c`; preview `build-host/ui-preview/gen*.png`):
status bar with `GEN`, `ON`/`OFF`, shape and frequency; a preview of two periods drawn from the settings on a ±5 V
scale, with the high and low levels and the period; rows Shape, Frequency, Amplitude, Offset, Duty (pulse) or
Symmetry (ramp), Output; card keys. Changes apply as they are made, through `gen.c` (the same setters as
Settings > Generator and SCPI). Changing the shape leaves the output as it is (`gen_load`), unlike `:FUNCtion`,
which switches it on as stock.

| Key (generator) | Does |
|---|---|
| Up, Down | Select a row (a held arrow repeats; so do the arrows in the number editor) |
| Right | Shape: next; Output: on/off; a number: edit it in place (number editor as in the menus) |
| Left | Shape: previous |
| F1 | Next shape |
| F2, F3 | Edit frequency, amplitude |
| F4, Play/Pause, Auto | Output on / off |
| Mode | Next screen (the scope) |

### Image 3: the oscilloscope

Owon's FPGA bitstream stays in place and does the work, as under the stock firmware: it acquires, draws the
graticule and the trace into the waveform area (x 10-311, y 19-220), which our frame leaves at pixel value 0.
`scope_init()` (`src/scope.c`) writes the FPGA setup the stock boot writes for CH1 at stock's saved settings
(1 ms/div, CH1 1 V/div DC, trigger CH1 rising 480 mV auto), in the same order and with the same 220 values
(`tools/scope_boot_check.py` compares them with the stock boot logged over SWD). It leaves out the generator's
table and DACs (output stays off), and doesn't touch U15 or the meter pins.

Calibration comes from the unit's own record in MCU flash (`0x0807D800`, read only): front-end trims, position
DAC, interleave offset and clip limits, `0xD0`. The trigger-delay shift (`0x22`/`0x24`) uses the values stock
wrote on this unit, because its lookup in the record isn't decoded yet; the log says so at boot.

**Timebases** (`src/timebase.c`, hardware-free, `tests/test_timebase.c`): stock's 35 steps, 5 ns to 1000 s per
division, with its names (`5.0ns`, `20us`, `1.0ms`, `1000s`) and sample-rate strings (`250MSa/s` ... `500KSa/s`
... `0.5Sa/s`). The divider (`12`/`13`) is stock's as logged; the window (`1C`, `1E`, `20`, `25`) follows from the
rate: 12 divisions over 300 columns, centred on the 8K record, which reproduces stock's emulated sweep for all 35.
2 us/div and faster run at 250 MS/s (`14` = 2) with one channel, 125 MS/s with two (500 ns with two channels is
2.5 samples a column: `1E` = 3, as stock's emulated writes). From 100 ms the roll flag
(`26`) is set and `1C` = `7CF`, as stock's emulated sweep shows; the screen readout is unchanged there (stock
reads the roll position `3F`, not modelled). The trigger delay (`22`-`24`) comes from the record per timebase
(`cal.c`); stock's values on this unit are the fallback. Only 5 us, 20 us and 1 ms matched stock on the scope
(footer `EMU` on the others). On the scope, stock's window registers at 5 ns, 200 ns and 2 us differed from the
emulator in ways no screen could use (`1E` = `7FFFFFFF` at 5 ns); we use the emulator's.

**Horizontal position** (`:HORizontal:OFFSet`, Timebase > Position; `src/timebase.c`, `src/scope.c`): the
trigger point moves left (positive) or right of the screen centre in columns, 25 per division, 0.04 div each. The
formulas are stock's (Tools-Bench `hds25s/docs/horizontal-position.md`, from its app emulated) and `tests/test_timebase.c`
checks them against its writes (`tests/hpos_cases.h`, `tools/gen_hpos_cases.py`: running pre/post-trigger counts
`15`/`17` and `22`/`24` at every timebase from 5 ns to 50 ms, 8K and 4K, one and two channels, and the limits
and stopped pans). Running, the offset changes only `15`/`17` (and `24` at 5-50 ns, where a column is a fraction
of a sample); the screen window stays. Limits: half a record right of the centre (-8 div at 1 ms) to 5 M samples
of trigger delay left of it; past one the value is clamped and `:HORizontal:OFFSet` fails (stock's error), the
limit kept. The offset is kept as a time: a timebase change recomputes the columns (truncated, clamped), going back
restores them. Stopped, it pans the stored record at the timebase it was taken at: `1C`, `60`/`61` (the columns
without data stay blank), then `11` = 1; this needs a whole sample or more per column (100 ns and slower) and
limits the centre to the record (+-8 div at 1 ms). At 5-50 ns, after a timebase change while stopped, and in roll
the stored offset waits for Run (toast "at Run"). Rolling (100 ms/div and slower: our `26` follows the timebase,
stock's also needs Auto) the offset is ignored as stock: the query gives the value last stored (50 columns on
entering), keys and the menu do nothing, no trigger marker; the pre-roll offset returns when the roll ends.
*Not checked on the scope yet* (Tools-Bench `horizontal-position.md`, "Checks on the scope"); nominal samples
per column are used, as stock's own at 5 ns, 200 ns and 2 us read differently on the scope.

**Screen** (UI toolkit, `src/scope_ui.c` filling `src/ui/scope_screen.c`; preview: `build-host/ui-preview/scope*.png`):

- Status bar: RUN/STOP pill, the trigger state from the FPGA (`AUTO`, `TRIG`, `WAIT` for stock's READy in Normal
  or Single, `STOP`), `H` and the timebase, `T` with the source channel, edge and level, the sample rate of the
  running acquisition, `USB` once the host has configured the device, `GEN` while the generator is on, and the
  battery (`?`: no battery reading yet).
- Left margin: a numbered marker per channel at its 0 V level; right margin: the trigger level (`T`, in the
  source's colour); top edge of the grid: the trigger point, at the centre for offset 0 and `h` pixels left of
  it for `h` columns (positive left); past the grid's edge a triangle pointing out of the screen sits at that edge;
  none while rolling.
- Measurement panel (top right, toggled in Display > Readouts): the Measure menu's items for one channel, from
  the FPGA's registers through `oscfmt_measure_value` (the numbers the SCPI replies carry), refreshed at 2 Hz;
  `----` when the FPGA has none, `>`/`<` when clipped at the screen's edge. Default: Freq, Pk-pk, Max, Min of CH1.
- Footer: CH1 and CH2 readouts (V/div, coupling, probe; `OFF`), the trigger sweep, `EMU` when the timebase's
  values come from the emulator only, `CAL` when the calibration record looked wrong.
- Probe (Channel menu, `:CHn:PROBe`): 1X, 10X or 100X, software only, as stock. The ranges stay 500 mV-10 V at
  the BNC; everything shown or replied for that channel is at the probe tip: V/div in the footer, soft keys,
  menu and toasts (`5V` for 500 mV at 10X), the measurement panel and `:MEASurement` replies, the trigger level
  (status bar, menu, Up/Down steps, `:TRIGger...:LEVel`), `:CHn:SCALe` and the cursors. Changing the probe keeps
  the trigger's counts, so its level reads 10 times higher at 10X.
- Position (Channel menu, `:CHn:OFFSet` in divisions): +-4 div in counts (25 per division), written as stock's
  position change (`37`/`38`, `29`, `50`/`51` from the record's DAC line, `B2`-`B7`, trigger levels); the ground
  marker follows. A trigger level pushed past +-4 div by it is pulled back. Only while running: stopped, the
  stored record wouldn't move with it (stock's display shift `6E`/`6F` isn't decoded), so the item is muted.
- Cursors (Analyze > Cursors): two time cursors (vertical) and two voltage cursors (horizontal) in pink over the
  grid, numbered at the top and the left edge; the selected line(s) solid, the others dotted. A box at the top left
  shows dT (T2 - T1), 1/dT, V1 and V2 from the channel's 0 V and dV (V2 - V1), for the Measure menu's source
  channel at its probe; times use the timebase the record was taken at. Time cursors run from the grid's first
  line to its last (columns 0-300, 25 per division, 150 on the centre line at x 160; centre row 119, both read
  back on the scope). Keys below.
- Rise and fall time (Measure menu, `:MEASurement:CHn:RTime?`/`FTime?`): the FPGA's 10-90 % counts with stock's
  levels (`F2`/`F3`); within +0.3 to +1.3 % of ramps with known slopes from 2 us to 10 ms/div (Tools-Bench
  `loopcheck.py edges`). `?` when the edges are faster than a sample (a square at 1 ms/div).
- Soft keys, one line over the grid's lowest rows, always showing what the key does now (as OpenOSC's): F1 `Scale`
  with the selected channel's V/div, F2 `Pos` with its position in divisions (both in that channel's colour),
  F3 `Trig` with the sweep, F4 `Analyze` (with the cursors on: the selected line, in pink). The card of the mode
  that owns the arrows is lit (orange border). An open menu replaces them with its card keys (over the footer); while
  Auto Setup runs, a progress box (the power-off box's, same bar) sits over the screen.
- A toast confirms direct-key changes for 1.5 s; System > About shows a message box until any key.

The frame is redrawn only when what it shows changes (keys, menus, SCPI, the FPGA's state, the 2 Hz
measurements), checked every 20 ms and sent at most 10 times a second as a full frame. The log reports the
first frame's draw and `lcd_flush` times once (`ui: draw ... us, full-frame flush ... us`, DWT cycle counter);
`status.flush_us` holds the last flush time.

Keys follow OpenOSC's scheme (behaviour only, our own code; `src/scope_keys.c`, `src/keyev.c`): F1-F4 each pick a **mode**
that owns all four arrows, and tapping the same F key again cycles something inside it. The mode is Trigger at boot,
kept over trips to the other screens and not stored; the selected channel (CH1 or CH2, CH2 only while it is on) is
used by F1 and F2.

**Key events** (`src/keyev.c`, hardware-free, `tests/test_keyev.c`). `keys.c` scans the matrix every 20 ms and reports
the key down at every scan, idle in between, so a release is seen; `keyev` turns that into events:

| Event | When | Used by |
|---|---|---|
| Press | the first scan that shows the key | every key: a tap acts here, at once (no wait to tell it from a hold) |
| Hold | a key other than an arrow down 1 s | F1-F4 and Play: one more action after the tap, which it takes back (below) |
| Repeat | an arrow down 0.4 s, then every 80 ms | the arrows: the same step again, doubling every 4 repeats (1, 2, 4, 8, 16, then 25 = a division) |
| Release | the key not seen for 30 ms (one missed scan is not a release), or another key | nothing yet; ends hold and repeat |

A press that only woke the dimmed screen starts no hold or repeat. The old "same arrow again within 0.4 s doubles the
step" is gone: tapping fast is 1 per tap, holding accelerates. In menus a repeat moves only Up/Down and the number
editor (Left/Right would open submenus again and again); on the generator screen the same.
`:SYSTem:KEY <name>[,<ms>]` (and `:KEY <n>[,<ms>]`) presses a key for `ms` (default 100, 30-10000) through this path, so
`F2,1200` is a hold and `RIGHT,1000` a hold-to-repeat (8 repeats); names: F1-F4, MODE, CH12 (CH1/2), HOR, BACK, SYSTEM
(MENU), SAVE, UP, DOWN, LEFT, RIGHT, MEASURE, AUTO, TRIG (REL), PLAY (HOLD). `-200` while the last injected press is
still down.

| Key (no menu open) | Tap | Hold (1 s) / repeat |
|---|---|---|
| F1 | Scale mode: Up/Down the selected channel's V/div (Up = larger, 500 mV-10 V at the BNC: lower ranges need the attenuator relay, not yet), Left/Right the timebase (previous/next of stock's 35; a stopped scope applies it at Run). Again: CH1 / CH2 | Probe of the selected channel: 1X, 10X, 100X, 1X... (toast; the tap's channel change is taken back) |
| F2 | Position mode: Up/Down the selected channel's vertical position (+-4 div, 0.04 per press, running only), Left/Right the trigger point (below). Again: CH1 / CH2 | Home view: trigger point to the centre, both channel positions to 0 (stopped, only the trigger point) |
| F3 | Trigger mode: Up/Down the trigger level (0.2 div of the source), Left/Right the trigger point. Again: sweep Auto, Normal, Single | Level to 50 % (middle of the signal's extremes; AC: 0 V) and the trigger point to the centre; the tap's sweep change is taken back |
| F4 | **Analyze.** Cursors off: the Analyze menu (below). Cursors on: Analyze mode, the arrows move the selected cursor line; again: T1, T2, T1+2, V1, V2, V1+2 | The Analyze menu, with the cursors on (the tap's step is taken back) |
| Up, Down, Left, Right | The mode's value (above): one step | Repeat: steps 1, 2, 4, 8, 16, 25 (the level steps up to 8 times as far) |
| AUTO | **Auto Setup** (below); tapped again, or Back, cancels it | - |
| Back | Closes what is open, innermost first: a running Auto Setup (cancelled, settings back), the cursors (the arrows return to the mode before), a toast. In a menu: leaves it | - |
| Measure | Measure menu (items, source) | - |
| System | **Settings** (below) | - |
| Play/Pause | Run / stop | Generator output on / off (the tap's Run/Stop is taken back) |
| CH1/2 | CH2 on / off (turning it off while selected selects CH1) | - |
| HOR | Next timebase, stock's 35 from 5 ns to 1000 s per division (wrapping); while stopped it applies at Run | - |
| Trig | Trigger edge rise / fall | - |
| Mode | Next screen (the meter) | - |
| Save | Nothing yet | - |
| Power, held 2 s | Off | - |

A tap acts at once, so a hold's tap has already happened: the hold takes back what it changed (F1 and F2's channel
change, F3's sweep step, F4's cursor line, Play's Run/Stop) before doing its own work. A hold while a menu or the
message box is open, or Auto Setup runs, does nothing. Untested on the scope (host tests and the key layer's tests
only).

The trigger point is the horizontal position: Left moves it left of the centre (1 column, 0.04 div, per press) and
Right right (more of the record before it); a held arrow accelerates up to a division per repeat (the same for the
vertical position), and a repeated step stops at the centre. A toast gives the value, `limit` at an end, `at Run`
when it waits for Run; stopped, Left/Right pan the stored record instead and the channel positions refuse ("Run
first"). Rolling, the trigger point is fixed.

**Cursors** (Analyze > Cursors, or F1 in the Analyze menu): two time lines and two voltage lines in pink; F4 (cursors
on) gives Analyze the arrows and steps the selected line T1, T2, T1 and T2 together, V1, V2, V1 and V2 together (the
F4 card shows it). Time lines move with Left/Right, voltage lines with Up/Down (the other arrows only name the key that
moves the line), 1 pixel (a column, or a count) per press and accelerating when held; a pair moves together and keeps
its distance. The selected line is solid, the others dotted. F1-F3 give the arrows to their mode with the cursors still
drawn, F4 gets them back at the same line, Back closes the cursors.

**Analyze menu** (F4 with the cursors off, or held with them on; F1-F3 jump to the first three rows): Cursors,
Measurements (the Measure page), Decode (the decode page), Auto Setup, Home view, Trigger 50 %, Readouts. F4 then F2 is
the measurement items two presses away, F4 F3 decode.

**Auto Setup** (AUTO; `src/autoset.c`, host-tested on a synthetic signal, `tests/test_autoset.c`; not yet run on the
scope). Runs the sweep in Auto first (a Normal or Single sweep without a trigger measures nothing), then rounds of: wait
for a fresh acquisition (the window's time twice over, 0.3-2.5 s), read max, min and frequency of each channel that is
on, pick V/div, pick the timebase, apply. For each channel the V/div is the smallest settable step (500 mV-10 V at the
BNC, at the probe tip) that shows the peak-peak in at most 6.4 of the 8 divisions and its largest excursion from 0 V in
at most 3.8 of 4; a clipped reading steps at least one range up. The timebase is the 1-2-5 step nearest to 2.5 periods
in the 12 divisions of the larger channel's frequency, kept if the current one is within 15 % as good. With no
frequency to measure (below 2 Hz, noise, a DC level) it tries 1 ms, 100 us, 10 ms, 10 us, 100 ms, 1 us in turn, and
puts the timebase back if none works. It ends when a round changes nothing (usually the third), after 8 rounds or 15
s, whichever is first: the trigger goes to the larger channel (peak-peak) at the middle of its signal (AC: 0 V), the
trigger point to the centre; the toast says `Auto CH2 1V 200us 1kHz`. With no signal (under 3 counts, 0.12 div) all
settings come back and the toast says so. Progress shows in the same box and bar as the power-off box; AUTO or Back
cancels and restores V/div, timebase and sweep. Channel positions, coupling, edge and CH2 on/off are never touched, no
relay is pulsed beyond the 500 mV-10 V ranges scope.c already settles, and the Mode key cancels it. The generator
output is no longer on AUTO: on its screen (F4, Play/Pause, Auto), over `:CHANnel`, in Settings > Generator and by
holding Play/Pause on the scope.

**Settings** (System): the whole tree, as a list with the page and its item count: Channel 1, Channel 2, Trigger,
Timebase, Acquire, Measure, Decode, Display, Generator, System. F1-F3 jump to Channel 1, Channel 2 and Trigger (System,
F3: two presses); the others by Up/Down and Right. Every page is two levels deep at most (Settings > page, or Analyze
> Measurements), the Measure key opens the Measure page and F4 the Analyze menu, so the common ones are one or two
presses away; the generator has its own screen (Mode twice) and the hold on Play/Pause.

While a menu is open, its keys apply (UI toolkit, "Keys in menus": Up/Down select, Right/F1 enter or step,
Left/F2 step back, Back/F4 leave; the Settings and Analyze pages' F1-F3 jump to their rows instead, their cards say
so). Play/Pause, Auto, CH1/2, HOR and Trig keep their direct meaning there, and Measure and System switch to their
menu. Menu changes go straight to `scope.c` and `gen.c`, the same setters the SCPI commands use, and a change over
SCPI redraws the screen and any open menu.

| Menu | Live | Shown, not yet settable (muted) |
|---|---|---|
| Channel 1, 2 | V/div (500 mV-10 V at the BNC, named at the probe tip; from CH2's boot 100 mV any step goes to 500 mV), CH2 Display, Probe (1X, 10X, 100X), Position (+-4 div, while running) | CH1 Display (always on), Coupling (DC), Invert, BW limit |
| Timebase | Scale (5 ns-1000 s), Position (the trigger point's horizontal offset, 0.04 div steps, +-10000 div in the editor, the limits clamp it; muted while rolling) | Mode (roll comes on by itself from 100 ms, as stock) |
| Trigger | Edge, Level (whole counts, within +-4 div), Sweep, Source (with CH2 on), Coupling (DC, AC: below) | - |
| Acquire | - | Mode (Sample), Averages, Depth (8K) |
| Measure | Source (with CH2 on), Frequency, Period, Peak-peak, Maximum, Minimum, Mean, RMS, Rise time, Fall time | Span, Counter, Duty |
| Generator (Settings > Generator; the screen is Mode twice) | Output, Frequency (1 Hz-10 MHz), Amplitude (10 mV-5 Vpp), Offset (+-2.5 V; amplitude and offset stay at 1 Vpp, 0 V with a fallback record) | Shape (Sine) |
| Display | Readouts (measurement panel), Cursors (also in Analyze) | Persistence, Grid |
| System | Brightness (1-10, stock's backlight formula), Dim after, Auto off, Power key hold, Restore defaults (asks first: F1 Restore, any other key cancels), About | Key beep |

Trigger coupling is stock's two-way choice (menu handler `08041C6C`, SCPI tokens `080464D4`): `2F` = 0 DC or
1 AC, written with the trigger word after the levels; nothing else changes (no relay, no `AE`/`7F`). As in stock,
each channel keeps one level per coupling, so switching brings back that coupling's level (AC starts at 0 V),
and the AC level's thresholds leave out the channel position (`080212C0`, `08021454`; emulated: an AC level
stayed put when the position moved, the DC one moved with it). Checked on the loopback 2026-11-30 (1 kHz square,
0.5-1.5 V): DC triggers at 1.0 V, not at 2.0 V; AC triggers at 0 V and 0.2 V, not at 1.0 V, so AC removes the
signal's mean before the comparator. Not checked: AC with a moved position. Stock's menu offers no HF/LF reject
or noise reject.

Over USB (`1209:0002`, product string `OpenScopemeter HDS25S`) it answers stock's SCPI names and reply formats,
so Tools-Bench's `hds.py status` and `hds.py capture` work unchanged (`src/osc_scpi.c`):

| Command | Reply / effect |
|---|---|
| `*IDN?` | `OpenScopemeter,HDS25S,<serial>,0.3` |
| `:DATa:WAVe:SCReen:HEAD?` | 4-byte LE length + stock's JSON (keys, order, units as stock); `TIMEBASE` is the one the data was taken at |
| `:DATa:WAVe:SCReen:CH1?`, `CH2?` (bare form: CH1) | 4-byte LE length + 600 signed 8-bit values: stock's readout (`0x3A`, `0x3B` up to 300 ms, `0x4B`/`0x4C`, `0x4D`); `error` if the FPGA isn't ready |
| `:HORizontal:SCALe <t>`, `?` | Stock's 35 steps, 5 ns-1000 s, by name or number (`5.0ns`, `200us`, `1.0ms`, `1e-3`, `1000s`); `?` as stock: `1e-03` |
| `:CHn:SCALe <V>`, `?` | 500 mV-10 V at the BNC; both at the probe tip, as stock's query (`5e+00` at 500 mV, 10X; stock's set side with a probe isn't recorded) |
| `:CHn:PROBe 1X\|10X\|100X`, `?` | The probe factor (software only); the header's `PROBE` follows, its `SCALE` stays at the BNC (`hds25s.py` multiplies them) |
| `:CHn:OFFSet <div>`, `?` | Position in divisions, +-4, 0.04 steps (`0.00`, `-2.00`); refused (`-200`) while stopped |
| `:HORizontal:OFFSet <div>`, `?` | Horizontal position in divisions, whole columns of 0.04 (the value x 25 cut toward zero: `0.05` sets `0.04`); `?` as `%.2f` (`1.00`); clamped at the limits with `-224` (stock's error, the limit is kept); the header's `HOFFSET` is the columns (25 = 1 div); see Horizontal position |
| `:CHn:DISPlay?`, `COUPling?` | `ON`/`OFF`, fixed `DC` |
| `:ACQuire:MODe?`, `DEPMem?` | `SAMPle`, `8K` |
| `:TRIGger:STATus?` | `AUTo`, `TRIG` or `STOP` |
| `:TRIGger[:SINGle]:EDGe?`, `...:EDGe:LEVel?`, `:TRIGger:SOURce?`, `SWEep?` | `RISe`, `480mV` (at the probe tip, also in the header), `CH1`, `AUTo` |
| `:TRIGger:COUPling DC\|AC`, `?` | Trigger coupling, as the menu (also the header's `Coupling`); stock has no `:TRIGger:SINGle:COUPling` |
| `:MEASurement:CHn:<item>?` | All 12 items from the FPGA's measurement registers, stock's formats, voltages at the probe tip; `  ?` invalid, `OFF` channel off |
| `:RUNNing RUN\|STOP`, `?`; `:CHANnel ON\|OFF`, `?` | Run/stop; generator output on/off |
| `:FUNCtion SINe\|SQUare\|RAMP\|PULSe`, `?` | Generator shape (turns the output on, as stock) |
| `:FUNCtion:FREQuency`, `:AMPLitude`, `:OFFSet`, `:SYMMetry` (ramp), `:DTYCycle` (pulse) | Stock's names and `%e` replies; amplitude and offset from the unit's calibration record |
| `:FUNCtion:UART <baud>,"<text>"` | Ours: 8N1 frames of the text (1-64 bytes) plus 12 idle bits, a test source for serial decode |

A fixed setting accepts only its current value when set; anything else is refused (`:SYSTem:ERRor?` gives
`-224`) and changes nothing, where stock silently ignores what it can't do.

Over SWD, or over USB with `:DEBug:STATus?` (below, "Debug commands"): the status block at `0x20000004` (state, last `0x3E`/`0x3C` reads, CH1 max/min, settings, frames sent,
screen readouts and their last wait for `0x3B` at +0x6C-0x77, the last flush time in microseconds at +0x88, and
at +0x8C the open menu: depth, editing (bit 7), selected item's id from `menu_scope.h` in the high half)
and, from `status.trace_addr`, the first 256 FPGA register writes (the boot setup is 220) `scope.c` made, in order
(`status.trace_count` of them, one word each: register in the high half, value in the low half).

### Serial decode (ours, not in stock)

On the screen: System > Decode chooses the protocol (Off, UART, I2C, SPI), its source channel (UART data, I2C
SDA or SPI clock; the other line on the other channel) and the UART baud (Auto or 1200-921600), the same settings
as the `:DECode` commands. While a protocol is on, the scope screen decodes the record every 500 ms (each read
stops the acquisition briefly) and shows a strip above the soft keys: a tag with the protocol and baud, or why
nothing decoded, then a box per frame, the value in hex inside when it fits (I2C addresses with `R`/`W`), red
on a framing or parity error. Stopped, each box sits under its frame (the record read is the one drawn). Running,
the frames are listed in order from the left instead: the capture is another acquisition than the drawn one
(below), so no position could be right; stopping or starting decodes at once.

Stock has no decode and no deep-memory command over SCPI; its whole-record read serves only the CSV export
(`08023F00`). `src/deepread.c` does that read the same way: deep-read mode (`39` = 1, wait for `4E`), a window of
the whole record (`22` = 0, `1C` = 0, `1E` = 1, `20` = 8000, `25` = 1, `11` = 1 when stopped or waiting), `3A` = 1
and wait for `3B`, then two discarded reads and 8000 reads of `4B`/`4C`, then `39` = 0, `4D` = 1. Running, a full setup resumes
the acquisition (as stock); stopped, the screen's window is written back (stock's stopped redraw,
`0804132C(1)`). Two-channel decodes stop a running acquisition for the two reads, so both come from one record,
and restart it. Measured on the loopback (Tools-Bench `hds25s/tools/deepcheck.py`, 2026-11-30):

- The first two reads after `3B` are not samples (0 and a stale value); every later read is the next sample.
  Stock discards two more before each block of 600, which drops 2 samples per block (its CSV export likely has
  these gaps); ours discards only at the start, and one sine fits the whole record (0.4 counts residual).
- 8000 samples per channel at the header's rate, CH2 on or off (frequency within 0.01 %, 125 MS/s at 2 us).
- The screen's readout column 0 is record sample `1C` + `22` + 7 x `1E` - 5, exact at every timebase from
  200 ns to 50 ms/div (`1E` 2-25; `:DEBug:WINDow?`). The FPGA draws readout column c at x = 12 + c. Faster,
  interpolated timebases are not checked.
- Roll mode (100-500 ms/div, stopped): the record is in time order, without a seam, and the window is as above.
- Running, the record is not the one drawn (2026-11-30, `tools/deepcheck.py`-style checks on the loopback). The
  window arithmetic is right in both states: a sawtooth's falling step sits at the same column (243-245) in the
  display, the screen readout and the record, running or stopped, and a sine matches the record to a sample. What
  differs is the trigger edge. Every record has its trigger at column 150, but the test pattern (`Op` + 12 idle
  bits) has five rising edges, and the acquisition an FPGA read or a stop leaves picks any of them (record phase
  60.0, 29.6, 16.6, 12.2 or 68.7 columns for the 2nd frame's start in ten reads), while the running display always
  shows the same one (29.6; after timebase changes, stops and runs alike). 60.0 - 29.6 = 30.4 columns, the 600
  samples seen. A read while running (and every `deep_hold`) restarts the acquisition, so no read gets the drawn
  record; stopped, display and record are the same (all flat-low trace columns of six cases found in the record).
  A signal with one trigger edge per repeat aligns both ways; for the rest only a frozen display can. Not done: a
  decode cycle that keeps the display frozen on its record and refreshes it (about 2 Hz).

`src/decode/` decodes the record, hardware-free (`tests/test_decode.c`): each channel is cut at mid-level
(levels from the extremes without the n/2000 outliers, hysteresis an eighth of the swing either side, at least
0.24 div of swing), then UART (5-8 data bits, none/odd/even parity, 1-2 stop bits, idle high or inverted, baud set
or detected from the shortest pulses and snapped to a standard rate within 3 %), I2C (START, repeated START,
STOP, address and R/W, ACK) or SPI (mode 0-3, MSB or LSB first; no chip select, so words start after a clock gap
of more than 2.5 periods). Minimum samples: 4 per UART bit (set or detected), 4 per I2C or SPI clock period, with
slow edges (40 % of a bit) and noise in the tests; up to 200 frames per record.

| Timebase | Record rate | Record | UART up to (4 samples/bit) | 10 frames fit from | Baud detected from |
|---|---|---|---|---|---|
| 5 ns-2 us | 250 MS/s (125 with CH2 on) | 32 us | front end: 25 MHz | 3.1 M | 490 k |
| 5 us | 125 MS/s | 64 us | front end | 1.6 M | 245 k |
| 10 us | 62.5 MS/s | 128 us | 15.6 M | 780 k | 122 k |
| 20 us | 25 MS/s | 320 us | 6.25 M | 313 k | 49 k |
| 50 us | 12.5 MS/s | 640 us | 3.1 M | 156 k | 24 k |
| 100 us | 5 MS/s | 1.6 ms | 1.25 M | 63 k | 9.8 k |
| 200 us | 2.5 MS/s | 3.2 ms | 625 k | 31 k | 4.9 k |
| 500 us | 1 MS/s | 8 ms | 250 k | 12.5 k | 2 k |
| 1 ms | 500 kS/s | 16 ms | 125 k | 6.3 k | 980 |
| 2 ms | 250 kS/s | 32 ms | 62.5 k | 3.1 k | 490 |
| 5 ms | 100 kS/s | 80 ms | 25 k | 1.3 k | 200 |
| 10 ms | 50 kS/s | 160 ms | 12.5 k | 630 | 98 |
| 20 ms, 50 ms | 25, 10 kS/s | 0.32, 0.8 s | 6.3 k, 2.5 k | 313, 125 | 49, 20 |

So 9600 baud wants 200 us-1 ms, 115200 baud 20-100 us; I2C at 100 kHz 200 us (25 samples per clock, about 35
bytes per record), at 400 kHz 50-200 us. "Baud detected from": below it a bit is longer than the 511 samples
detection counts, so set the baud.

| Command | Reply / effect |
|---|---|
| `:DATa:WAVe:DEPMem:CH1?`, `CH2?` (bare form: CH1) | 4-byte LE length + 8000 signed 8-bit values, the whole record (screen data's format and scale) |
| `:DECode:UART?`, `:DECode:I2C?`, `:DECode:SPI?` | Captures, decodes and replies hex bytes: `48 69 0A`; `!` framing error or cut-short word, `?` parity error; I2C `S50W+ 12+ 34-P` (S start, 7-bit address and R/W, + ACK, - NACK, P stop); `NONE` if nothing decoded; `error` if the FPGA didn't answer |
| `:DECode:UART:BAUD <n>\|AUTO`, `?` | Baud (50-10M) or detection (default `AUTO`) |
| `:DECode:UART:FORMat 8N1\|8E1\|7O2...`, `?` | Data bits 5-8, parity N/E/O, stop bits 1-2 (default `8N1`) |
| `:DECode:UART:POLarity NORMal\|INVerted`, `:DECode:UART:SOURce CH1\|CH2` | Idle high or low; channel |
| `:DECode:I2C:SDA CH1\|CH2` | SDA's channel; SCL is the other (default SDA on CH1) |
| `:DECode:SPI:CLK CH1\|CH2`, `:DECode:SPI:MODE 0-3`, `:DECode:SPI:ORDer MSB\|LSB` | Clock's channel (data on the other), mode, bit order |
| `:DECode:PROTocol OFF\|UART\|I2C\|SPI`, `?` | Protocol for the screen's captures (a decode query sets it too) |
| `:DECode:STATus?` | `<protocol>,<frames>,<rate Hz>,<baud>,<low>,<high>,<low2>,<high2>,<state>`; levels in counts; state `OK`, `NOSIGNAL`, `SLOW` (under 4 samples per bit), `TIMEOUT`, `BUSY`, `OVERFLOW`, `NONE` |
| `:DECode:LIST?` | Last decode: `<start>,<end>,<hex>,<flags>;...` (record samples; flags as `decode.h`'s `DEC_F_*`) |

For the screen, `decode_capture()` runs the chosen protocol and `decode_labels()` returns the last capture's
frames in the waveform's 300 columns (`src/decode_scpi.h`); nothing is drawn yet.

### Image 2: the meter

When the meter screen is first entered it switches U15 off and on (500 ms each), sends U15's start byte, waits
up to 10 s for its acknowledgement and then selects **the last function used**, from the stored settings
(owner, 2026-11-30): DC V without them. The one exception: a current function (DC/AC A or mA) is never taken up
again, at boot or on re-entering the screen; DC V instead, because the current path puts a shunt across the
leads (`meter_set_resume` in `src/meter.c`, and `apply` in `src/settings.c`).

**Screen** (UI toolkit and palette as image 3: `src/meter_ui.c` filling `src/ui/meter_screen.c`; preview:
`build-host/ui-preview/meter*.png`): status bar with the function, `AUTO` or `MANUAL`, `HOLD` and `REL` tags,
the link state (`LINK`, `STARTING`, `STALLED`, `NO LINK` after 2 s without a frame), `USB` and the battery; the
function with stock's range label (`20V`, `2kΩ`, `20nF`): for F1-F3 the key's whole cycle, the current one marked
(`Resistance Continuity Diode`); the reading (`OL` over range) in 64-px seven-segment digits with its unit; the
relative reference and `SWITCHING`/`FAILED`/`MISMATCH`; a thin bar graph of the reading against the range; Min, Max, Avg and the count on
one line; a trend graph of the last 60 s (one point per 250 ms, autoscaled to at least ten display counts, its
scale at the right, a dotted zero line, OL as orange marks along the top, gaps without a reading; frozen by hold,
restarted by a function change, relative or Back); F1-F4 as one thin strip, the active function's highlighted.
In any current mode a red `CURRENT` band replaces the function row and the reading and trend turn red; after one
HOR press an orange band asks for the second. System shows a debug line above the trend (frame and bad-frame
counts, the last frame in hex). Redrawn only on change, at most 10 times a second. `src/meterfmt.c` decodes the frames: function, unit,
divisor and range label per function and range, from stock's parser `080194E8`, unit table `080465E4` and range
tables `08047540`-`0804762C` (host-tested with the frames measured in Tools-Bench `protocol.md`).

Hold, relative and the statistics are kept in the MCU, from U15's readings: stock's `:DMM:HOLD` too only sets
its own flag (`08035DC0`), and stock's relative byte (`02`) did nothing over SCPI. A function change ends all
three; relative and Back restart the statistics. OL readings are left out of them, and so are frames taken while
U15 switches or within 500 ms after any change (function, range): they showed half-switched values. The first
reading comes about 1.1 s after a function key.

| Key | Does |
|---|---|
| F1 | DC V; again: DC mV. In current mode: DC A; again: DC mA (and back) |
| F2 | AC V; again: AC mV. In current mode: AC A; again: AC mA (and back) |
| F3 | Resistance, then continuity, then diode (key icons Ω, speaker, diode). In current mode: leaves it |
| F4 | Capacitance. In current mode: leaves it |
| HOR twice within 3 s | Current, DC 10 A (an orange band after the first press asks for the second). A red `CURRENT` band shows while in any current function |
| HOR, in current mode | Leaves current, back to the function used before it (one press: leaving is always safe) |
| Measure | Range step (U15 command 0x03: manual, then the next range, as Owon's key does) |
| Auto | Autorange (U15 command 0x06) |
| Play/Pause | Hold on/off (the trend freezes too) |
| Trig | Relative on/off (to the reading shown) |
| Back | Clear min/max/average and the trend |
| CH1/2 | Trend view on/off. The default big view has no trend, the digits 1.5x tall and as wide as fit, and a hint row for CH1/2 and HOR |
| System | Debug line on/off: frame and bad-frame counts, the last raw frame |
| Power, held 1 s | Off |

Range commands wait until U15 is idle (500 ms after the last byte), so a key pressed while it switches still
counts. Over USB it answers stock's `:DMM` commands (`src/meter_scpi.c`), so Tools-Bench `hds.py dmm` works:

| Command | Reply / effect |
|---|---|
| `:DMM:CONFigure RESistance\|DIODe\|CONTinuity\|CAPacitance` (also bare `:DMM`) | Switch; `?` gives the name, `error` in volts or current |
| `:DMM:CONFigure:VOLTage DC\|AC`, `?` | Volts (keeps mV); `?` `DC`/`AC`, `error` elsewhere |
| `:DMM:CONFigure:CURRent DC\|AC`, `?` | Enters current from any function (10 A; keeps A/mA once in current); `?` `DC`/`AC` |
| `:DMM:RANGE ON` | Range step (`03`) |
| `:DMM:RANGE mV\|V`, `mA\|A` | 200 mV / volts; 200 mA / 10 A, from any function (as stock) |
| `:DMM:RANGE 200mV\|2V\|20V\|200V\|1000V\|750V(AC)`, `200Ω`...`100MΩ` (or `OHM`) | Switches to volts or ohms if needed, `06`, then `03` until the frames show that range in manual |
| `:DMM:RANGE?` = `:DMM:AUTO?` | Stock's labels, `Ω` in UTF-8, `" "` in diode and continuity |
| `:DMM:AUTO ON\|OFF` | `06`; OFF: `03` if in autorange (manual at the present range) |
| `:DMM:MEAS?` | `%.4e` in V, A, Ω, F (mV in volts); frozen by hold, offset by relative |
| `:DMM:HOLD ON\|OFF`, `?`; `:DMM:REL ON\|OFF`, `?` | MCU-side; `ON`/`OFF` |
| `:DMM:STATistics?`, `:DMM:STATistics:CLEar` | Ours: `<min>,<max>,<avg>,<count>`; `9.91e+37` when empty |

Where it differs from stock, on purpose: `:DMM:RANGE <label>` checks the frames instead of counting `03`s from
autorange (stock assumes autorange sits at the lowest range); `:DMM:RANGE?` reads the newest frame (stock's lags
by seconds); `:DMM:AUTO OFF` works (stock: error); relative works; OL reads `9.9e+37` in volts and current, where
stock's 0 is also a real reading (in ohms, continuity, diode and capacitance it stays 0, as `hds.py` expects);
function queries answer for the function asked for, not the one in the lagging frames; and
`:DMM:CONFigure:CURRent` from another function picks the 10 A range.

Current is never selected by itself: not at boot, not as a default, not from the stored settings, only by the
double HOR press or an explicit SCPI command (owner, 2026-11-29). The log
(`log_printf`) records every function change, every byte sent to U15, and once a second the raw frame with
its decoded value.

### Settings (kept over power-off)

`src/settings.c` keeps: the screen last shown (booted into), timebase, CH1 and CH2 V/div, CH2 on, trigger
source, edge, coupling, level (of the coupling in use) and sweep, the measurement panel's items and channel,
Readouts, brightness, Dim after, Auto off, the meter's function (never a current one: see Image 2), the
generator's shape, frequency, amplitude, offset, duty and symmetry (its output always starts off), and the decode
protocol, its source and the UART baud, and the horizontal position (as columns at the saved timebase, so the
time is exact; it took the last four spare bytes, 0 in older records, so the record version stayed 1). Channel positions aren't settable yet, so they aren't kept. At boot,
after `scope_init`, `gen_init` and `usb_start`, the modules' state is taken as the defaults; then the stored
record, if valid, is applied through the same setters the keys, menus and SCPI use, only where it differs (CH2
before its range and the trigger source, the source and coupling before the level), and the meter's function is
set before `modes_init` enters a screen. The trigger coupling took a spare byte of the record (0, DC, in older
records), so the record version stayed 1.

Storage: the two 2 KB pages at `0x0807B800`-`0x0807C7FF`, just below the loader's commit page
(`src/layout.h` `SETTINGS_BASE`), as an append-only log (`src/settings_log.c`, hardware-free): each record is
magic, sequence, version, length, the 48-byte payload and a CRC-32; the valid record with the highest sequence
wins. When a page is full or damaged, the new record goes to the other page (erased first unless blank), then
the old page is erased, so a power cut at any step leaves the previous settings readable
(`tests/test_settings_log.c` cuts the power at every half-word and in the middle of every erase). A record of
another version, or one whose values fail the range checks, gives the defaults. Pages hold 32 records, so a page
erase comes about every 32 saves.

Writing is lazy: the settings are compared every 250 ms, and written once nothing has changed for 3 s, no key
is down, no USB reply is going out, no command line has come over USB or USART0 for 1 s, and the power box is
not up. An append takes a few milliseconds; a page erase stalls the CPU (one flash bank) for 45 ms typically,
800 ms at most, during which interrupts wait (USB is NAKed by the hardware, a meter frame or two may be lost).
Every way off (power key, auto off, low battery) writes a pending change first. The log shows each write and
its time (`settings: saved, appended, ... us`). System > Restore defaults asks first, then applies the boot
defaults (the generator output off too) and writes them at once.

`src/flash.c` is built with one range per image (`src/flash_policy.c`): the loader may write only the main
image's pages (`0x08025000`-`0x0807B7FF`) and the commit page, the main image the two settings pages and the one
loader slot it has armed for a loader update (below), so neither can rewrite the code that is running. A first install by `install.bin` erases the settings (defaults again); updates over USB
keep them.

### Power and battery

`src/powermgr.c`. Activity is any key and any command line over USB (SCPI) or USART0 (the BLE bridge, `LOG?`
included). **Dim after** (Never, 30 s, 1 min, 5 min) lowers the backlight to duty 60; the next key only wakes
it (keys injected with `:KEY` act as well). **Auto off** (Never, 10 min, 30 min, 1 h) powers down as the power
key does ("Powering off" box), but waits while a host has configured USB (a session may be logging) or the
generator output is on (it may be driving a circuit); the full time counts again from then. Both default to
Never and are stored.

Battery (thresholds in `src/powermgr.h`, **unverified**: our reading runs about 0.1 V high while charging and is
unchecked below 3.9 V; stock warns near 3.85 V and the board cuts out near 3.65 V, Tools-Bench
`hds25s/results/scope_battery.md`). The percentage runs from 0 % at 3.65 V, under load (`src/battery.c`; 3.80 V
is 20 %). The icon is green, yellow below 40 %; below 3.80 V it turns red (back above 3.85 V) and a one-time
"Battery low" toast shows on the screen in use (again only after the reading has been above 3.90 V); below
3.68 V for 10 s a "Battery low" box shows and the scope powers off cleanly, settings written first.

### UI toolkit (`src/ui/`, the screens of images 2 and 3)

Drawing, fonts, widgets and menus on the same 4-bpp frame `lcd_flush()` sends, all
hardware-free and host-tested. The layout and workflow follow [OpenOSC](https://github.com/bve/OpenOSC)'s
closely (20-px status bar with a RUN/STOP pill, four soft-key cards of 76 px over F1-F4, menu rows with the name
left and the value right, the field being edited shown in place); the code is our own.

| File | Contents |
|---|---|
| `gfx.c` | Pixels, lines (fast horizontal and vertical paths), rectangles, fills, a clip rectangle, text, the palette, dirty-row tracking for a later partial flush |
| `fonts.c` | Generated by `tools/ui_fonts.py`: `font_small` (6x10) and `font_medium` (7x13 bold) from X11 misc-fixed (public domain, [xorg/font/misc-misc](https://gitlab.freedesktop.org/xorg/font/misc-misc)), plus µ, Ω, °, ±, arrows, triangles and our trigger-edge glyphs; `font_large`, our own 36x64 seven-segment digits for the meter (a narrower minus, so `-199.99 mV` fits) |
| `widgets.c` | Status bar, soft keys (cards or one line), channel readouts, measurement panel, meter reading, bar graph and trend graph, message box, toast, the progress bar and box (power-off, Auto Setup), fixed-point number editor |
| `scope_screen.c` | Image 3's whole screen from a plain view struct the application fills (the last drawn view is kept as a 64-bit hash, `gfx_view_hash`, so it redraws only on change) |
| `meter_screen.c` | Image 2's whole screen the same way; unit glyphs and the bar graph's share of the range |
| `menu.c`, `menu_scope.c` | Menu engine over static tables; Settings (channels, trigger, timebase, acquire, measure, decode, display, generator, system) and the Analyze menu. A page may name rows for F1-F3 to jump to (Settings, Analyze). Values stay in the application, read and written through callbacks by id |

**Screen.** The FPGA draws the graticule at x 10-311, y 19-220, so the status bar takes rows 0-18 and the scope
readouts rows 221-239. Menus and card keys (30 px) are drawn over the waveform area: any non-zero pixel is opaque
there. Pixel value 0 leaves the FPGA layer visible.

**Palette** (`gfx_palette`, regs `C0`-`CC` for values 3-15; 0 transparent, 1 white, 2 black are fixed). The
FPGA colours its own layer from the same registers: image 3's screenshots show the CH1 trace in `C2` (`FF20`) and
the grid in `C7` (`4A69`) and `CD` (`9CD3`), exact stock values, and `CD` can't even be reached from a pixel. So
`C2`, `C7` and `CD` keep stock's colours, and `C3` too (stock's CH2 colour; the CH2 trace is *likely* drawn in it,
not yet seen). Both images load this palette.

| Value | Reg | Name | Colour | Use |
|---|---|---|---|---|
| 3 | `C0` | `UI_BG` | `#0B1120` | Bars, screen background |
| 4 | `C1` | `UI_PANEL` | `#18243A` | Menu and panel surface |
| 5 | `C2` | `UI_CH1` | `#FFE700` | Channel 1; the FPGA's CH1 trace (stock's) |
| 6 | `C3` | `UI_CH2` | `#6BC7F7` | Channel 2 (stock's; likely the CH2 trace) |
| 7 | `C4` | `UI_SELECT` | `#24507E` | Selected row, selected key |
| 8 | `C5` | `UI_TEXT` | `#E2E8F0` | Text |
| 9 | `C6` | `UI_MUTED` | `#8B9AB0` | Labels, secondary text |
| 10 | `C7` | `UI_FRAME` | `#4A4D4A` | Borders, inert keys; the FPGA's grid (stock's) |
| 11 | `C8` | `UI_ACCENT` | `#FB923C` | Focus (title, selected value, cursor digit), generator |
| 12 | `C9` | `UI_GREEN` | `#4ADE80` | RUN, ON |
| 13 | `CA` | `UI_RED` | `#EF4444` | STOP, errors, current mode |
| 14 | `CB` | `UI_VIOLET` | `#A78BFA` | Math, reference |
| 15 | `CC` | `UI_PINK` | `#F472B6` | Cursors |
| - | `CD` | - | `#9C9A9C` | The FPGA's grid only (stock's) |

**Keys in menus.** Up/Down select (wrapping); Right or F1 opens a submenu, steps a choice forward, flips a switch,
starts editing a number or runs an action; Left or F2 steps a choice back (Left on other rows leaves the page);
Back or F4 leaves, closing the menu at the top. Editing a number: Left/Right pick the digit (it starts one below
the value's leading digit, so a step moves it by about a tenth: 480 mV in 10 mV steps), Up/Down change it
(clamped), F2 changes the sign, F1 applies, Back/F4 restores the old value. Changes are applied as they are made.

**Preview.** The host build renders mock screens to PNG (needs zlib), with a made-up FPGA layer under value 0:

    cmake -S tests -B build-host && cmake --build build-host && build-host/ui_preview build-host/ui-preview 2

Fonts are regenerated with `tools/ui_fonts.py <folder with 6x10.bdf and 7x13B.bdf>`.

## Build

Needs CMake 3.25+ and `arm-none-eabi-gcc`. CMake downloads ARM's CMSIS 5.9.0 Core headers into `third_party/`
(each file checked against its SHA-256). The microcontroller's registers are defined in `src/gd32f303.h`, written
from GigaDevice's GD32F30x User Manual; no GigaDevice library code is used.

    cmake -S . -B build
    cmake --build build        # build/app.bin (main image), stage0.bin, loader_a.bin, loader_b.bin, install.bin
    cmake -S . -B build -DLOADER_VERSION=5 && cmake --build build   # a loader version other than layout.h's default (hardware tests)
    cmake -S . -B build-meter -DBOOT_MODE=MODE_METER && cmake --build build-meter   # boots into the meter

## Usage

First install, over SWD after a full backup: Tools-Bench's `hds25s/tools/mcuflash.py write-app
build/install.bin` (stage 0, both loader slots, main image and its commit record; only the application area is
touched, and the settings go back to defaults). Every later update, of the main image and of the loader inside it,
goes over USB through the loader: `hds25s/tools/oscupdate.py build/app.bin` (about 4 s), or over BLE
with `--ble` (no cable; 24 s for the 140 KB image since loader 0.3, measured 2026-11-30; 152 s before).
`mcuflash.py` also restores the stock application from the unit's own backup.

### Loader

Flash layout (`src/layout.h` is the one source: the linker scripts are preprocessed with it, `tools/mkinstall.py`
reads it, `tools/check_layout.py` compares Tools-Bench's copies):

| Range | Size | Contents |
|---|---|---|
| `0x08000000`-`0x0800C7FF` | 50 KB | Owon's bootloader: never ours |
| `0x0800C800`-`0x0800CFFF` | 2 KB | **Stage 0**, 1.3 KB: where Owon's bootloader jumps. Never updated |
| `0x0800D000`-`0x08018FFF` | 46 KB + header page | **Loader slot A**: the loader image, then its header page (`0x08018800`) |
| `0x08019000`-`0x08024FFF` | 46 KB + header page | **Loader slot B** (header at `0x08024800`) |
| `0x08025000`-`0x0807B7FF` | 346 KB (`APP_MAX`) | Main image (about 213 KB now, loaders included) |
| `0x0807B800`-`0x0807C7FF` | 4 KB | Settings: two pages |
| `0x0807C800`-`0x0807CFFF` | 2 KB | Commit record of the main image |
| `0x0807D000`-`0x0807FFFF` | 12 KB | Owon's per-unit pages: never ours |

**Stage 0** (`src/stage0/stage0.c`, `src/slots.c`) has no USB, writes no flash and is never updated. It disables
interrupts, sets the power hold (PA1) and feeds the watchdog, then judges both loader slots: a slot is valid when its
header page has the magic, a check word, a version of 1 or more, a length that fits, the CRC-32 of the image
matches, the image's vector table points inside the slot, and the loader tag at image offset `0x100` (magic and
version) matches the header's version. The valid slot with the higher version starts, A on a tie. With F2 held at
power-on (the key between PC2 and PE1) it starts the *other* valid slot instead: the way back from a loader that
boots but misbehaves (the older slot still holds the previous loader). With neither slot valid it starts the main
image if its commit record is intact (which then writes the slots again); with nothing valid it holds the power on
and blinks the Play/Pause light fast until the power key has been held about a second. The mailbox and RAM above the
stacks are left alone, so `:SYSTem:LOADer` (the main image jumps to stage 0 with the mailbox set) and F1 at
power-on reach the loader as before. Slot header (`struct slot_header`): magic, version, length, CRC-32, check
word, in the slot's last page, erased first and programmed last by every slot write.

**The resident loader** (`src/loader/`, 28.8 KB of the slot's 46 KB; linked once per slot, `loader_a.bin`,
`loader_b.bin`, same code and version) starts the main image at `0x08025000` only when the commit record at
`0x0807C800` is valid and the image's CRC-32 and vector table check out (about 30 ms); otherwise, when F1 is held
at power-on, or when the main image asked for it (`:SYSTem:LOADer`, through a RAM mailbox at `0x2000FFF0`), it
stays: Play/Pause light blinking, listening on USB and on USART0 (the internal header, where the BLE bridge sits),
and showing its screen (FPGA and LCD brought up only then, up to 0.6 s after the stay is decided). The screen says
why the loader stayed and how to leave it (F1 starts an intact image, the power key held switches off), and during
an update shows the toolkit's one progress box with the bytes received and the announced length. It draws only
when the percentage or the state changed, no byte has arrived on USART0 for 10 ms, no line waits and no USB reply
is going out, at most every 150 ms, so the update's timing is not touched (a frame takes about 7 ms with
interrupts on; a page erase stalls everything anyway). *Not yet verified on the scope: the backlight and panel
coming up in the loader (`lcd_init` as the main image).* A command line gets its reply on the link it came in on.

| Loader command | Does |
|---|---|
| `:LOADer:BEGin <length>,<crc32 hex>` | Erases the commit record first, so a cut-short update leaves the loader in charge |
| `:LOADer:DATA <offset>,<hex>` | (USB) Bytes in order, at most 120 a line; each full 2 KB page is erased, programmed and compared. A bad or out-of-order line fails the job |
| `:LOADer:DATA? <offset>,<hex>,<crc32 hex>` | (UART, one line at a time) The same with the line's own CRC-32; replies with the bytes received in order. A damaged, repeated or early line changes nothing, so the host resends from that count |
| `:LOADer:PUT <offset>,<base64>,<crc32 hex>` | (UART window) At most 171 bytes a line as unpadded base64 (a 254-character line), no reply and no flash write: a whole, in-order line goes into the 8 KB RAM window, anything else is ignored |
| `:LOADer:PUT? <offset>,<base64>,<crc32 hex>` | The same line as `PUT`, then erases, programs and compares every complete page of the window, and replies with the bytes received in order. Without parameters it only does the second part (a host whose reply was lost asks this) |
| `:LOADer:WINdow?` | `<window bytes>,<most bytes in a PUT line>` (`8192,171`); an older loader answers `error`, which tells the host to use `DATA?` |
| `:LOADer:END?` | Last page, CRC over the flash, vector check, then the commit record: `OK`, or `error` |
| `:LOADer:RUN` | Starts the committed image (refused without one) |
| `:LOADer:STATus?` | `IDLE`/`RECEIVING`/`DONE`/`FAILED,<received>,<length>,"<reason>"` |

`*IDN?` ends in `loader <version> slot <A|B>` there (the integer `LOADER_VERSION`, also in the slot header and the
image's tag). The loader can't write any loader slot, stage 0, the bootloader, the settings or the per-unit pages
(its `flash.c` takes only `0x08025000`-`0x0807B7FF` and the commit page `0x0807C800`); the main image may be at most
346 KB (`APP_MAX`). Control passes between stage 0, loader and main image by a jump with USB detached, never a
system reset: that returns PA1 (power hold) to an input. Not yet: the return to stock through the loader
(`install-recovery.md` section 3).

**Updating the loader from the main image** (`src/loader_mgr.c`, `src/loader_update.c`, hardware-free and
host-tested with a power cut at every step). The main image carries the loader as built for slot A and for slot B
(`tools/mkslots.py` turns `loader_a.bin`/`loader_b.bin` into `loader_blobs.c`; the version comes from the image's own
tag). Rules:

- *When:* about 5 s after boot, at a quiet moment (no key down, no USB reply going out, no power box, not about to
  jump to the loader), once per boot; or on `:SYSTem:LOADer:UPDate` at the next quiet moment. A toast ("Updating
  loader") comes first. Only with the cell at 3750 mV or more, or a USB host configured (else the status says
  `BATTERY`, and the command asks again). The write is synchronous (about 1-2 s, 12 s worst), so the power key, auto
  off and the low-battery off all wait for it; the watchdog is fed between pages.
- *What:* the slot stage 0 is **not** using (the other one; A when neither boots) is written when the embedded
  loader's version is higher than the booting slot's, or equal with the other slot invalid (restores the spare; when
  neither slot booted, A and then B). A lower version is never written (no downgrade); the same version with both
  slots valid is left alone, so bump `LOADER_VERSION` (`layout.h`, or `-DLOADER_VERSION=n`) with every loader change.
  A blob that is not a loader for its slots (wrong link, no tag, versions differ) is never written.
- *How:* the target's header page is erased first (the slot is invalid from then on), then each image page is
  erased and programmed (compared), the whole image is read back against its CRC-32, and the header is programmed
  last. A power cut or a failed erase at any point leaves the other slot as it was, so a loader that stage 0 can
  start always exists; the next boot's update (or a rerun of the command) completes it. `flash.c`'s guard allows
  the one slot being written (`flash_arm_slot`), never stage 0, the other slot, the bootloader or `0x0807D000`+.
- *Rollback:* the previous loader stays in the other slot until the next update overwrites it. Hold F2 at power-on
  to start it. Then update the main image over USB: a main image carrying a fixed loader with a higher version
  writes it over the bad slot.

| Main-image command | Does |
|---|---|
| `:SYSTem:LOADer:UPDate` | Asks for the update check at the next quiet moment (no reply) |
| `:SYSTem:LOADer:SLOTs?` | `<A\|B\|NONE booting>,<version A>,<version B>,<this image's loader version>,<CURRENT\|NEEDED\|BADBLOB>,<last write NONE\|DONE\|FAILED\|CUT\|BATTERY>` (a version of 0: slot not valid) |
| `:DEBug:LOADer:CUT <n>` | The next slot write stops after n flash operations (1-100; a 3000-byte loader takes 6: header erase, per page an erase and a program, the header), as a power cut would; the slot stays invalid, `SLOTs?` says `CUT` |

Both USB and USART0 answer `*IDN?` with the same text (`OpenScopemeter,HDS25S,<serial>,<version>`).

Over BLE (Tools-Bench `oscupdate.py --ble`, loader 0.2 on): `:SYSTem:LOADer` on USART0 (no reply, as over USB)
makes the main image jump with mailbox `LOAU` instead of `LOAD`; the loader then names the link in its status
reason. USART0 has no flow control and a page erase stalls the CPU (vectors in flash, 45 ms typical, 800 ms
worst, and 2 KB programmed after it), so bytes arriving then are lost. Hence the host sends nothing while the
loader writes flash: a window of lines goes out back to back, only the last (`PUT?`) is answered, and only
then (when the whole window has arrived) are its complete pages written. Set commands go in one line with a
query (`:LOADer:BEGin ...;:SYSTem:ERRor?`). The line receiver (`update.c` `line_rx`) keeps up to 3 waiting
lines in a ring, and the main loop drains it at once (a line is 15 ms of UART, its decode and CRC well under
1 ms); a line that arrives with the ring full, or after a receive error, is dropped whole (`-363` in the error
queue), and the count in the next reply makes the host resend from there. Replies end in `\r\n`, as stock's UART.
The command logic and the line receiver are hardware-free and host-tested (`tests/test_update.c`: base64, window
on the line receiver with lost, damaged and byte-lost lines, lost replies, a slow loader, and a check that no
erase finds bytes queued behind the line that asked).

Why these numbers (Tools-Bench `oscupdate.py --ble`, 2026-11-30). The line is 254 characters, the most
`SCPI_LINE_MAX` (256) takes with its header and CRC; base64 gives 171 bytes of it (0.67 of the characters, hex
`DATA?` 0.44). The window is a multiple of the 2 KB page and at most the 8 KB RAM buffer; the host default is
4 KB (2 pages): the bridge light-sleeps 2 s after the last write unless the reply has started, and a worst-case
erase plus program is about 0.85 s a page, so a window of 2 pages stays inside it (a lost reply is asked for again
with a bare `PUT?`, never answered by resending the window). The bridge needs no change: a BLE write without
response is accepted (up to 256 bytes, the host sends 244) and its handler blocks the NimBLE task until the
bytes are out of the UART (no TX buffer), so the radio's own flow control paces the host to the 115200 baud
rate, and the 4 KB window cannot overrun anything. Measured on the scope (USB power, case closed): 140,924
bytes in 826 lines took 23.9, 23.8 and 23.8 s in 4 KB windows (35 acks, 0 resent, 0 timeouts, 5.9 kB/s; 25.0 s
with 2 KB windows, 22.8 s with 8 KB), against 152 s one hex line at a time (still available with `--hex`, and
what an older loader gets). The UART alone is 826 x 255 characters, 18.3 s: the floor at 115200 baud. The rest is
flash (about 3 s, as over USB) and 35 ms per ack. A faster USART0 would cut the 18.3 s in proportion (about 14 s
at 230400, 11 s at 460800, flash and acks left), but it needs the bridge (and stock, which the bridge also
serves) changed too: not done. Over USB the same image takes 4.2 s. Killed (`timeout`, SIGINT and SIGKILL) 14 s
and 11 s into a BLE update, the scope stayed in the loader (`RECEIVING,58541,140924`, `RECEIVING,36864,140924`:
the count includes bytes still in the RAM window), and a rerun over BLE, and one over USB, each finished it
(a new run sends `BEGin` again and starts from 0). Not yet seen on the scope: a resent line (the model tests
cover them); BLE on battery without USB (needs the owner).

Debug log: `log_printf()` (`src/log.c`) keeps lines in a 2 KiB buffer and sends them on USART0 (the internal
3-pin header, 115200 8N1) only when asked with `LOG?`, because the ESP32-C3 BLE bridge on that header sleeps
between commands. From Tools-Bench `hds25s/`, `python tools/blelog.py` polls it over BLE, prints each line with
the time and saves it to `out/blelog/`. Reply format: the buffered lines (`<uptime ms> <text>\r\n`), then
`LOG END <bytes> <dropped lines>\r\n`; `*IDN?` answers as over USB (`OpenScopemeter,HDS25S,<serial>,<version>`).

### Debug commands

Over USB, so day-to-day testing needs no probe (`src/debug_scpi.c`; Tools-Bench `hds25s/tools/oscm.py` wraps
them):

| Command | Does |
|---|---|
| `:KEY <n>[,<ms>]`, `:SYSTem:KEY <name>[,<ms>]` | A press of key n (1-18, `keys.h`) or its name (OpenOSC's, `keyev.h`: F1..F4, MODE, CH12, HOR, BACK, SYSTEM or MENU, SAVE, UP, DOWN, LEFT, RIGHT, MEASURE, AUTO, TRIG or REL, PLAY or HOLD) held `ms` (default 100, 30-10000) through the real key path: 1 s or more is a hold, an arrow held 0.4 s repeats (README "Key events"). The same as the SWD write to `status.inject_key` (key in the low byte, ms << 8); `-200` while the last press is still pending |
| `:DEBug:STATus?` | The status block (`main.c` `struct status`) as an IEEE block, `#3160` + 160 bytes |
| `:DEBug:LOG?` | The waiting log lines, then `LOG END <bytes> <dropped lines>`: the same ring as `LOG?` on USART0 |
| `:DEBug:SCReen?` | The composed screen (MCU layer plus traces) read back through FPGA `A0`-`A5`: `#6153600`, 320x240 RGB565 little-endian, top row first; about 0.9 s. The screen isn't redrawn meanwhile |
| `:DEBug:WINDow?` | The screen's window as `scope.c` sets it (`1C`-`26` are write-only): `<start>,<22>,<1E>,<columns>,<length>,<roll>`, start being readout column 0's sample in the deep record |
| `:DEBug:FPGA? <reg>`, `:DEBug:FPGA <reg>,<value>` | Read any FPGA register (hex with `0x`, or decimal); writes are refused (`-224`) for the input relays and attenuator (`2A`, `7F`, `AE`), U15's power (`AA`), the generator output (`90`, `B8`), the panel driver (`FC`), the read-back (`A0`-`A5`), and a backlight (`AD`) above 1000 |

The screenshot is longer than RAM: it goes out in 40 blocks of 6 rows, each read into the record buffer while the
last is sent (`scpi_out_t.more`, `usb.c` `stream_refill`).

## License

GPL-3.0 ([LICENSE](LICENSE)). The only third-party code is ARM's CMSIS Core headers (Apache-2.0, fetched at
build time, not in this repository). The UI's small and medium fonts are converted from the X11 misc-fixed fonts
(public domain). The UI layout follows OpenOSC (GPL-3.0); no OpenOSC code is copied.
