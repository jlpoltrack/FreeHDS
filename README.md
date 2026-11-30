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
OSC|DMM|AG` picks one (stock's names; `:MODe?` replies with them). It boots into the scope (`BOOT_MODE` in
`src/main.c`; stock boots into its saved mode). Each switch leaves one screen, then enters the next. What stock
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
Symmetry (ramp), Output; card keys. Changes apply as they are made, through `gen.c` (the same setters as the
scope's Generator menu and SCPI). Changing the shape leaves the output as it is (`gen_load`), unlike `:FUNCtion`,
which switches it on as stock.

| Key (generator) | Does |
|---|---|
| Up, Down | Select a row |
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
2 us/div and faster run at 250 MS/s (`14` = 2) with one channel, 125 MS/s with two. From 100 ms the roll flag
(`26`) is set and `1C` = `7CF`, as stock's emulated sweep shows; the screen readout is unchanged there (stock
reads the roll position `3F`, not modelled). The trigger delay (`22`-`24`) comes from the record per timebase
(`cal.c`); stock's values on this unit are the fallback. Only 5 us, 20 us and 1 ms matched stock on the scope
(footer `EMU` on the others). On the scope, stock's window registers at 5 ns, 200 ns and 2 us differed from the
emulator in ways no screen could use (`1E` = `7FFFFFFF` at 5 ns); we use the emulator's.

**Screen** (UI toolkit, `src/scope_ui.c` filling `src/ui/scope_screen.c`; preview: `build-host/ui-preview/scope*.png`):

- Status bar: RUN/STOP pill, the trigger state from the FPGA (`AUTO`, `TRIG`, `WAIT` for stock's READy in Normal
  or Single, `STOP`), `H` and the timebase, `T` with the source channel, edge and level, the sample rate of the
  running acquisition, `USB` once the host has configured the device, `GEN` while the generator is on, and the
  battery (`?`: no battery reading yet).
- Left margin: a numbered marker per channel at its 0 V level; right margin: the trigger level (`T`, in the
  source's colour); top edge of the grid: the trigger point (at the centre: stock's horizontal offset 0,
  *likely* the centre).
- Measurement panel (top right, toggled in Display > Readouts): the Measure menu's items for one channel, from
  the FPGA's registers through `oscfmt_measure_value` (the numbers the SCPI replies carry), refreshed at 2 Hz;
  `----` when the FPGA has none, `>`/`<` when clipped at the screen's edge. Default: Freq, Pk-pk, Max, Min of CH1.
- Footer: CH1 and CH2 readouts (V/div, coupling, probe; `OFF`), the trigger sweep, `EMU` when the timebase's
  values come from the emulator only, `CAL` when the calibration record looked wrong.
- Soft keys, one line over the grid's lowest rows: F1 `CH1` (V/div), F2 `CH2` (V/div or OFF), F3 `Trig` (sweep),
  F4 `Gen` (ON/OFF). An open menu replaces them with its card keys (over the footer).
- A toast confirms direct-key changes for 1.5 s; System > About shows a message box until any key.

The frame is redrawn only when what it shows changes (keys, menus, SCPI, the FPGA's state, the 2 Hz
measurements), checked every 20 ms and sent at most 10 times a second as a full frame. The log reports the
first frame's draw and `lcd_flush` times once (`ui: draw ... us, full-frame flush ... us`, DWT cycle counter);
`status.flush_us` holds the last flush time.

| Key (no menu open) | Does |
|---|---|
| F1, F2 | Channel 1 / Channel 2 menu |
| F3 | Trigger menu |
| F4 | Generator menu |
| Measure | Measure menu (panel items, source) |
| System | The whole menu (all pages) |
| Play/Pause | Run / stop |
| Auto | Generator output on / off (1 kHz sine at first) |
| CH1/2 | CH2 on / off |
| HOR | Next timebase, stock's 35 from 5 ns to 1000 s per division (wrapping); while stopped it applies at Run |
| Trig | Trigger edge rise / fall |
| Up, Down | Trigger level up / down by 0.2 div of the source channel |
| Left, Right | CH1 V/div down / up: 500 mV-10 V (lower ranges need the attenuator relay: not yet) |
| Back | Dismiss the toast |
| Mode | Next screen (the meter) |
| Save | Nothing yet |
| Power, held 2 s | Off |

While a menu is open, its keys apply (UI toolkit, "Keys in menus": Up/Down select, Right/F1 enter or step,
Left/F2 step back, Back/F4 leave). Play/Pause, Auto, CH1/2, HOR and Trig keep their direct meaning there, and
Measure and System switch to their menu. Menu changes go straight to `scope.c` and `gen.c`, the same setters the
SCPI commands use, and a change over SCPI redraws the screen and any open menu.

| Menu | Live | Shown, not yet settable (muted) |
|---|---|---|
| Channel 1, 2 | V/div (500 mV-10 V; from CH2's boot 100 mV any step goes to 500 mV), CH2 Display | CH1 Display (always on), Coupling (DC), Probe (1X), Position, Invert, BW limit |
| Timebase | Scale (5 ns-1000 s) | Position, Mode (roll comes on by itself from 100 ms, as stock) |
| Trigger | Edge, Level (whole counts, within +-4 div), Sweep, Source (with CH2 on) | Coupling (DC), Noise reject |
| Acquire | - | Mode (Sample), Averages, Depth (8K) |
| Measure | Source (with CH2 on), Frequency, Period, Peak-peak, Maximum, Minimum, Mean, RMS, Rise time, Fall time | Span, Counter, Duty |
| Generator | Output, Frequency (1 Hz-10 MHz), Amplitude (10 mV-5 Vpp), Offset (+-2.5 V; amplitude and offset stay at 1 Vpp, 0 V with a fallback record) | Shape (Sine) |
| Display | Readouts (measurement panel) | Persistence, Grid, Cursors |
| System | Brightness (1-10, stock's backlight formula), About | Dim after, Auto off, Power key hold (2.0 s), Key beep, Restore defaults |

Over USB (`1209:0002`, product string `OpenScopemeter HDS25S`) it answers stock's SCPI names and reply formats,
so Tools-Bench's `hds.py status` and `hds.py capture` work unchanged (`src/osc_scpi.c`):

| Command | Reply / effect |
|---|---|
| `*IDN?` | `OpenScopemeter,HDS25S,<serial>,0.3` |
| `:DATa:WAVe:SCReen:HEAD?` | 4-byte LE length + stock's JSON (keys, order, units as stock); `TIMEBASE` is the one the data was taken at |
| `:DATa:WAVe:SCReen:CH1?`, `CH2?` (bare form: CH1) | 4-byte LE length + 600 signed 8-bit values: stock's readout (`0x3A`, `0x3B` up to 300 ms, `0x4B`/`0x4C`, `0x4D`); `error` if the FPGA isn't ready |
| `:HORizontal:SCALe <t>`, `?` | Stock's 35 steps, 5 ns-1000 s, by name or number (`5.0ns`, `200us`, `1.0ms`, `1e-3`, `1000s`); `?` as stock: `1e-03` |
| `:CH1:SCALe <V>`, `:CHn:SCALe?` | 500 mV-10 V on CH1; `?` as stock: `1e+00` |
| `:CHn:OFFSet?`, `DISPlay?`, `COUPling?`, `PROBe?`; `:HORizontal:OFFSet?` | Fixed in image 3: `0.00`/`-2.00` (divisions), `ON`/`OFF`, `DC`, `1X`; `0.00` |
| `:ACQuire:MODe?`, `DEPMem?` | `SAMPle`, `8K` |
| `:TRIGger:STATus?` | `AUTo`, `TRIG` or `STOP` |
| `:TRIGger[:SINGle]:EDGe?`, `...:EDGe:LEVel?`, `:TRIGger:SOURce?`, `SWEep?`, `COUPling?` | `RISe`, `480mV`, `CH1`, `AUTo`, `DC` |
| `:MEASurement:CHn:<item>?` | All 12 items from the FPGA's measurement registers, stock's formats; `  ?` invalid, `OFF` channel off |
| `:RUNNing RUN\|STOP`, `?`; `:CHANnel ON\|OFF`, `?` | Run/stop; generator output on/off |
| `:FUNCtion SINe\|SQUare\|RAMP\|PULSe`, `?` | Generator shape (turns the output on, as stock) |
| `:FUNCtion:FREQuency`, `:AMPLitude`, `:OFFSet`, `:SYMMetry` (ramp), `:DTYCycle` (pulse) | Stock's names and `%e` replies; amplitude and offset from the unit's calibration record |
| `:FUNCtion:UART <baud>,"<text>"` | Ours: 8N1 frames of the text (1-64 bytes) plus 12 idle bits, a test source for serial decode |

A fixed setting accepts only its current value when set; anything else is refused (`:SYSTem:ERRor?` gives
`-224`) and changes nothing, where stock silently ignores what it can't do.

Over SWD: the status block at `0x20000004` (state, last `0x3E`/`0x3C` reads, CH1 max/min, settings, frames sent,
screen readouts and their last wait for `0x3B` at +0x6C-0x77, the last flush time in microseconds at +0x88, and
at +0x8C the open menu: depth, editing (bit 7), selected item's id from `menu_scope.h` in the high half)
and, from `status.trace_addr`, the first 512 FPGA register writes `scope.c` made, in order
(`status.trace_count` of them, one word each: register in the high half, value in the low half).

### Serial decode (ours, not in stock)

Stock has no decode and no deep-memory command over SCPI; its whole-record read serves only the CSV export
(`08023F00`). `src/deepread.c` does that read the same way: deep-read mode (`39` = 1, wait for `4E`), a window of
the whole record (`22` = 0, `1C` = 0, `1E` = 1, `20` = 8000, `25` = 1, `11` = 1 when stopped or waiting), `3A` = 1
and wait for `3B`, then blocks of at most 600 reads of `4B`/`4C`, each after two discarded reads, then `39` = 0,
`4D` = 1. Running, a full setup resumes the acquisition (as stock); stopped, the screen's window is written back
(stock's stopped redraw, `0804132C(1)`). Two-channel decodes stop a running acquisition for the two reads, so
both come from one record, and restart it. *Not yet checked on the scope:* whether the discarded reads drop
samples (`:DATa:WAVe:DEPMem:BLOCk 8000` against 600 tells), whether a record is 8000 samples per channel with
CH2 on, where the screen's window sits in the record (`1C` plus the `22` shift is assumed), and the record's
order in roll mode (100 ms/div and slower).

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
| `:DATa:WAVe:DEPMem:BLOCk <n>`, `?` | Reads per block, 1-8000 (stock: 600); for the hardware check above |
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

At power-on it switches U15 off and on (500 ms each), sends U15's start byte, waits up to 10 s for its
acknowledgement and then selects **DC volts**.

**Screen** (UI toolkit and palette as image 3: `src/meter_ui.c` filling `src/ui/meter_screen.c`; preview:
`build-host/ui-preview/meter*.png`): status bar with the function, `AUTO` or `MANUAL`, `HOLD` and `REL` tags,
the link state (`LINK`, `STARTING`, `STALLED`, `NO LINK` after 2 s without a frame), `USB` and the battery; the
function's name with stock's range label (`20V`, `2kΩ`, `20nF`); the reading (`OL` over range) in 64-px
seven-segment digits with its unit; the relative reference, `SWITCHING`/`FAILED`/`MISMATCH`, and `N bad frames`
in red once U15 has sent any; a thin bar graph of the reading against the range; Min, Max, Avg and the count on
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
three; relative and Back restart the statistics. OL readings are left out of them.

| Key | Does |
|---|---|
| F1 | DC V; again: DC mV. In current mode: leaves it for DC V |
| F2 | AC V; again: AC mV. In current mode: leaves it for AC V |
| F3 | Resistance, then continuity, then diode. In current mode: leaves it |
| F4 | Capacitance. In current mode: leaves it |
| HOR twice within 3 s | Current, DC 10 A (an orange band after the first press asks for the second) |
| HOR, in current mode | Next current function: DC A, AC A, DC mA, AC mA, then DC A again. A red `CURRENT` band shows while in any of them |
| Measure | Range step (U15 command 0x03: manual, then the next range, as Owon's key does) |
| Auto | Autorange (U15 command 0x06) |
| Play/Pause | Hold on/off (the trend freezes too) |
| Trig | Relative on/off (to the reading shown) |
| Back | Clear min/max/average and the trend |
| System | Debug line on/off: frame and bad-frame counts, the last raw frame |
| Power, held 2 s | Off |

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

Current is never selected by itself: not at boot, not as a default, only by the double HOR press or an explicit
SCPI command (owner, 2026-11-29). The log
(`log_printf`) records every function change, every byte sent to U15, and once a second the raw frame with
its decoded value.

### UI toolkit (`src/ui/`, the screens of images 2 and 3)

Drawing, fonts, widgets and menus on the same 4-bpp frame `lcd_flush()` sends, all
hardware-free and host-tested. The layout and workflow follow [OpenOSC](https://github.com/bve/OpenOSC)'s
closely (20-px status bar with a RUN/STOP pill, four soft-key cards of 76 px over F1-F4, menu rows with the name
left and the value right, the field being edited shown in place); the code is our own.

| File | Contents |
|---|---|
| `gfx.c` | Pixels, lines (fast horizontal and vertical paths), rectangles, fills, a clip rectangle, text, the palette, dirty-row tracking for a later partial flush |
| `fonts.c` | Generated by `tools/ui_fonts.py`: `font_small` (6x10) and `font_medium` (7x13 bold) from X11 misc-fixed (public domain, [xorg/font/misc-misc](https://gitlab.freedesktop.org/xorg/font/misc-misc)), plus µ, Ω, °, ±, arrows, triangles and our trigger-edge glyphs; `font_large`, our own 36x64 seven-segment digits for the meter (a narrower minus, so `-199.99 mV` fits) |
| `widgets.c` | Status bar, soft keys (cards or one line), channel readouts, measurement panel, meter reading, bar graph and trend graph, message box, toast, fixed-point number editor |
| `scope_screen.c` | Image 3's whole screen from a plain view struct the application fills (two views compare with `memcmp`, so it redraws only on change) |
| `meter_screen.c` | Image 2's whole screen the same way; unit glyphs and the bar graph's share of the range |
| `menu.c`, `menu_scope.c` | Menu engine over static tables; the scope's settings tree (channels, timebase, trigger, acquire, measure, generator, display, system). Values stay in the application, read and written through callbacks by id |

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
    cmake --build build        # build/app.bin, linked at 0x0800C800
    cmake -S . -B build-meter -DBOOT_MODE=MODE_METER && cmake --build build-meter   # boots into the meter

## Usage

Development images are written over SWD with Tools-Bench's `hds25s/tools/mcuflash.py write-app build/app.bin`,
which only touches the application area. The same tool restores the stock application from the unit's own
backup. There is no user install path yet.

Debug log: `log_printf()` (`src/log.c`) keeps lines in a 2 KiB buffer and sends them on USART0 (the internal
3-pin header, 115200 8N1) only when asked with `LOG?`, because the ESP32-C3 BLE bridge on that header sleeps
between commands. From Tools-Bench `hds25s/`, `python tools/blelog.py` polls it over BLE, prints each line with
the time and saves it to `out/blelog/`. Reply format: the buffered lines (`<uptime ms> <text>\r\n`), then
`LOG END <bytes> <dropped lines>\r\n`; `*IDN?` answers `OpenScopemeter,HDS25S,0,bring-up`.

## License

GPL-3.0 ([LICENSE](LICENSE)). The only third-party code is ARM's CMSIS Core headers (Apache-2.0, fetched at
build time, not in this repository). The UI's small and medium fonts are converted from the X11 misc-fixed fonts
(public domain). The UI layout follows OpenOSC (GPL-3.0); no OpenOSC code is copied.
