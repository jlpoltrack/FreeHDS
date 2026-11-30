# User guide

Screens, keys, menus and settings of the OpenScopemeter firmware. Other docs: [scpi.md](scpi.md) (commands),
[loader-and-updates.md](loader-and-updates.md) (install and update), [internals.md](internals.md) (how it works),
[development.md](development.md) (build and tests). Previews of the screens are rendered by the host build
(`development.md`, "UI previews").

## Modes

The Mode key steps scope, meter, generator and back to the scope; `:MODe OSC|DMM|AG` picks one. The scope boots into
the screen last shown (stored settings, below), the scope without them. The Play/Pause light is lit only while the
scope runs on its screen. What each switch does to the hardware, compared with stock, is in
[internals.md](internals.md#mode-switching-versus-stock).

Every SCPI command answers in every mode, with two limits: meter changes (function, range, autorange) are refused off
the meter screen, so a current path is never selected without its red band showing, and deep reads and decodes are
refused off the scope screen (the meter's trend borrows their record buffer). `:RUNNing RUN|STOP` off the scope sets
the state the scope returns to.

## Scope screen

- Status bar: RUN/STOP pill, the trigger state (`AUTO`, `TRIG`, `WAIT` in Normal or Single, `STOP`), `H` and the
  timebase, `T` with the source channel, edge and level, the sample rate of the running acquisition, `USB` once a host
  has configured the device, `GEN` while the generator is on, and the battery (`?`: no reading yet).
- Left margin: a numbered marker per channel at its 0 V level. Right margin: the trigger level (`T`, in the source's
  colour). Top edge of the grid: the trigger point, at the centre for offset 0 and `h` columns left of it for `h`
  (triangle at the grid's edge when it is beyond it); none while rolling.
- Measurement panel (top right, Display > Readouts): the Measure menu's items for one channel, refreshed at 2 Hz;
  `----` when the FPGA has no value, `>`/`<` when clipped at the screen's edge. Default: Freq, Pk-pk, Max, Min of CH1.
- Footer: CH1 and CH2 readouts (V/div, coupling, probe; `OFF`), the trigger sweep, `EMU` when the timebase's values
  come from the emulator only, `CAL` when the calibration record looked wrong.
- V/div (Channel menu, F1 Up/Down, `:CHn:SCALe`): stock's ten ranges, 10, 20, 50, 100, 200, 500 mV, 1, 2, 5 and 10 V
  per division at the BNC, for both channels. Crossing between 200 mV and 500 mV switches the input attenuator relay (a click, about
  0.1 s; the key press waits for it); every other step is electronic.
- Probe (Channel menu, `:CHn:PROBe`): 1X, 10X or 100X, software only, as stock. The ranges stay 10 mV-10 V at the
  BNC; everything shown or replied for that channel is at the probe tip (V/div, soft keys, menus, measurements, trigger
  level, `:CHn:SCALe`, cursors), so 10X reads 100 mV to 100 V per division and 100X 1 V to 1 kV. Changing the probe
  keeps the trigger's counts, so its level reads 10 times higher at 10X.
- Vertical position (Channel menu, `:CHn:OFFSet`): +-4 div, 0.04 div per step; the ground marker follows and a trigger
  level pushed past +-4 div is pulled back. Only while running (stopped, the stored record would not move with it).
- Horizontal position (Timebase > Position, `:HORizontal:OFFSet`, Left/Right in F2 and F3 mode): the trigger point
  moves left (positive) or right of the centre, 0.04 div per column, 25 columns a division. Limits: half a record right
  of the centre (-8 div at 1 ms) to 5 M samples of delay left of it; past one the value is clamped. Running, only the
  trigger point moves; stopped, Left/Right pan the stored record (100 ns/div and slower). At 5-50 ns/div, after a
  timebase change while stopped, and while rolling, the stored offset waits for Run (toast `at Run`). Rolling
  (100 ms/div and slower), the offset is ignored as in stock: keys and menu do nothing, no marker. The offset is kept
  as a time, so a timebase change recomputes the columns and going back restores them. *Not checked on the scope yet*
  ([horizontal-position.md](re/horizontal-position.md), "Checks on the scope").
- Cursors (Analyze > Cursors): two time cursors and two voltage cursors in pink over the grid; the selected line(s)
  solid, the others dotted. A box at the top left shows dT, 1/dT, V1, V2 and dV for the Measure menu's source channel.
- Rise and fall time (Measure menu, `:MEASurement:CHn:RTime?`/`FTime?`): 10-90 %, within +0.3 to +1.3 % of ramps with
  known slopes from 2 us to 10 ms/div; `?` when the edges are faster than a sample (a square at 1 ms/div).
- Timebases: stock's 35 steps, 5 ns to 1000 s per division. Only 5 us, 20 us and 1 ms matched stock on the scope
  itself; the footer shows `EMU` on the others (internals: [Timebases](internals.md#timebases)).
- Soft keys, one line over the grid's lowest rows, showing what the key does now (as OpenOSC's): F1 `Scale` with the
  selected channel's V/div, F2 `Pos` with its position, F3 `Trig` with the sweep, F4 `Analyze` (with the cursors on:
  the selected line). The card of the mode that owns the arrows is lit (orange border). An open menu replaces them
  with its card keys; Auto Setup shows a progress box.
- A toast confirms direct-key changes for 1.5 s; System > About shows a message box until any key.

## Scope keys

Keys follow OpenOSC's scheme (behaviour only, our own code): F1-F4 each pick a **mode** that owns all four arrows, and
tapping the same F key again cycles something inside it. The mode is Trigger at boot, kept over trips to the other
screens and not stored. The selected channel (CH1 or CH2, CH2 only while it is on) is used by F1 and F2.

**Key events.** A tap acts at once, on press. A key other than an arrow held for 1 s is a hold (F1-F4 and Play have
one: it takes back what the tap changed, then does its own work). An arrow held 0.4 s repeats every 80 ms, and the
step doubles every 4 repeats (1, 2, 4, 8, 16, then 25 = a division). A press that only woke the dimmed screen starts no
hold or repeat. In menus a repeat moves only Up/Down and the number editor; the generator screen is the same. A hold
while a menu or the message box is open, or Auto Setup runs, does nothing. Holds and repeats are *not yet checked on
the scope* (host tests only). `:SYSTem:KEY` sends them: `F2,1200` is a hold, `RIGHT,1000` a hold-to-repeat
([scpi.md](scpi.md#debug-commands)).

| Key (no menu open) | Tap | Hold (1 s) / repeat |
|---|---|---|
| F1 | Scale mode: Up/Down the selected channel's V/div (Up = larger, 10 mV-10 V at the BNC, the toast says `limit` at the ends), Left/Right the timebase (previous/next of stock's 35; a stopped scope applies it at Run). Again: CH1 / CH2 | Probe of the selected channel: 1X, 10X, 100X, 1X... (toast) |
| F2 | Position mode: Up/Down the selected channel's vertical position (+-4 div, 0.04 per press, running only), Left/Right the trigger point. Again: CH1 / CH2 | Home view: trigger point to the centre, both channel positions to 0 (stopped: only the trigger point) |
| F3 | Trigger mode: Up/Down the trigger level (0.2 div of the source), Left/Right the trigger point. Again: sweep Auto, Normal, Single | Level to 50 % (middle of the signal's extremes; AC: 0 V) and the trigger point to the centre |
| F4 | **Analyze.** Cursors off: the Analyze menu. Cursors on: Analyze mode, the arrows move the selected cursor line; again: T1, T2, T1+2, V1, V2, V1+2 | The Analyze menu, with the cursors on |
| Up, Down, Left, Right | The mode's value: one step | Repeat: steps 1, 2, 4, 8, 16, 25 (the level steps up to 8 times as far) |
| AUTO | **Auto Setup**; tapped again, or Back, cancels it | - |
| Back | Closes what is open, innermost first: a running Auto Setup (settings back), the cursors (the arrows return to the mode before), a toast. In a menu: leaves it | - |
| Measure | Measure menu | - |
| System | Settings | - |
| Play/Pause | Run / stop | Generator output on / off |
| CH1/2 | CH2 on / off (turning it off while selected selects CH1) | - |
| HOR | Next timebase (wrapping); while stopped it applies at Run | - |
| Trig | Trigger edge rise / fall | - |
| Mode | Next screen (the meter) | - |
| Save | Nothing yet | - |
| Power, held 2 s | Off | - |

The trigger point is the horizontal position: Left moves it left of the centre (1 column, 0.04 div, per press), Right
right (more of the record before it); a held arrow accelerates up to a division per repeat (the same for the vertical
position), and a repeated step stops at the centre. A toast gives the value, `limit` at an end, `at Run` when it waits
for Run; stopped, Left/Right pan the stored record instead and the channel positions refuse ("Run first"). Rolling,
the trigger point is fixed.

## Cursors, Analyze menu and Auto Setup

**Cursors** (Analyze > Cursors, or F1 in the Analyze menu): two time lines and two voltage lines. F4 (cursors on) gives
Analyze the arrows and steps the selected line T1, T2, T1+T2, V1, V2, V1+V2 (the F4 card shows it). Time lines move
with Left/Right, voltage lines with Up/Down, 1 column or count per press, accelerating when held; a pair keeps its
distance. F1-F3 give the arrows to their mode with the cursors still drawn, F4 gets them back at the same line, Back
closes the cursors.

**Analyze menu** (F4 with the cursors off, or held with them on; F1-F3 jump to the first three rows): Cursors,
Measurements, Decode, Auto Setup, Home view, Trigger 50 %, Readouts.

**Auto Setup** (AUTO; run on the scope with a 40 MHz sine, 2026-11-30, when 500 mV was the lowest range: 10 ns/div,
500 mV, trigger at the middle, under a second). It sets the sweep to Auto and first looks at the screen at 100 ns and 2 us/div, where a period from
83 kHz to 60 MHz shows twice at 250 MS/s: the counter at 1 ms/div (500 kS/s) takes 40 MHz for 416 Hz. Then it
picks V/div for each channel that is on so the peak-peak fits in 6.4 of the 8 divisions (with no signal at the range it started on, it looks again at 50 mV and 10 mV/div and the starting timebase, so a 20 mVpp signal found from 1 V/div), and the timebase for about
2.5 periods of the larger channel in the 12 divisions; the trigger goes to the larger channel at the middle of its
signal (AC: 0 V) and the trigger point to the centre; never 5 ns/div (2.4 periods of a 20 times interpolated trace).
It stops when a round changes nothing (usually the third), after 8 rounds or 15 s; the toast says `Auto CH2 1V 200us 1kHz`. With no signal (under 5 counts, 0.2 div) all settings come
back and the toast says so. AUTO, Back or Mode cancels and restores V/div, timebase and sweep. Positions, coupling,
edge and CH2 on/off are never touched, and it takes at most one attenuator relay change per channel and round. The algorithm:
[internals.md](internals.md#auto-setup).

The generator output is not on AUTO: use the generator screen (F4, Play/Pause, Auto), `:CHANnel`, Settings >
Generator, or hold Play/Pause on the scope.

## Settings and menus

System opens **Settings**: Channel 1, Channel 2, Trigger, Timebase, Acquire, Measure, Decode, Display, Generator,
System. F1-F3 jump to Channel 1, Channel 2 and Trigger (from System, F3 is two presses); the others by Up/Down and
Right. Every page is two levels deep at most. The Measure key opens the Measure page and F4 the Analyze menu; the
generator has its own screen (Mode twice) and the hold on Play/Pause.

Keys in menus: Up/Down select (wrapping); Right or F1 opens a submenu, steps a choice forward, flips a switch, starts
editing a number or runs an action; Left or F2 steps a choice back (Left on other rows leaves the page); Back or F4
leaves, closing the menu at the top. The Settings and Analyze pages' F1-F3 jump to their rows instead (their cards say
so). Editing a number: Left/Right pick the digit (it starts one below the value's leading digit: 480 mV in 10 mV
steps), Up/Down change it (clamped), F2 changes the sign, F1 applies, Back/F4 restores the old value. Changes apply as
they are made, through the same setters SCPI uses, and a change over SCPI redraws any open menu. Play/Pause, Auto,
CH1/2, HOR and Trig keep their direct meaning with a menu open; Measure and System switch to their menu.

| Menu | Live | Shown, not yet settable (muted) |
|---|---|---|
| Channel 1, 2 | V/div (10 mV-10 V at the BNC, named at the probe tip), CH2 Display, Probe (1X, 10X, 100X), Position (+-4 div, while running) | CH1 Display (always on), Coupling (DC), Invert, BW limit |
| Timebase | Scale (5 ns-1000 s), Position (0.04 div steps, +-10000 div in the editor, the limits clamp it; muted while rolling) | Mode (roll comes on by itself from 100 ms, as stock) |
| Trigger | Edge, Level (whole counts, within +-4 div: 0.4 mV at 10 mV/div, shown to 3 digits), Sweep, Source (with CH2 on), Coupling (DC or AC) | - |
| Acquire | - | Mode (Sample), Averages, Depth (8K) |
| Measure | Source (with CH2 on), Frequency, Period, Peak-peak, Maximum, Minimum, Mean, RMS, Rise time, Fall time | Span, Counter, Duty |
| Generator (Settings > Generator; the screen is Mode twice) | Output, Frequency (sine 1 Hz-25 MHz; square and pulse to 5 MHz, ramp to 1 MHz), Amplitude (10 mV-5 Vpp), Offset (+-2.5 V; amplitude and offset stay at 1 Vpp, 0 V with a fallback record) | Shape (Sine) |
| Display | Readouts (measurement panel), Cursors (also in Analyze) | Persistence, Grid |
| System | Brightness (1-10), Dim after, Auto off, Power key hold, Restore defaults (asks first: F1 Restore, any other key cancels), About | Key beep |

Trigger coupling is DC or AC, as in stock (no HF, LF or noise reject). Each channel keeps one level per coupling, so
switching brings back that coupling's level (AC starts at 0 V). AC removes the signal's mean before the comparator
(checked on the loopback; not with a moved position).

## Generator screen

Status bar with `GEN`, `ON`/`OFF`, shape and frequency; a preview of two periods on a +-5 V scale with the levels and
the period; rows Shape, Frequency, Amplitude, Offset, Duty (pulse) or Symmetry (ramp), Output; card keys. Changes apply
as they are made. Changing the shape leaves the output as it is, unlike `:FUNCtion`, which switches it on as stock.

| Key (generator) | Does |
|---|---|
| Up, Down | Select a row (a held arrow repeats; so do the arrows in the number editor) |
| Right | Shape: next; Output: on/off; a number: edit it in place (number editor as in the menus) |
| Left | Shape: previous |
| F1 | Next shape |
| F2, F3 | Edit frequency, amplitude |
| F4, Play/Pause, Auto | Output on / off |
| Mode | Next screen (the scope) |

## Serial decode

Not in stock. System > Decode chooses the protocol (Off, UART, I2C, SPI), its source channel (UART data, I2C SDA or SPI
clock; the other line on the other channel) and the UART baud (Auto or 1200-921600), the same settings as the
`:DECode` commands. While a protocol is on, the scope screen decodes the record every 500 ms (each read stops the
acquisition briefly) and shows a strip above the soft keys: a tag with the protocol and baud, or why nothing decoded,
then a box per frame with the value in hex (I2C addresses with `R`/`W`), red on a framing or parity error. Stopped,
each box sits under its frame. Running, the frames are listed in order from the left instead, because the capture is
another acquisition than the drawn one ([why](internals.md#deep-read-and-decode-alignment)); stopping or starting
decodes at once. I2C and SPI are only host-tested; UART is checked on the loopback.

Choose the timebase so a record (8000 samples) holds enough samples per bit:

| Timebase | Record rate | Record | UART up to (4 samples/bit) | 10 frames fit from | Baud detected from |
|---|---|---|---|---|---|
| 5 ns-2 us | 250 MS/s (125 with CH2 on) | 32 us | front end: about 30 MHz | 3.1 M | 490 k |
| 5 us | 125 MS/s | 64 us | front end (about 30 MHz) | 1.6 M | 245 k |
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

The front end (CH1, 50-ohm source, 500 mV/div) was measured with the generator on the loopback (2026-11-30): -3 dB at about
32 MHz, flat within 0.5 dB to 10 MHz, and a 10-90 % rise of 11.5 ns (0.35 / tr = 30 MHz). Both include the generator, so
they are lower bounds; the data is in Tools-Bench `hds25s/results/bandwidth.md`.

So 9600 baud wants 200 us-1 ms, 115200 baud 20-100 us; I2C at 100 kHz 200 us (25 samples per clock, about 35 bytes per
record), at 400 kHz 50-200 us. "Baud detected from": below it a bit is longer than the 511 samples detection counts, so
set the baud.

## Meter

On entering the meter screen for the first time the firmware restarts the meter chip (U15) and then selects the last
function used, from the stored settings (DC V without them). A current function (DC/AC A or mA) is never taken up
again, at boot or on re-entering the screen: DC V instead, because the current path puts a shunt across the leads.
Current is selected only by the double HOR press or an explicit SCPI command.

The screen shows: status bar with the function, `AUTO` or `MANUAL`, `HOLD` and `REL` tags, the link state (`LINK`,
`STARTING`, `STALLED`, `NO LINK` after 2 s without a frame), `USB` and the battery; the function with stock's range
label (`20V`, `2kΩ`, `20nF`), for F1-F3 the key's whole cycle with the current one marked; the reading (`OL` over range)
in large seven-segment digits with its unit; the relative reference and `SWITCHING`/`FAILED`/`MISMATCH`; a bar graph of
the reading against the range; Min, Max, Avg and the count; and a trend graph of the last 60 s (one point per 250 ms,
autoscaled, OL as orange marks along the top, gaps without a reading; frozen by hold, restarted by a function change,
relative or Back). In any current mode a red `CURRENT` band replaces the function row and the reading and trend turn
red; after one HOR press an orange band asks for the second. The default view is big (no trend, digits 1.5x tall);
CH1/2 shows the trend. System shows a debug line (frame and bad-frame counts, the last frame in hex).

Hold, relative and the statistics are kept in the MCU, from U15's readings. A function change ends all three; relative
and Back restart the statistics. OL readings are left out of them, and so are frames taken while U15 switches or within
500 ms after any change (they showed half-switched values). The first reading comes about 1.1 s after a function key.

| Key | Does |
|---|---|
| F1 | DC V; again: DC mV. In current mode: DC A; again: DC mA (and back) |
| F2 | AC V; again: AC mV; again: AC Hz (frequency of the AC input, with Hz, kHz or MHz; no range keys there). In current mode: AC A; again: AC mA (and back) |
| F3 | Resistance, then continuity, then diode. In current mode: leaves it |
| F4 | Capacitance. In current mode: leaves it |
| HOR twice within 3 s | Current, DC 10 A (an orange band after the first press asks for the second) |
| HOR, in current mode | Leaves current, back to the function used before it (one press: leaving is always safe) |
| Measure | Range step (manual, then the next range, as Owon's key does) |
| Auto | Autorange |
| Play/Pause | Hold on/off (the trend freezes too) |
| Trig | Relative on/off (to the reading shown) |
| Back | Clear min/max/average and the trend |
| CH1/2 | Trend view on/off |
| System | Debug line on/off |
| Power, held 1 s | Off |

Commands for the meter are in [scpi.md](scpi.md#meter).

## Settings kept over power-off

Kept: the screen last shown, timebase, CH1 and CH2 V/div, CH2 on, trigger source, edge, coupling, level (of the
coupling in use) and sweep, the measurement panel's items and channel, Readouts, brightness, Dim after, Auto off, the
meter's function (never a current one), the generator's shape, frequency, amplitude, offset, duty and symmetry (its
output always starts off), the decode protocol, source and UART baud, and the horizontal position. Channel positions
are not settable yet, so they are not kept. Settings are written a few seconds after the last change and before every
power-off; Settings > System > Restore defaults asks first, then writes the boot defaults at once. A first install by
probe resets them; updates over USB or BLE keep them. Record format and write rules:
[internals.md](internals.md#settings-storage).

## Power and battery

Activity is any key and any command line over USB or USART0 (the BLE bridge). **Dim after** (Never, 30 s, 1 min, 5 min)
lowers the backlight to duty 60; the next key only wakes it (keys sent with `:KEY` act as well). **Auto off** (Never, 10
min, 30 min, 1 h) powers down as the power key does ("Powering off" box), but waits while a host has configured USB (a
session may be logging) or the generator output is on; the full time counts again from then. Both default to Never and
are stored. At 5 % battery or below the backlight runs at half the set level's duty (never below the dim duty), back
above 8 %.

Battery (thresholds in `src/powermgr.h`). The reading is the cell voltage within about 6 mV from 3.66 to 4.17 V,
checked with the scope's own meter wired to the cell terminals during a run-down; it runs about 0.1 V high while
charging. Stock warns at about 3.73 V and switches off at about 3.51 V on this scale (its table for this model; the
board's own cut-out is not measured). The percentage runs from 0 % at 3.61 V under load (3.80 V is 20 %). While the charger is charging (PB0 low) the icon carries a white bolt and the reading is corrected by 90 mV. The icon is
green, yellow below 40 %, red below 3.75 V (back above 3.80 V); a one-time "Battery low" toast shows on the screen in
use (again only after the reading has been above 3.85 V); below 3.61 V for 10 s (a reading back above 3.625 V cancels
the count) a "Battery low" box shows and the scope powers off cleanly, settings written first. A run-down with the
earlier 3.66 V power-off switched off cleanly at 3.662 V at the cell, 31 minutes after 3.76 V on the meter screen
(about 3.2 mV a minute); the 3.61 V point (owner, 2026-11-30) is to be confirmed by the next run-down.

Charge from a USB-A to USB-C cable: with USB-C to USB-C the scope worked but the battery ran down (probably no CC
pull-downs on the socket; [hardware/README.md](hardware/README.md)).
