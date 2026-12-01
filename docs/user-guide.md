# User guide

Screens, keys, menus and settings of the OpenScopemeter firmware. Other docs: [scpi.md](scpi.md) (commands),
[loader-and-updates.md](loader-and-updates.md) (install and update), [internals.md](internals.md) (how it works),
[development.md](development.md) (build and tests). Previews of the screens are rendered by the host build
(`development.md`, "UI previews").

## Keys

One diagram per screen, each key drawn in place with what a tap does and, in orange, what a hold of 1 s does (greyed
keys do nothing there). The tables below say the same in words. The diagrams are generated from
`tools/gen_key_svg.py` ([development.md](development.md), "Tools").

![Scope screen keys](keys-scope.svg)

![Meter screen keys](keys-meter.svg)

![Generator screen keys](keys-gen.svg)

![Menu keys](keys-menu.svg)

![Number editor keys](keys-edit.svg)

![Prompt and running-job keys](keys-prompt.svg)

![Power-on keys](keys-power-on.svg)

## Modes

The Mode key steps scope, meter, generator and back to the scope; `SYST:MODE SCOP|DMM|GEN` picks one. The scope boots into
the screen last shown (stored settings, below), the scope without them. The Play/Pause light is lit only while the
scope runs on its screen. What each switch does to the hardware, compared with stock, is in
[internals.md](internals.md#mode-switching-versus-stock).

Every SCPI command answers in every mode, with two limits: meter changes (function, range, autorange) are refused off
the meter screen, so a current path is never selected without its red band showing, and deep reads and decodes are
refused off the scope screen (the meter's trend borrows their record buffer). `RUN` or `STOP` off the scope sets
the state the scope returns to.

## Scope screen

- Status bar: RUN/STOP pill, the trigger state (`AUTO`, `TRIG`, `WAIT` in Normal or Single, `STOP`), `H` and the
  timebase, `T` with the source channel, edge and level, the sample rate of the running acquisition, `USB` once a host
  has configured the device, `GEN` while the generator is on, and the battery (`?`: no reading yet).
- Left margin: a numbered marker per channel at its 0 V level. Right margin: the trigger level (`T`, in the source's
  colour). Top edge of the grid: the trigger point, at the centre for offset 0 and `h` columns left of it for `h`
  (triangle at the grid's edge when it is beyond it); none while rolling.
- Measurement panel (top right, Display > Readouts): the Measure menu's items for one channel, refreshed at 2 Hz;
  `----` when the FPGA has no value, `>`/`<` when clipped at the screen's edge, `~` before Freq and Period when the value is uncertain (the counter and the screen's own period disagree, or the counter's reads had no majority: the digits are still four, but the last ones may be wrong; the SCPI replies carry no mark). Default: Freq, Pk-pk, Max, Min of CH1.
- Footer: CH1 and CH2 readouts (V/div, coupling, probe; `OFF`), the trigger sweep, `EMU` when the timebase's values
  come from the emulator only, `CAL` when the calibration record looked wrong.
- V/div (Channel menu, F1 Up/Down, `CHAN<n>:SCAL`): stock's ten ranges, 10, 20, 50, 100, 200, 500 mV, 1, 2, 5 and 10 V
  per division at the BNC, for both channels. Crossing between 200 mV and 500 mV switches the input attenuator relay (a click, about
  0.1 s; the key press waits for it); every other step is electronic.
- Probe (Channel menu, `CHAN<n>:PROB`): 1X, 10X, 100X or 1000X, software only (stock has the first three); **10X on both channels at a fresh start and after Restore defaults** (before 2026-11-30: 1X), and the choice is kept with the other settings. The ranges stay 10 mV-10 V at the
  BNC; everything shown or replied for that channel is at the probe tip (V/div, soft keys, menus, measurements, trigger
  level, `CHAN<n>:SCAL`, cursors), so 10X reads 100 mV to 100 V per division, 100X 1 V to 1 kV and 1000X 10 V to 10 kV (the screen writes `10kV`, `2.5kV`; SCPI stays in volts). The trigger level reaches 4 divisions, 40 kV at 10 kV/div; the saved level is kept in counts, so it holds at any probe. Changing the probe
  keeps the trigger's counts, so its level reads 10 times higher at 10X.
- Vertical position (Channel menu, `CHAN<n>:OFFS`, in volts): +-4 div, 0.04 div per step; the ground marker follows and a trigger
  level pushed past +-4 div is pulled back. Only while running (stopped, the stored record would not move with it).
- Horizontal position (Timebase > Position, `TIM:OFFS` in seconds, Left/Right in F2 and F3 mode): the trigger point
  moves left (positive) or right of the centre, 0.04 div per column, 25 columns a division. Limits: half a record right
  of the centre (-8 div at 1 ms) to 5 M samples of delay left of it; past one the value is clamped. Running, only the
  trigger point moves; stopped, Left/Right pan the stored record (100 ns/div and slower). At 5-50 ns/div, after a
  timebase change while stopped, and while rolling, the stored offset waits for Run (toast `at Run`). Rolling
  (100 ms/div and slower), the offset is ignored as in stock: keys and menu do nothing, no marker. The offset is kept
  as a time, so a timebase change recomputes the columns and going back restores them. *Not checked on the scope yet*
  ([horizontal-position.md](re/horizontal-position.md), "Checks on the scope").
- Cursors (Analyze > Cursors): two time cursors and two voltage cursors in pink over the grid; the selected line(s)
  solid, the others dotted. A box at the top left shows dT, 1/dT, V1, V2 and dV for the Measure menu's source channel.
- Rise and fall time (Measure menu, `:MEASure:CHANnel<n>:RTIMe?`/`FTIMe?`): 10-90 %, within +0.3 to +1.3 % of ramps with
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

**Colours** mean the same on every screen (owner's review, 2026-11-30): green running, on or OK (RUN, generator `GEN`
and `ON`, link, battery); red stopped, frozen or danger (STOP, the meter's HOLD and AUTO HOLD, current mode, errors,
battery low); orange focus and caution (selection, titles, toasts, OL, `EMU`); yellow and blue the channels (yellow is
also the meter's own colour); violet math, reference and the meter's REL; pink cursors. Readings themselves keep the
text colour: the tags, bars and bands carry the state.

**Key events.** A tap acts at once, on press. A key other than an arrow held for 1 s is a hold (F1-F4 and Play have
one: it takes back what the tap changed, then does its own work). An arrow held 0.4 s repeats every 80 ms, and the
step doubles every 4 repeats (1, 2, 4, 8, 16, then 25 = a division). A press that only woke the dimmed screen starts no
hold or repeat. In menus a repeat moves only Up/Down and the number editor; the generator screen is the same. A hold
while a menu or the message box is open, or Auto Setup runs, does nothing. Holds and repeats are *not yet checked on
the scope* (host tests only). `:SYSTem:KEY` sends them: `F2,1200` is a hold, `RIGHT,1000` a hold-to-repeat
([scpi.md](scpi.md#debug-commands)).

| Key (no menu open) | Tap | Hold (1 s) / repeat |
|---|---|---|
| F1 | Scale mode: Up/Down the selected channel's V/div (Up = larger, 10 mV-10 V at the BNC, the toast says `limit` at the ends), Left/Right the timebase (previous/next of stock's 35; a stopped scope applies it at Run). Again: CH1 / CH2 | Probe of the selected channel: 1X, 10X, 100X, 1000X, 1X... (toast) |
| F2 | Position mode: Up/Down the selected channel's vertical position (+-4 div, 0.04 per press, running only), Left/Right the trigger point. Again: CH1 / CH2 | Home view: trigger point to the centre, both channel positions to 0 (stopped: only the trigger point) |
| F3 | Trigger mode: Up/Down the trigger level (0.2 div of the source), Left/Right the trigger point. Again: sweep Auto, Normal, Single | Level to 50 % (middle of the signal's extremes, exactly 0 V when that is within half a count of it; AC: 0 V) and the trigger point to the centre |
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
| Save | **Screenshot** into the scope's flash, on any screen (menus and prompts too): toast `Saved 3/20`; see [Screenshots](#screenshots) | - |
| Power, held 1 s | A "Hold to power off" box fills while the key is down (release cancels); when it is full the backlight goes off at once and the settings are written unseen, then the scope switches off | - |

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
2.5 periods of the trigger channel (below) in the 12 divisions; the trigger stays on the channel selected as its source when that channel has a signal (only if it has none does it go to the larger one, as OpenOSC does) at the middle of
its signal (AC: 0 V) and the trigger point to the centre; never 5 ns/div (2.4 periods of a 20 times interpolated trace).
It stops when a round changes nothing (usually the third), after 8 rounds or 15 s; the toast says `Auto CH2 1V 200us 1kHz`. With no signal (under 5 counts, 0.2 div) all settings come
back and the toast says so. AUTO, Back or Mode cancels and restores V/div, timebase and sweep. Positions, coupling,
edge and CH2 on/off are never touched, and it takes at most one attenuator relay change per channel and round. The algorithm:
[internals.md](internals.md#auto-setup).

The generator output is not on AUTO: use the generator screen (F4, Play/Pause, Auto), `OUTPut`, Settings >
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
steps), Up/Down change it (clamped), F2 changes the sign, F1 applies, Back/F4 restores the old value. The generator's Frequency editor (here and on the generator screen) starts on the **1-2-...-9 grid**: Up/Down step 1, 2 ... 9 x 10^n Hz
(900 Hz, 1 kHz, 2 kHz ... 9 kHz, 10 kHz ...; a step back returns to the same value, a value off the grid goes to its neighbour in the
direction pressed, and the shape's limit stops it: sine 25 MHz, square and pulse 5 MHz, ramp 1 MHz); Left or Right switches to the digit editor for an exact
value (the card says which). Changes apply as
they are made, through the same setters SCPI uses, and a change over SCPI redraws any open menu. Play/Pause, Auto,
CH1/2, HOR and Trig keep their direct meaning with a menu open; Measure and System switch to their menu.

| Menu | Live | Shown, not yet settable (muted) |
|---|---|---|
| Channel 1, 2 | V/div (10 mV-10 V at the BNC, named at the probe tip), CH2 Display, Probe (1X, 10X, 100X, 1000X), Position (+-4 div, while running) | CH1 Display (always on), Coupling (DC), Invert, BW limit |
| Timebase | Scale (5 ns-1000 s), Position (0.04 div steps, +-10000 div in the editor, the limits clamp it; muted while rolling) | Mode (roll comes on by itself from 100 ms, as stock) |
| Trigger | Source (with CH2 on), Edge, Level (whole counts, within +-4 div: 0.4 mV at 10 mV/div, shown to 3 digits), Trigger 50 % (as the F3 hold; closes the menu), Sweep, Coupling (DC or AC) | - |
| Acquire | - | Mode (Sample), Averages, Depth (8K) |
| Measure | Source (with CH2 on), Frequency, Period, Peak-peak, Maximum, Minimum, Mean, RMS, Rise time, Fall time | Span, Counter, Duty |
| Generator (Settings > Generator; the screen is Mode twice) | Output, Frequency (sine 1 Hz-25 MHz; square and pulse to 5 MHz, ramp to 1 MHz), Amplitude (10 mV-5 Vpp), Offset (+-2.5 V; amplitude and offset stay at 1 Vpp, 0 V with a fallback record) | Shape (Sine) |
| Display | Readouts (measurement panel), Cursors (also in Analyze) | Persistence, Grid |
| System | Brightness (1-10), Dim after, Auto off, Restore defaults (asks first: F1 Restore, any other key cancels), Self calibration, Trim results, Reset trims (asks first), About | Key beep |

Trigger page row moves (for `:SYSTem:KEY` sequences): Trigger 50 % is row 4, after Level, so Sweep and Coupling are
one row lower than before; it is still in Analyze as well.

Trigger coupling is DC or AC, as in stock (no HF, LF or noise reject). Each channel keeps one level per coupling, so
switching brings back that coupling's level (AC starts at 0 V). AC removes the signal's mean before the comparator
(checked on the loopback; not with a moved position).

## Self calibration

Settings > System > **Self calibration** trims this unit's own errors, in two steps, each with a prompt (F1 starts it, F2
skips it, Back or any other key quits). It needs no terminators and sends nothing stock's factory calibration does
(AGENTS.md); about 30 s a step by the waits it makes (not timed on the scope). Not run on the scope yet (todo.md has the test plan).

1. **Zero** (prompt "Disconnect both inputs"): no cable from Gen Out (its off level is not 0 V: -8.7 counts at 10 mV/div on
   this unit), best a 50 ohm terminator on each BNC or each probe tip on its ground clip; open BNCs work but pick up hum. The
   generator output is turned off. Per range, 10 mV to 10 V, CH2 is turned on and both channels are read at position 0 at
   10 ms/div, starting from stock's registers (any earlier zero trim is cleared first, so a wrong one cannot make it refuse).
   After every range or trim change it waits (1 s), and between records 0.4 s, so each record is a fresh one. The mean of the
   first 100 ms of a record (a whole number of 50 and of 60 Hz periods) is the reading; the routine moves the position DAC
   (`50`/`51`) until a 0 V input reads 0 (within 0.3 count, up to 4 corrections) and keeps the step as that range's zero trim,
   so the trace, the measurements and the trigger all read from the right zero. Refused, with nothing stored: a clipped input;
   a record with more than 10 counts peak-peak (30 at 10-50 mV/div, where an open BNC picks up mains hum: there it is read
   three times and the means must agree within 0.3 count); a mean more than 20 counts from 0. The box names the channel and
   range. A step takes about 30 s.
2. **Image** (prompt "Connect Gen Out to CH1"; a plain BNC cable, a 50 ohm feed-through on it is fine). CH2 is turned off
   (250 MS/s needs one channel), the generator gives a 31.25 kHz sine of about 6 divisions at each range (up to its 5 Vpp)
   and per range the routine finds the `5A` trim (+-24) that minimises the image at 125 MHz - 31.25 kHz that the two ADC
   halves' gain difference makes (about -43 dB stock; this unit's hand-found trims bring it to -62..-70 dB;
   [internals.md](internals.md#self-calibration)). A range where the tone is under 20 counts (5 V and 10 V from 5 Vpp, 2 V
   through a feed-through) takes the nearest measured range's trim, marked `c`; `*` marks a trim at its limit (2 V:
   the gain difference is more than 24 steps). No signal, a clipped one, or no range with 20 counts is refused with
   nothing stored; the generator is off afterwards and its own settings are back.

While a step runs the progress box shows it (Back cancels everything: trims and every setting come back); after the
second step, **Trim results** shows per range the offset each zero trim removes (mV at the BNC, from the stored trim),
the `5A` trim and the image after it (dB below the tone, from the last run since power-on, else `--`). **Reset trims**
(asks first) sets all zero and `5A` trims to zero, which are stock's registers. The zero trim fixes what is read from the mean (Mean, RMS, the position and the trigger level) but not Vpp, Max or Min, which
include the noise (kept per range: `:SYSTem:TRIM:RESults?`). The trims are kept over power-off (not touched by Restore
defaults), are the ones `:DEBug:ILV` shows, and carry a tag of this unit made from its calibration record: trims from another
unit (a copied flash) are ignored at boot and refused by every command. A refused or cancelled run leaves nothing behind:
the next one starts from the stored trims; commands: [scpi.md](scpi.md#self-calibration).
The screen is used meanwhile: the scope's settings, positions, CH2, timebase, sweep and the generator are put back
after each step, and a screen or power change, or the loader, cancels it the same way.

## Generator screen

Status bar with `GEN`, `ON`/`OFF`, shape and frequency; a preview of two periods on a +-5 V scale with the levels and
the period; rows Shape, Frequency, Amplitude, Offset, Duty (pulse) or Symmetry (ramp), Output; card keys. Changes apply
as they are made. Changing the shape leaves the output as it is, here, in Settings > Generator and with `SOUR:FUNC` (stock's `:FUNCtion` and its menu switched it on).

| Key (generator) | Does |
|---|---|
| Up, Down | Select a row (a held arrow repeats; so do the arrows in the number editor) |
| Right | Shape: next; Output: on/off; a number: edit it in place (number editor as in the menus) |
| Left | Shape: previous |
| F1 | Next shape |
| F2, F3 | Edit frequency (Up/Down on the 1-2-...-9 grid, Left/Right for digits: see Settings and menus), amplitude |
| F4, Play/Pause, Auto | Output on / off |
| Mode | Next screen (the scope) |

## Serial decode

Not in stock. System > Decode chooses the protocol (Off, UART, I2C, SPI), its source channel (UART data, I2C SDA or SPI
clock; the other line on the other channel) and the UART baud (Auto or 1200-921600), the same settings as the
`DEC:*` commands (OpenOSC's names; `DEC:DATA?` gives the last decode as CSV). While a protocol is on, the scope screen decodes the record every 500 ms (each read stops the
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

At 250 MS/s the two converters differ in gain by 1.2-1.5 % on stock's calibration, which puts a copy of the signal
about 43 dB down at 125 MHz minus its frequency (it shows in the deep record and in a spectrum, not on the screen). This
unit's `5A` trims (`:DEBug:ILV`, kept with the settings) bring it to -62..-70 dB on 10 mV-1 V/div; 2 V and above are not
trimmed yet. What is left is an offset difference of a quarter to a half count (a line at 125 MHz, -53 to -57 dB).
Details and how to trim another unit: [internals.md](internals.md#interleave-correction), Tools-Bench
`hds25s/results/interleave.md`.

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
in large seven-segment digits with its unit; the relative reference (the notes `SETTLING`, `FAILED` and `MISMATCH` are not shown: build with `-DMETER_NOTES=ON` to see them; the readings they flag stay out of Min, Max and Avg either way); a bar graph of
the reading against the range; Min, Max, Avg and the count; and a trend graph of 10 s, 1 min, 10 min or 1 h (Up/Down; 1 min at first; 240 columns, each the lowest and
highest reading of its slice of time, drawn as a bar, so a slow trend keeps its spikes; autoscaled, OL as orange marks along the top, gaps
without a reading; frozen by hold, restarted by a function change, relative, Back or a change of span). In any current mode a red `CURRENT` band replaces the function row and the reading and trend turn
red, with the jack to use under the title: `A jack` for A, `mA jack` for mA (the case marks the jacks `A` and `mA`, owner 2026-11-30); after one HOR press an orange band asks for the second. The default view is big (no trend, digits 1.5x tall);
CH1/2 shows the trend. System shows a debug line (frame and bad-frame counts, the last frame in hex).

**Auto hold** (Trig/Δ held 1 s; the status bar says `AUTO HOLD`, muted while it waits for a reading and lit while one is held): a reading that stays
within 3 display counts of its first value for 1 s is held (the display stays on it) and the buzzer beeps (100 ms on the FPGA's buzzer register;
a beep is a guess until checked on the scope). A later reading replaces it only if it is more than 10 counts away and steady for a second; OL
and readings within 10 counts of zero are never taken, so lifting the leads leaves the last reading on the screen. Counts are the display's, so the
bands follow the range (10 counts is 10 mV on the 2 V range, 1 ohm at 986 ohm). Min, Max, Avg and n then cover the readings held, not the live ones (Back clears them).
Play (tap) lets go of the held reading and waits for the next; Trig/Δ held again ends auto hold. REL applies to the held reading, a manual hold (`SYST:DMM:HOLD 1`) overrides it,
and it stays on over a change of function, so a row of parts can be measured one after another. It also works in thermocouple mode (high resolution
moves slowly, so it holds when the temperature does not). It is not kept over power-off.

Hold, relative and the statistics are kept in the MCU, from U15's readings. A function change ends all three; relative
and Back restart the statistics. OL readings are left out of them, and so are frames taken while U15 switches or within
500 ms after any change (they showed half-switched values), and the first frame after U15 changes range by itself in autorange (it can show 0 or the old digits at the new scale). The first reading comes about 1.1 s after a function key.

| Key | Does |
|---|---|
| F1 | DC V; again: DC mV; again: temperature (thermocouple, below); again: DC V. In current mode: DC A; again: DC mA (and back) |
| F2 | AC V; again: AC mV; again: AC Hz (frequency of the AC input, with Hz, kHz or MHz; no range keys there). In current mode: AC A; again: AC mA (and back) |
| F3 | Resistance, then continuity, then diode. In current mode: leaves it |
| F4 | Capacitance. In current mode: leaves it |
| HOR twice within 3 s | Current, DC 10 A (an orange band after the first press asks for the second) |
| HOR, in current mode | Leaves current, back to the function used before it (one press: leaving is always safe) |
| Measure | Range step (manual, then the next range, as Owon's key does). In temperature: normal or high resolution |
| Auto | Autorange. In temperature: the thermocouple type (K, J, T, E) |
| Up, Down | The trend's span, longer or shorter: 10 s, 1 min, 10 min, 1 h (a toast names it, `limit` at the ends; in the big view it says that CH1/2 shows the trend). In temperature they change the fixed cold junction by 0.5 °C (1 °F) in the big view or when the junction is fixed, else the span |
| Left, Right | In temperature only: Left picks the cold junction's source (MCU sensor or a fixed value), Right the unit (°C or °F) |
| Play/Pause | Hold on/off (the trend freezes too). In auto hold it lets go of the held reading |
| Trig/Δ | Relative on/off (to the reading shown): Δ is the key's meter function |
| Trig/Δ, held 1 s | Auto hold on or off (the tap before it is taken back) |
| Back | Clear min/max/average and the trend |
| CH1/2 | Trend view on/off |
| System | Debug line on/off |
| Power, held 1 s | Off |

### Thermocouple mode (°C)

A thermocouple turns the scope into a thermometer. Plug it into the **V and COM jacks** (the same two as DC V; mind the
polarity: on the American colour code the red lead is the negative one) and press **F1** until the
status bar says `°C` (DC V, DC mV, then °C; Right switches to °F). The meter chip stays in DC mV on its one 200 mV range (0.01 mV a count,
about 0.25 °C on type K), so it sends nothing it does not send for DC mV; the firmware turns the millivolts into a
temperature with the NIST ITS-90 reference functions for the type chosen (K by default; Auto steps K, J, T, E).

A thermocouple measures the *difference* between its hot tip and its other end at the jacks, so the reading needs the
temperature of the jacks (the cold junction). The default is the **MCU's own temperature sensor** (inside the case, not at
the jacks), smoothed with a 10 s time constant. It reads well above the room (40 °C in an 18 °C room after hours on and
charging: the chip heats itself, and the datasheet's typical values are only typical), so **the offset is large, -22 °C on
the first unit tried. Set it once, after the scope has warmed up** (on a while, a few minutes at least; from a cold start
the sensor reads low until the board is warm, and the cold junction with it): put the scope next to another thermometer
at room temperature, then send `:DEBug:TEMP:OFFSet <degC>` so that `:DEBug:TEMP?` shows that thermometer's value (the
offset is the difference, e.g. `-22.1`); it is kept over power-off and Restore defaults. The sensor tracks the board's
warming but not the jacks' own temperature, so a reading is best with the scope settled. For a
quick check with no offset, press Left to use a **fixed junction** instead (25.0 °C by default; Up and Down set it,
or `SYST:DMM:TEMP:CJUN <degC>`) and enter the room temperature at the jacks.

The screen: the reading in °C with 0.1 resolution, the type, the cold junction and its source under it, and the
usual Min, Max, Avg and count (in °C), trend graph, hold and relative. The meter chip converts about twice a second
and repeats each result in its 30 frames a second, so the normal view takes **the mean of the last two conversions and
shows a new value (and a statistics point) once a second**; `MEAS?` follows it. `OL` with `OVER RANGE` means the
meter input is over range (4.1 V from the cell wires gave it), **not an open thermocouple: an open input reads about
0.1 mV, a temperature near the cold junction's, and cannot be told from a real reading** (OpenOSC found the same on
its meter). A thermocouple that reads the junction temperature after warming it is probably not connected. `LIMIT` is a
voltage beyond the type's range; `NO CJ` no believable sensor reading (or a junction outside -50 to 100 °C, e.g. a
large offset on a hot sensor); `NOT 200mV` a frame not on the 200 mV scale. No range keys: the range is held. A change
of type, source, view or unit ends relative and the statistics.

**°C or °F** (Right, `SYST:DMM:TEMP:UNIT C|F`, kept over power-off): the reading, Min/Max/Avg, the trend, the fixed
junction and its Up/Down step are all in the unit chosen (SCPI readings stay in degC, as OpenOSC); high resolution
still shows 0.01. A relative delta (REL) is the temperature change in that unit, so 1 °C of change reads 1.8 °F, with no
32 °F offset. The offset of the MCU sensor and `:DEBug:TEMP?` stay in °C.

**High resolution** (Measure key, `SYST:DMM:TEMP:RES HIGH`): shows 0.01 °C, to watch changes rather than for
absolute accuracy. The extra digit comes from averaging: the voltage is smoothed with a first-order filter of
**3 s time constant** (a step reaches 63 % in 3 s and 95 % in 9 s; a jump over 0.25 mV, about 6 °C, restarts it at
the new value, as does a pause over 6 s) and the cold junction is **frozen at the (smoothed) value it had when the view
was chosen or the mode entered**, so the sensor's own warming cannot drift the reading. Every frame updates this view, 30
a second; the filter makes it smooth. Press **Trig** to zero it: the screen then shows the
change in °C since that moment, with two decimals (REL, as everywhere; the reference stays in view). The statistics
and trend use the smoothed readings. The last digit means something only if the thermocouple's own noise moves the
count by a count or two; with a perfectly steady voltage it stays at one of the 0.25 °C steps.

Accuracy to expect: U15's DC mV has an offset (000.12 mV with open leads, about 3 °C on type K), a type K
thermocouple is good to about 2 °C anyway, and the MCU sensor adds its own offset; so absolute values are for a
rough check, differences are good.

Commands for the meter are in [scpi.md](scpi.md#meter).

## Settings kept over power-off

Kept: the screen last shown, timebase, CH1 and CH2 V/div, CH2 on, trigger source, edge, coupling, level (of the
coupling in use) and sweep, the measurement panel's items and channel, Readouts, brightness, Dim after, Auto off, the
meter's function (never a current one), the trend's span and thermocouple settings (type, junction source and fixed value, view, unit), the generator's shape, frequency, amplitude, offset, duty and symmetry (its
output always starts off), the decode protocol, source and UART baud, and the horizontal position. Also kept, and not touched by
Restore defaults: the unit's trims, the interleave trims (`:DEBug:ILV`, [internals.md](internals.md#interleave-correction)),
the zero and `5A` trims of Self calibration and the MCU temperature sensor's offset (`:DEBug:TEMP:OFFSet`). Channel positions
are not settable yet, so they are not kept. Settings are written a few seconds after the last change and before every
power-off; Settings > System > Restore defaults asks first, then writes the boot defaults at once. They are kept in the scope's data flash (the settings from before are copied there once, at the first start of this build), so
neither an update over USB or BLE nor a first install by probe resets them. Record format and write rules:
[internals.md](internals.md#settings-storage).

## Screenshots

Save (any screen, any state: menus and prompts too) stores the screen in the scope's data flash: a toast `Saved 3/20`
(shots kept, of at most 20; the oldest goes when full) or `Save failed`, `Busy`, `No data flash`. It is the whole picture as the
screen shows it, **the grid and the traces included** (the scope reads it back from the FPGA, as `DISP:DATA? PNG` does), kept as a small PNG
(2-10 KB, 40 KB at the very worst) with the uptime and the screen's name (OSC, DMM, AG).

The screen freezes for a fraction of a second (about 0.3-0.6 s; keys wait their turn, nothing is lost) while a shot is read back and written; the next slot is
erased afterwards in the background. `Busy` means a host is reading a reply or Self calibration runs: press again. List and fetch them from a host:
`oscm.py shots`, `oscm.py shots get 3`, `oscm.py shots get all -o dir` (PNG files, as they are: [scpi.md](scpi.md#screenshots-in-flash)); `oscm.py shot` takes one
of the live screen without a key. Settings writes wait while a save or the erase after it runs. A cut in power during a save loses that shot only.
They are not touched by Restore defaults or an update.

## Power and battery

**Dim after** (Never, 30 s, 1 min, 5 min; `SYST:DISP:TIM 0|30|60|300`) counts keys only and lowers the backlight to duty 60
(`SYST:DISP:DIM?` reads 6 %); the next key only wakes it (keys sent with `:KEY` act as well), a command line neither holds
the dim back nor wakes the screen. **Auto off** (Never, 10 min, 30 min, 1 h; `SYST:POW:TIM 0|10|30|60`, minutes) counts
keys and command lines over USB or USART0 (the BLE bridge), and powers down like the power key, with the "Powering off" box and the screen lit, but waits while a host has configured USB (a
session may be logging) or the generator output is on; the full time counts again from then. Both default to Never and
are stored. At the end of the power key's hold the backlight goes to duty 0 (the value stock writes when its backlight
timer runs out) before the settings are written, so the screen is dark during the shutdown (OpenOSC #245); auto off and
the battery cut-out keep their box lit, as a shutdown warning. Nothing refuses a shutdown once the hold is full, so there
is no relighting. At 5 % battery or below the backlight runs at half the set level's duty (never below the dim duty), back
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
