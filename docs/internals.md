# Internals

How the firmware does what the [user guide](user-guide.md) describes, with the measurements behind it. Research on
the stock firmware is in [re/](re/) (FPGA register map in [re/fpga-registers.md](re/fpga-registers.md), firmware
analysis, bring-up notes) and [hardware/](hardware/) (board, debug access, backups). Register names such as `1C` are
FPGA register numbers in hex.

## Mode switching versus stock

`src/modes.c` switches the screens: the Mode key steps scope, meter, generator, scope, and `:MODe OSC|DMM|AG` picks
one (stock's names; `:MODe?` replies with them). It boots into the screen last shown (`BOOT_MODE` in `src/main.c`
without stored settings). Each switch leaves one screen, then enters the next. What stock does, from its `:MODe`
handler (`0801C3A8`, mode byte `20001C70`) and Mode-key paths (`0803515E`, `0803D74E`):

| Switch | Stock | Ours |
|---|---|---|
| Leaving the scope | Acquisition stopped (`0801050C(1)`): PB9 high, Play/Pause light off | The same (`0x2D` = 1); the run state is kept for the return |
| Entering the scope | Acquisition running (`0801050C(0)`), USART1 RX interrupt off | Both front ends, trigger and levels rewritten, then the run state it had (stock: always Run); stopped, the screen's window over the kept record |
| Entering the meter | RX interrupt on; U15 started (`0xAA` bit 0, 500 ms, `EE`, volts: `08019C08(1)`) only if its 300 s keep-alive (`200003C0`, set by `0803F5C4`) has run out | The same, then the last function used, never current; the trend restarts |
| Leaving the meter | Keep-alive reloaded (`0803516C`); nothing sent to U15 | Volts first (no shunt across the leads behind another screen), RX interrupt off, keep-alive from now |
| Outside the meter | `0xAA` bit 0 cleared once the keep-alive is over (`08035A78`, from the loop `0801834C`) | The same (`meter_poll` in every mode) |
| Generator | Output left as it is by every switch | The same |

## Scope setup and calibration

Owon's FPGA bitstream stays in place and does the work, as under the stock firmware: it acquires, draws the graticule
and the trace into the waveform area (x 10-311, y 19-220), which our frame leaves at pixel value 0. `scope_init()`
(`src/scope.c`) writes the FPGA setup the stock boot writes for CH1 at stock's saved settings (1 ms/div, CH1 1 V/div
DC, trigger CH1 rising 480 mV auto), in the same order and with the same 220 values (`tools/scope_boot_check.py`
compares them with the stock boot logged over SWD). It leaves out the generator's table and DACs (output stays off),
and does not touch U15 or the meter pins.

Calibration comes from the unit's own record in MCU flash (`0x0807D800`, read only): front-end trims, position DAC,
interleave offset and clip limits, `0xD0`. The trigger-delay shift (`22`/`24`) uses the values stock wrote on this
unit, because its lookup in the record is not decoded yet; the log says so at boot.

**Scope screen details** (`src/scope_ui.c` fills `src/ui/scope_screen.c`):

- Measurement panel: the Measure menu's items from the FPGA's registers through `oscfmt_measure_value` (the numbers the
  SCPI replies carry).
- Vertical position: +-4 div in counts (25 per division), written as stock's position change (`37`/`38`, `29`,
  `50`/`51` from the record's DAC line, `B2`-`B7`, trigger levels). Stopped, the stored record would not move with it
  (stock's display shift `6E`/`6F` is not decoded), so the item is muted.
- Cursors: time cursors run from the grid's first line to its last (columns 0-300, 25 per division, 150 on the centre
  line at x 160; centre row 119, both read back on the scope); times use the timebase the record was taken at.
- Rise and fall time: the FPGA's 10-90 % counts with stock's levels (`F2`/`F3`), checked with Tools-Bench
  `loopcheck.py edges`.

## Vertical ranges and the attenuator relays

Stock's ten ranges, 10 mV to 10 V per division at the BNC (`:CH1:SCALe 5mV` and `20V` are refused there), for both
channels; with a probe 10X or 100X only the names at the tip change. A step rewrites, in stock's order (`scope.c`
`fe_apply`, from `080235C8` and the sweeps in `out/firmware/sweep-vdiv.txt`): the trims `59`/`5A` from the record
(+0x280, +0x2A0), the attenuator and gain `2A`/`58`, the channel position `37`/`38`/`29`, the position DAC `50`/`51`
(two record points per range, +0x200 and +0x240) with `B2`-`B7`, and the trigger thresholds `33`-`36`.

`2A` bit 0 (CH1) or 1 (CH2) is set from 500 mV up. Stock brackets every change of it, and of nothing else we know,
with a pulse on `AE` and `7F` (`08015E1C`): both 1 right after the trims, 100 ms of waiting, then `2A` and `58`, and
both 0 again 400 ms after that from its main loop (501 ms after the first write, emulated: the same at every
range). Ours does the same only when `2A` changes (200 mV <-> 500 mV: 50 of the 90 ordered pairs of ranges), so the
other steps are as they were before the lower ranges existed: the call blocks the 100 ms (the watchdog fed), and
`scope_relay_poll`, called from `modes_poll` in every screen, ends the pulse. The coils (*likely* latching
relays: `docs/re/fpga-registers.md`) are never left driven: a pulse still running when the loader is requested is
ended first. Stock rewrites the trims, `37`-`38`, `29`, `50` and the levels twice per change and does not write `59`
for a CH2 step in two-channel mode; ours writes each once and both trims, with the same values.

Not done (as before for 500 mV-10 V): a V/div change while stopped does not rescale the stored record on screen.
Stock does it with the display gain `6C`/`6D` (0x400 times the old V/div over the new, 0x800 after 1 V -> 500 mV,
0xFFFF at most) and the shifts `6E`/`6F`, `70`/`71`; and in roll mode (100 ms/div and slower) it waits 300 ms after
a V/div change and restarts the acquisition (`080236B0`). Both matter more now that one step can change the gain a
thousandfold.

**The trigger level is kept in microvolts**, as stock keeps it (`20001C70` + 0x58: 480000 at boot, 2800 for 3 mV
asked at 10 mV/div): whole counts, so 0.4 mV a count at 10 mV/div, 2.80 mV for 7 counts. A range change converts it to
the new range's counts and clamps those at +-4 division, without touching the level, so going back restores it. Its
reply text is stock's three significant digits (`oscfmt_level`). `cal_trig` takes microvolts for that reason.

## Timebases

`src/timebase.c` (hardware-free, `tests/test_timebase.c`): stock's 35 steps, 5 ns to 1000 s per division, with its
names (`5.0ns`, `20us`, `1.0ms`, `1000s`) and sample-rate strings (`250MSa/s` ... `500KSa/s` ... `0.5Sa/s`). The
divider (`12`/`13`) is stock's as logged; the window (`1C`, `1E`, `20`, `25`) follows from the rate: 12 divisions over
300 columns, centred on the 8K record, which reproduces stock's emulated sweep for all 35. 2 us/div and faster run at
250 MS/s (`14` = 2) with one channel, 125 MS/s with two (500 ns with two channels is 2.5 samples a column: `1E` = 3,
as stock's emulated writes). From 100 ms the roll flag (`26`) is set and `1C` = `7CF`, as stock's emulated sweep shows;
the screen readout is unchanged there (stock reads the roll position `3F`, not modelled). The trigger delay
(`22`-`24`) comes from the record per timebase (`cal.c`); stock's values on this unit are the fallback. Only 5 us, 20
us and 1 ms matched stock on the scope (footer `EMU` on the others). On the scope, stock's window registers at 5 ns,
200 ns and 2 us differed from the emulator in ways no screen could use (`1E` = `7FFFFFFF` at 5 ns); we use the
emulator's.

**Fast timebases, screen readout and frequency** (checked on the scope with a 40 MHz sine, 2026-11-30). The display is
right at 5 ns to 100 ns: 4.8 periods in 12 divisions at 10 ns, 48 at 100 ns. At 100 ns/div and faster (`20` = 300) the
FPGA's screen readout is 300 values, one per column, and the other 300 reads repeat them; read as 300 (max, min) pairs
that shows half the columns, which is the "2x" seen with `deepcheck.screen` and a host taking 600 values over 12
divisions. `scope_read_screen` sends each value twice, so the reply is 300 pairs at every timebase. Column 0 is record
sample `1C` + `22` + 4 at 100 ns (exact; `1C` + `22` + 7 x `1E` - 5 from 200 ns); 50 ns and faster are not mapped
(the phase of column 0 mod one period was 3.5, 4.6, 0.6 and 1.6 samples at 50, 20, 10 and 5 ns, no simple rule). The
counter (`D4`, `DE`) counts the interpolated data at 100 ns and faster: the measurement's rate is the sample rate times
`25` (our box read 8 MHz for 40 MHz at 20 ns without it), and the pair read at 5-200 ns flickers between two values
(periods and span are read at different moments). So `scope_measure` also reads the screen's period (`screenfreq.c`:
rising crossings of the middle with hysteresis, streamed from the readout while running, up to 2 us/div, one value per
column from 4.5 columns a period, pairs from 8) and `oscfmt` shows the screen's frequency where the counter's differs
by more than 15 %. The counter was exact at 1 us and 5 us (40.00 MHz); stock's 30 MHz cap is kept unless the rate is
over three samples a period (`rate / 3`).

## Horizontal position

`:HORizontal:OFFSet` and Timebase > Position (`src/timebase.c`, `src/scope.c`): the trigger point moves left
(positive) or right of the screen centre in columns, 25 per division, 0.04 div each. The formulas are stock's
(`re/horizontal-position.md`, from its app emulated) and `tests/test_timebase.c` checks them against its writes
(`tests/hpos_cases.h`, `tools/gen_hpos_cases.py`: running pre/post-trigger counts `15`/`17` and `22`/`24` at every
timebase from 5 ns to 50 ms, 8K and 4K, one and two channels, and the limits and stopped pans). Running, the offset
changes only `15`/`17` (and `24` at 5-50 ns, where a column is a fraction of a sample); the screen window stays.
Limits: half a record right of the centre (-8 div at 1 ms) to 5 M samples of trigger delay left of it; past one the
value is clamped and `:HORizontal:OFFSet` fails (stock's error `-224`), the limit kept. The offset is kept as a time: a
timebase change recomputes the columns (truncated, clamped), going back restores them. Stopped, it pans the stored
record at the timebase it was taken at: `1C`, `60`/`61` (the columns without data stay blank), then `11` = 1; this
needs a whole sample or more per column (100 ns and slower) and limits the centre to the record (+-8 div at 1 ms). At
5-50 ns, after a timebase change while stopped, and in roll the stored offset waits for Run. Rolling (100 ms/div and
slower: our `26` follows the timebase, stock's also needs Auto) the offset is ignored as stock: the query gives the
value last stored (50 columns on entering), keys and the menu do nothing, no trigger marker; the pre-roll offset
returns when the roll ends. *Not checked on the scope yet* (`re/horizontal-position.md`, "Checks on the scope");
nominal samples per column are used, as stock's own at 5 ns, 200 ns and 2 us read differently on the scope.

## Key events

`src/keyev.c` (hardware-free, `tests/test_keyev.c`). `keys.c` scans the matrix every 20 ms and reports the key down at
every scan, idle in between, so a release is seen; `keyev` turns that into events:

| Event | When | Used by |
|---|---|---|
| Press | the first scan that shows the key | every key: a tap acts here, at once (no wait to tell it from a hold) |
| Hold | a key other than an arrow down 1 s | F1-F4 and Play: one more action after the tap, which it takes back |
| Repeat | an arrow down 0.4 s, then every 80 ms | the arrows: the same step again, doubling every 4 repeats (1, 2, 4, 8, 16, then 25 = a division) |
| Release | the key not seen for 30 ms (one missed scan is not a release), or another key | nothing yet; ends hold and repeat |

The hold takes back what its tap changed (F1 and F2's channel change, F3's sweep step, F4's cursor line, Play's
Run/Stop) before doing its own work (`scope_keys.c` `sk_hold`). `:SYSTem:KEY <name>[,<ms>]` and `:KEY <n>[,<ms>]` press
a key through this path (`-200` while the last injected press is still down).

## Auto Setup

`src/autoset.c`, host-tested on a synthetic signal (`tests/test_autoset.c`). It runs the sweep in Auto first (a Normal
or Single sweep without a trigger measures nothing), then rounds of: wait for a fresh acquisition (the window's time
twice over, 0.3-2.5 s), read max, min and frequency of each channel that is on, pick V/div, pick the timebase, apply. Where no channel shows 3 counts, it first drops the channels that are on to 50 mV and then 10 mV/div, at the timebase the user had, and measures again after 1.8 s (a look at 1 ms/div still showed the old range's max and min after 300 ms; two extra rounds, at most one relay change per channel each); only then "no signal", restoring all. A channel the search found empty goes back to the range it started on once another shows a signal.
For each channel the V/div is the smallest step (10 mV-10 V at the BNC, named at the probe tip) that shows the
peak-peak in at most 6.4 of the 8 divisions and its largest excursion from 0 V in at most 3.8 of 4; a clipped reading
steps at least one range up. The timebase is the 1-2-5 step nearest to 2.5 periods in the 12 divisions of the larger
channel's frequency, kept if the current one is within 15 % as good. It starts with a survey at 100 ns and 2 us/div:
the first screen period seen there (`screenfreq.c`) fixes the frequency, since one counter value at 1 ms/div can be an
alias that looks consistent (a 40 MHz signal read 416 Hz); a later reading within 25 % refines it. With no frequency to measure (below 2 Hz, noise, a
DC level) it tries 1 ms, 100 us, 10 ms, 10 us, 100 ms, 1 us in turn, and puts the timebase back if none works. It ends
when a round changes nothing (usually the third), after 8 rounds or 15 s: the trigger goes to the larger channel
(peak-peak) at the middle of its signal (AC: 0 V), the trigger point to the centre. With no signal (under 5 counts, 0.2
div) all settings come back. Progress shows in the same box and bar as the power-off box. A step across 200 mV / 500 mV
pulses the attenuator relay (below), at most once per channel and round.

## Redraw cadence

The frame is redrawn only when what it shows changes (keys, menus, SCPI, the FPGA's state, the 2 Hz measurements),
checked every 20 ms and sent at most 10 times a second as a full frame. The log reports the first frame's draw and
`lcd_flush` times once (`ui: draw ... us, full-frame flush ... us`, DWT cycle counter); `status.flush_us` holds the
last flush time.

## Trigger coupling

Trigger coupling is stock's two-way choice (menu handler `08041C6C`, SCPI tokens `080464D4`): `2F` = 0 DC or 1 AC,
written with the trigger word after the levels; nothing else changes (no relay, no `AE`/`7F`). As in stock, each
channel keeps one level per coupling, so switching brings back that coupling's level (AC starts at 0 V), and the AC
level's thresholds leave out the channel position (`080212C0`, `08021454`; emulated: an AC level stayed put when the
position moved, the DC one moved with it). Checked on the loopback 2026-11-30 (1 kHz square, 0.5-1.5 V): DC triggers
at 1.0 V, not at 2.0 V; AC triggers at 0 V and 0.2 V, not at 1.0 V, so AC removes the signal's mean before the
comparator. Not checked: AC with a moved position. Stock's menu offers no HF/LF reject or noise reject.

## Meter

`src/meter.c` drives U15 on USART1 and the input-path lines; the frame protocol is measured in Tools-Bench
`hds25s/docs/protocol.md`. On first entry it switches U15 off and on (500 ms each), sends U15's start byte, waits up to
10 s for its acknowledgement and then selects the last function used (`meter_set_resume`, `settings.c` `apply`).
`src/meterfmt.c` decodes the frames: function, unit, divisor and range label per function and range, from stock's
parser `080194E8`, unit table `080465E4` and range tables `08047540`-`0804762C` (host-tested with the frames measured
in `protocol.md`). Stock's `:DMM:HOLD` only sets its own flag (`08035DC0`) and its relative byte (`02`) did nothing over
SCPI, so hold, relative and the statistics are kept in the MCU (stock's Trig key does send `02`, U15's own relative,
whose "on" bit is frame byte 7 bit 6 = `chip_flag`; we never send it). The log (`log_printf`) records every function change,
every byte sent to U15, and once a second the raw frame with its decoded value. Range commands wait until U15 is idle
(500 ms after the last byte), so a key pressed while it switches still counts.

**Frequency (`METER_FREQ`).** U15 command `05` toggles AC V between voltage and frequency (dbscrN's HDS2102S notes;
stock V8.8.0 never sends it and never reads the frame bit, `re/hds2102s-custom-firmware.md`). Checked on this unit
2026-11-30 with open leads: `05` gave `30 00 00 20 04 ..` frames (0.00 Hz) and a second `05` returned to AC V. The
frames keep function nibble 3 but carry byte 5 bit 2 (no DC or AC bit), and the k/M prefix bits as for ohms, so
`meterfmt_decode` gives them `METER_FREQ` and Hz, kHz or MHz; a session never mixes them with AC V. In `meter.c`
`settle()` is the only place that sends `05`: once per switch, to reach frequency from AC V or to leave it, and it
waits 3 s for the frames before giving up (`05` toggles, so no retry). F2 cycles AC V, AC mV, AC Hz; no range, auto or
manual in frequency. The screen's resume function maps frequency to AC V. Real readings with a signal (and the k and M
prefixes) are untested. `-DMETER_FREQ=OFF` compiles it out: `meter_select(METER_FREQ)` is then refused.

## Status block

Over SWD, or over USB with `:DEBug:STATus?` ([scpi.md](scpi.md#debug-commands)): the status block at `0x20000004`
(state, last `0x3E`/`0x3C` reads, CH1 max/min, settings, frames sent, screen readouts and their last wait for `0x3B` at
+0x6C-0x77, the last flush time in microseconds at +0x88, and at +0x8C the open menu: depth, editing (bit 7),
selected item's id from `menu_scope.h` in the high half) and, from `status.trace_addr`, the first 256 FPGA register
writes (the boot setup is 220) `scope.c` made, in order (`status.trace_count` of them, one word each: register in the
high half, value in the low half).

## Deep read and decode alignment

Stock has no decode and no deep-memory command over SCPI; its whole-record read serves only the CSV export
(`08023F00`). `src/deepread.c` does that read the same way: deep-read mode (`39` = 1, wait for `4E`), a window of the
whole record (`22` = 0, `1C` = 0, `1E` = 1, `20` = 8000, `25` = 1, `11` = 1 when stopped or waiting), `3A` = 1 and wait
for `3B`, then two discarded reads and 8000 reads of `4B`/`4C`, then `39` = 0, `4D` = 1. Running, a full setup resumes
the acquisition (as stock); stopped, the screen's window is written back (stock's stopped redraw, `0804132C(1)`).
Two-channel decodes stop a running acquisition for the two reads, so both come from one record, and restart it.
Measured on the loopback (Tools-Bench `hds25s/tools/deepcheck.py`, 2026-11-30):

- The first two reads after `3B` are not samples (0 and a stale value); every later read is the next sample. Stock
  discards two more before each block of 600, which drops 2 samples per block (its CSV export likely has these gaps);
  ours discards only at the start, and one sine fits the whole record (0.4 counts residual).
- 8000 samples per channel at the header's rate, CH2 on or off (frequency within 0.01 %, 125 MS/s at 2 us).
- The screen's readout column 0 is record sample `1C` + `22` + 7 x `1E` - 5, exact at every timebase from 200 ns to 50
  ms/div (`1E` 2-25; `:DEBug:WINDow?`). The FPGA draws readout column c at x = 12 + c. Faster, interpolated timebases
  are not checked.
- Roll mode (100-500 ms/div, stopped): the record is in time order, without a seam, and the window is as above.
- Running, the record is not the one drawn. The window arithmetic is right in both states: a sawtooth's falling step
  sits at the same column (243-245) in the display, the screen readout and the record, running or stopped, and a sine
  matches the record to a sample. What differs is the trigger edge. Every record has its trigger at column 150, but
  the test pattern (`Op` + 12 idle bits) has five rising edges, and the acquisition an FPGA read or a stop leaves
  picks any of them (record phase 60.0, 29.6, 16.6, 12.2 or 68.7 columns for the 2nd frame's start in ten reads),
  while the running display always shows the same one (29.6; after timebase changes, stops and runs alike). 60.0 -
  29.6 = 30.4 columns, the 600 samples seen. A read while running (and every `deep_hold`) restarts the acquisition,
  so no read gets the drawn record; stopped, display and record are the same (all flat-low trace columns of six cases
  found in the record). A signal with one trigger edge per repeat aligns both ways; for the rest only a frozen display
  can. Not done: a decode cycle that keeps the display frozen on its record and refreshes it (about 2 Hz).

## SCPI over USART0

The commands are in [scpi.md](scpi.md#over-ble-usart0); `src/uart_scpi.c` is hardware-free (`tests/test_uart_scpi.c`),
`src/uart_link.c` is the interrupt and the pins.

- *Line ring.* The RX interrupt feeds `line_rx.c` (the ring the loader's `update.c` used, now shared: 4 slots, 3 lines
  waiting, up to `SCPI_LINE_MAX` = 256 characters). The main loop runs one line at a time through `scpi_execute()`.
- *RAM and the record buffer.* 1.8 KB of static RAM (line ring 1,028 B, reply buffer 512 B, TX ring 256 B, state),
  against the 0.1 KB the old `LOG?` handler held: headroom above the stack reservation is about 5.9 KB. Replies that
  point into the record buffer (`deep_buffer()`) are sent from it, so one link owns it at a time: a USART0 line waits
  while a USB reply is going out, `usb_poll()` is not run while a USART0 reply is (a screenshot over BLE holds USB off
  for 20 s), and no screen is drawn, deep read or decode started (`modes.c` `decode_allowed`) meanwhile.
- *Pacing.* The TX interrupt drains a 256-byte ring (22 ms of line time) that the main loop fills; a streamed reply (the
  screenshot's 3,840-byte blocks) reads its next block when 192 bytes of the last are left, 52 ms before the ring would
  run dry against a 20 ms read, because the bridge light-sleeps after 30 ms without UART data and drops what arrives
  then. The main loop sleeps (`WFI`) at most 1 ms, and the USART interrupt wakes it (about 1,000 passes a second idle).
- *Flash stalls.* The settings write waits for a quiet moment (no USART0 line for 1 s, no reply going out); a
  loader-slot write only waits for no reply going out.
- *Screenshot over BLE.* Before the bridge fix, six tries lost the BLE link after 2 to 12 s even paced at 5 KB/s: the
  bridge read four low samples of its RX pin, 250 ms apart, as "scope off" and deep-slept, and a base64 stream is low
  about half the time. It now needs the line low for 1 ms (the fix went in with other bridge changes, so only the code
  and a simulation single it out).

## Decoder algorithm

`src/decode/` decodes the record, hardware-free (`tests/test_decode.c`): each channel is cut at mid-level (levels from
the extremes without the n/2000 outliers, hysteresis an eighth of the swing either side, at least 0.24 div of swing),
then UART (5-8 data bits, none/odd/even parity, 1-2 stop bits, idle high or inverted, baud set or detected from the
shortest pulses and snapped to a standard rate within 3 %), I2C (START, repeated START, STOP, address and R/W, ACK) or
SPI (mode 0-3, MSB or LSB first; no chip select, so words start after a clock gap of more than 2.5 periods). Minimum
samples: 4 per UART bit (set or detected), 4 per I2C or SPI clock period, with slow edges (40 % of a bit) and noise in
the tests; up to 200 frames per record.

For the screen, `decode_capture()` runs the chosen protocol and `decode_labels()` returns the last capture's frames in
the waveform's 300 columns (`src/decode_scpi.h`); `scope_ui.c` draws them as the strip above the soft keys.

## Settings storage

`src/settings.c` collects the modules' state into a 48-byte record. At boot, after `scope_init`, `gen_init` and
`usb_start`, the modules' state is taken as the defaults; then the stored record, if valid, is applied through the same
setters the keys, menus and SCPI use, only where it differs (CH2 before its range and the trigger source, the source
and coupling before the level), and the meter's function is set before `modes_init` enters a screen. The horizontal
position (as columns at the saved timebase, so the time is exact) and the trigger coupling each took spare bytes of the
record (0 in older records), so the record version stayed 1.

Storage: the two 2 KB pages at `0x0807B800`-`0x0807C7FF`, just below the loader's commit page (`src/layout.h`
`SETTINGS_BASE`), as an append-only log (`src/settings_log.c`, hardware-free): each record is magic, sequence, version,
length, the 48-byte payload and a CRC-32; the valid record with the highest sequence wins. When a page is full or
damaged, the new record goes to the other page (erased first unless blank), then the old page is erased, so a power cut
at any step leaves the previous settings readable (`tests/test_settings_log.c` cuts the power at every half-word and in
the middle of every erase). A record of another version, or one whose values fail the range checks, gives the defaults.
Pages hold 32 records, so a page erase comes about every 32 saves.

Writing is lazy: the settings are compared every 250 ms, and written once nothing has changed for 3 s, no key is down,
no USB reply is going out, no command line has come over USB or USART0 for 1 s, and the power box is not up. An append
takes a few milliseconds; a page erase stalls the CPU (one flash bank) for 45 ms typically, 800 ms at most, during
which interrupts wait (USB is NAKed by the hardware, a meter frame or two may be lost). Every way off (power key, auto
off, low battery) writes a pending change first. The log shows each write and its time (`settings: saved, appended, ...
us`). The flash ranges each image may write are in `src/flash_policy.c` ([loader-and-updates.md](loader-and-updates.md)).

## UI toolkit

`src/ui/`: drawing, fonts, widgets and menus on the same 4-bpp frame `lcd_flush()` sends, all hardware-free and
host-tested. The layout and workflow follow [OpenOSC](https://github.com/bve/OpenOSC)'s closely (20-px status bar with
a RUN/STOP pill, four soft-key cards of 76 px over F1-F4, menu rows with the name left and the value right, the field
being edited shown in place); the code is our own.

| File | Contents |
|---|---|
| `gfx.c` | Pixels, lines (fast horizontal and vertical paths), rectangles, fills, a clip rectangle, text, the palette, dirty-row tracking for a later partial flush |
| `fonts.c` | Generated by `tools/ui_fonts.py`: `font_small` (6x10) and `font_medium` (7x13 bold) from X11 misc-fixed (public domain, [xorg/font/misc-misc](https://gitlab.freedesktop.org/xorg/font/misc-misc)), plus µ, Ω, °, ±, arrows, triangles and our trigger-edge glyphs; `font_large`, our own 36x64 seven-segment digits for the meter (a narrower minus, so `-199.99 mV` fits) |
| `widgets.c` | Status bar, soft keys (cards or one line), channel readouts, measurement panel, meter reading, bar graph and trend graph, message box, toast, the progress bar and box (power-off, Auto Setup, loader), fixed-point number editor |
| `scope_screen.c` | The scope's whole screen from a plain view struct the application fills (the last drawn view is kept as a 64-bit hash, `gfx_view_hash`, so it redraws only on change) |
| `meter_screen.c` | The meter's whole screen the same way; unit glyphs and the bar graph's share of the range |
| `gen_screen.c`, `loader_screen.c` | The generator screen and the loader's screen, the same way |
| `menu.c`, `menu_scope.c` | Menu engine over static tables; Settings (channels, trigger, timebase, acquire, measure, decode, display, generator, system) and the Analyze menu. A page may name rows for F1-F3 to jump to (Settings, Analyze). Values stay in the application, read and written through callbacks by id |

**Screen.** The FPGA draws the graticule at x 10-311, y 19-220, so the status bar takes rows 0-18 and the scope
readouts rows 221-239. Menus and card keys (30 px) are drawn over the waveform area: any non-zero pixel is opaque
there. Pixel value 0 leaves the FPGA layer visible.

**Palette** (`gfx_palette`, regs `C0`-`CC` for values 3-15; 0 transparent, 1 white, 2 black are fixed). The FPGA colours
its own layer from the same registers: screenshots of the scope screen show the CH1 trace in `C2` (`FF20`) and the grid
in `C7` (`4A69`) and `CD` (`9CD3`), exact stock values, and `CD` cannot even be reached from a pixel. So `C2`, `C7`
and `CD` keep stock's colours, and `C3` too (stock's CH2 colour; the CH2 trace is *likely* drawn in it, not yet
seen). Every screen loads this palette.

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
