# SCPI reference

Commands the main image answers over USB (`1209:0002`, product string `OpenScopemeter HDS25S`) and over USART0, the
BLE bridge's link. The scope and meter commands use stock's names and reply formats, so Tools-Bench `hds.py` works
unchanged; the decode, deep-memory and debug commands are ours. End every command with `\n`. The loader's commands and
`:SYSTem:LOADer...` are in [loader-and-updates.md](loader-and-updates.md). Tools-Bench `hds25s/tools/` (`hds.py`,
`oscm.py`) are the clients.

`:SAVe:SHOT:*` lists and fetches the screenshots of the Save key ([below](#screenshots-in-flash)).

How this set compares with OpenOSC's (every command, what the hardware allows, what to add): [openosc-scpi-compare.md](openosc-scpi-compare.md).

Three interfaces carry the same parser over USB since 2026-11-30: the vendor interface 0 (`hds25s.py`), a CDC serial port (any
terminal or serial app; `ls /dev/cu.usbmodem*`) and USART0 (BLE). A reply goes back on the link its line came from.
[OpenOSC's desktop commands](#openoscs-desktop-commands) (zoyi_gui's) are in OpenOSC's names and reply forms on all of them.

A fixed setting accepts only its current value when set; anything else is refused (`:SYSTem:ERRor?` gives `-224`) and
changes nothing, where stock silently ignores what it cannot do.

## Scope and generator

`src/osc_scpi.c`:

| Command | Reply / effect |
|---|---|
| `*IDN?` | `OpenScopemeter,HDS25S,<serial>,0.6` (the firmware version; the loader's `*IDN?` ends in `loader V<version> slot <A\|B>`) |
| `:DATa:WAVe:SCReen:HEAD?` | 4-byte LE length + stock's JSON (keys, order, units as stock); `TIMEBASE` is the one the data was taken at |
| `:DATa:WAVe:SCReen:CH1?`, `CH2?` (bare form: CH1) | 4-byte LE length + 600 signed 8-bit values as 300 (max, min) pairs: stock's readout (`0x3A`, `0x3B` up to 300 ms, `0x4B`/`0x4C`, `0x4D`); at 100 ns/div and faster the FPGA gives one value per column and each is sent twice; `error` if the FPGA isn't ready |
| `:HORizontal:SCALe <t>`, `?` | Stock's 35 steps, 5 ns-1000 s, by name or number (`5.0ns`, `200us`, `1.0ms`, `1e-3`, `1000s`); `?` as stock: `1e-03` |
| `:CHn:SCALe <V>`, `?` | 10 mV-10 V at the BNC in 1-2-5 steps, both channels; both at the probe tip, as stock's query (`5e+00` at 500 mV, 10X; stock's set side with a probe isn't recorded). A set across 200 mV / 500 mV waits 0.1 s for the attenuator relay |
| `:CHn:PROBe 1X\|10X\|100X\|1000X`, `?` | The probe factor (software only); the header's `PROBE` follows (`1000X` from 2026-11-30, which a host's parser of `PROBE` must accept), its `SCALE` stays at the BNC (`hds25s.py` multiplies them). `:CHn:SCALe?` and the trigger level are at the tip: 10 V/div at 1000X is `1e+04`, the level text `40000V` at 4 div (volts, never kV; levels to 50 kV) |
| `:CHn:OFFSet <div>`, `?` | Position in divisions, +-4, 0.04 steps (`0.00`, `-2.00`); refused (`-200`) while stopped |
| `:HORizontal:OFFSet <div>`, `?` | Horizontal position in divisions, whole columns of 0.04 (the value x 25 cut toward zero: `0.05` sets `0.04`); `?` as `%.2f` (`1.00`); clamped at the limits with `-224` (stock's error, the limit is kept); the header's `HOFFSET` is the columns (25 = 1 div). Behaviour: [user guide](user-guide.md#scope-screen) |
| `:CHn:DISPlay?`, `COUPling?` | `ON`/`OFF`, fixed `DC` |
| `:ACQuire:MODe?`, `DEPMem?` | `SAMPle`, `8K` |
| `:TRIGger:STATus?` | `AUTo`, `TRIG` or `STOP` |
| `:TRIGger[:SINGle]:EDGe?`, `...:EDGe:LEVel?`, `:TRIGger:SOURce?`, `SWEep?` | `RISe`, `480mV` (at the probe tip, also in the header; stock's text, three significant digits: `0.00mV`, `2.80mV`, `20.0mV`, `480mV`, `1.40V`, `12.0V`), `CH1`, `AUTo` |
| `:TRIGger:COUPling DC\|AC`, `?` | Trigger coupling, as the menu (also the header's `Coupling`); stock has no `:TRIGger:SINGle:COUPling` |
| `:MEASurement:CHn:<item>?` | All 12 items from the FPGA's measurement registers, stock's formats, voltages at the probe tip; `  ?` invalid, `OFF` channel off; a frequency or period the screen marks `~` (uncertain) is still a plain number here |
| `:RUNNing RUN\|STOP`, `?`; `:CHANnel ON\|OFF`, `?` | Run/stop; generator output on/off |
| `:FUNCtion SINe\|SQUare\|RAMP\|PULSe`, `?` | Generator shape (turns the output on, as stock) |
| `:FUNCtion:FREQuency`, `:AMPLitude`, `:OFFSet`, `:SYMMetry` (ramp), `:DTYCycle` (pulse) | Stock's names and `%e` replies; frequency up to 25 MHz for the sine (stock 10), 5 MHz square and pulse, 1 MHz ramp; a shape change lowers it to the shape's limit; amplitude and offset from the unit's calibration record |
| `:FUNCtion:UART <baud>,"<text>"` | Ours: 8N1 frames of the text (1-64 bytes) plus 12 idle bits, a test source for serial decode |
| `:MODe OSC\|DMM\|AG`, `?` | Switch screen (scope, meter, generator), as stock |

## OpenOSC's desktop commands

`src/zoyi_scpi.c`, `src/wav_calc.c` (`tests/test_zoyi_scpi.c`): what [zoyi_gui](https://github.com/fletto2/zoyi_gui) (MIT) sends to a
ZOYI ZT703S/ZT706S running OpenOSC, in OpenOSC's names and replies (behaviour from its `docs/SCPI_DESKTOP.md` and SCPI wiki page;
code ours). They are registered ahead of the Owon-form commands: **where a header is the same, this form wins**. zoyi_gui lists only
ZOYI's own USB IDs (`0483:572A`) in its port menu: with this firmware use **... > Show all serial ports**.

| zoyi_gui sends | Here |
|---|---|
| `*IDN?`, `*CLS`, `SYST:ERR?` | ours as before (`OpenScopemeter,HDS25S,...`); the app only shows the identity |
| `*ESE <n>`, `*ESE?`, `*ESR?`, `*STB?` | implemented (the app's resync token; the registers read 0) |
| `SYST:CAP?` | `MODEL=HDS25S,FW=<version>,DATA=WAVE` |
| `SYST:MODE?`, `SYST:MODE SCOP\|DMM\|GEN` | mapped onto `:MODe` (the screens) |
| `SYST:PAR?`, `SYST:REM?`, `SYST:VERS?` | `0`, `0`, `1999.0`; `ON` for the first two is refused (`-221`) |
| `RUN`, `STOP`, `SING`, `AUT` | mapped: run state, sweep Single (starts it), the AUTO key |
| `TFOR` | refused `-241`: no force bit is known |
| `TRIG:STAT?` | `STOP`, `AUTO`, `TD` (triggered), `WAIT` |
| `TRIG:SWE`, `TRIG:EDGE:SOUR\|SLOP\|LEV`, `TRIG:POS` | `AUTO\|NORM\|SING`, `CHAN1\|CHAN2`, `POS\|NEG`, volts at the tip, percent (50 - h/3) |
| `TRIG:EDGE:NREJ` | reads `0`; `1` refused `-241` (stock has no noise reject) |
| `TIM:SCAL`, `TIM:OFFS` | the nearest of our 35 steps; seconds = columns x s/div / 30 |
| `CHAN<n>:DISP\|SCAL\|OFFS\|PROB\|COUP` | on `1\|0`; V/div at the tip (nearest range); volts of the trace's rise (position / 25 x V/div); 1, 10, 100, 1000; `DC` only (`AC` `-241`) |
| `ACQ:SRAT?`, `ACQ:MDEP?`, `ACQ:ROLL` | the record's rate, 8000; roll reads `0` and `1` is refused (our roll is automatic from 100 ms/div and its record order is not known) |
| `WAV:SOUR\|MODE\|FORM\|STAR\|STOP\|POIN\|POIN:MODE` | the session, as OpenOSC: `RAW` and `BYTE` only; windows 1-8000; `POIN` 0 or 100-8000 |
| `WAV:SNAP`, `WAV:SEQ?` | the sequence counts a new record when the scope runs, holds when stopped |
| `WAV:PRE?`, `WAV:DATA?` | ten-field preamble (the whole record with `POIN 0`, else the window); one channel as `#<d><n>` + bytes + LF |
| `WAV:FRAM?`, `WAV:ENV? [n]` | one `#9` block: `seq,channels`, a `CHANn,0,type,points,1,xinc,xorig,0,yinc,yorg,128` line each, then the bytes (type 1: min, max pairs). The second channel is read behind the first (one record buffer), the acquisition stopped meanwhile and restarted. `ENV?` 100-4000 buckets |
| `WAV:MEAS? [SCR\|REC]` | 17 fields (15 readouts, clip, `EDGE\|NONE`) from the record window by a plain algorithm of ours (mid-level crossings with hysteresis, means of the halves for top and bottom); counter and reserved fields `NAN` |
| `SYST:STAL?`, `BOOT?`, `PERF?`, `MEM?`, `CLOC:MODE?`, `WAV:SPEC?`, `BODE:STAT?`, `MEAS:FCNT?`, `MEAS:FCNT:QUAL?` | unsupported on purpose: `NAN` and `-113`, so the app hides what depends on them |
| `DISP:DATA?` (Ctrl+P) | **not built**: the app decodes a BMP with `QImage::fromData(data, "BMP")`, which rejects a PNG (checked with Qt 5.15: null image); a 4-bit BMP would be 38,518 bytes, the one duplicate of `:DEBug:SCReen?` that is needed |
| `CONF:*`, `FUNC?`, `FUNC2`, `AUTO`, `RANG`, `MEAS?`, `READ?`, `SYST:DMM:*`, `SOUR:*`, `OUTP*` | not built (the meter and generator pages of the app): unknown header, reply `error` |

Samples: our record is signed counts, 25 to a division; the app takes 80/3 codes a division from `yinc` (V/div = `yinc` x 80/3), so
each count goes out as `round(count x 16/15) + 128`, `yinc` = V/div x 3/80, `yorg` = position x 16/15, `yref` 128: a byte is
`(byte - yorg - yref) x yinc` volts, within half a code. The time axis is `xinc` = 1/rate, `xorig` = -(record sample of the trigger) x
`xinc` with the trigger at sample `len/2 - 1 - h x step` (*likely*: from the horizontal-position analysis, not checked on the scope).
A read stops a running acquisition and restarts it ([internals.md](internals.md#deep-read-and-decode-alignment)), so a
running scope gives each query a fresh record and every frame costs a restart.

What cannot work: records of 512K or 64K points (ours are 8000 or 4000), roll (read as off), peak decimation only from the
8000-sample record in buckets of two or more samples, a force trigger, noise reject, AC coupling, the counter and quality readouts,
the meter and generator pages, FFT and Bode, and the BLE link's two-channel frames over 7.8 KB (the unsent rest of a 192-byte refill
would not fit; zeros stand in).

## Meter

`src/meter_scpi.c`. Range commands wait until the meter chip (U15) is idle (500 ms after the last byte).

| Command | Reply / effect |
|---|---|
| `:DMM:CONFigure RESistance\|DIODe\|CONTinuity\|CAPacitance\|TEMPerature` (also bare `:DMM`) | Switch; `?` gives the name, `error` in volts or current. `TEMPerature` is ours: the thermocouple mode (below) |
| `:DMM:CONFigure:VOLTage DC\|AC`, `?` | Volts (keeps mV); `?` `DC`/`AC`, `error` elsewhere |
| `:DMM:CONFigure:CURRent DC\|AC`, `?` | Enters current from any function (10 A; keeps A/mA once in current); `?` `DC`/`AC` |
| `:DMM:RANGE ON` | Range step (`03`) |
| `:DMM:RANGE mV\|V`, `mA\|A` | 200 mV / volts; 200 mA / 10 A, from any function (as stock) |
| `:DMM:RANGE 200mV\|2V\|20V\|200V\|1000V\|750V(AC)`, `200Ω`...`100MΩ` (or `OHM`) | Switches to volts or ohms if needed, `06`, then `03` until the frames show that range in manual |
| `:DMM:RANGE?` = `:DMM:AUTO?` | Stock's labels, `Ω` in UTF-8, `" "` in diode and continuity |
| `:DMM:AUTO ON\|OFF` | `06`; OFF: `03` if in autorange (manual at the present range) |
| `:DMM:MEAS?` | `%.4e` in V, A, Ω, F (mV in volts); frozen by hold, offset by relative |
| `:DMM:HOLD ON\|OFF`, `?`; `:DMM:REL ON\|OFF`, `?` | MCU-side; `ON`/`OFF` |
| `:DMM:HOLD:AUTO ON\|OFF`, `?` | Ours: auto hold (user guide, Meter); ON ends a manual hold. `:DMM:HOLD?` still answers only for the manual hold; `:DMM:MEAS?` and `:DMM:STATistics?` follow what is held |
| `:DMM:TREND:SPAN 10\|60\|600\|3600`, `?` | Ours: the trend graph's span in seconds (the screen's Up/Down); kept over power-off; `-224` for other values |
| `:DMM:STATistics?`, `:DMM:STATistics:CLEar` | Ours: `<min>,<max>,<avg>,<count>`; `9.91e+37` when empty |
| `:DMM:TEMPerature:TYPE K\|J\|T\|E`, `?` | Ours: the thermocouple type (default K); ends the statistics and relative |
| `:DMM:TEMPerature:RESolution NORMal\|HIGH`, `?` | Ours: 0.1 degC from every frame, or 0.01 degC from a smoothed reading (below) |
| `:DMM:TEMPerature:UNIT C\|F`, `?` | Ours: the unit of the readings, statistics, `:DMM:MEAS?` and the two junction commands below (default C); ends the statistics and relative |
| `:DMM:TEMPerature:CJ:SOURce MCU\|FIXed`, `?` | Ours: the cold junction from the MCU's sensor (default) or a fixed value |
| `:DMM:TEMPerature:CJ:FIXed <value>`, `?` | Ours: the fixed cold junction in the unit chosen, -50 to 100 degC (-58 to 212 degF) in 0.1 degC steps (default 25 degC = 77 degF); `-224` outside |
| `:DMM:TEMPerature:CJ?` | Ours: the cold junction the readings use now, `%.4e` in the unit chosen (in high resolution the one latched at its start); `-200` with no sensor reading |

**Thermocouple mode** (`TEMPerature`, ours; [user guide](user-guide.md#thermocouple-mode-c), [internals.md](internals.md#thermocouple-mode)).
U15 stays in DC mV on its one 200 mV range and sends nothing new. `:DMM:MEAS?` replies degC or degF as chosen (`%.4e`, relative and hold
apply; a relative delta is in the unit, x1.8 for degF), `9.9e+37` when U15 reads OL (over range; an open thermocouple is not detected, it reads about 0.1 mV) or the voltage is
beyond the type's range; the value changes once a second in the normal view (mean of U15's last two conversions);
`:DMM:RANGE?` still replies `200mV`; the stepping commands (`:DMM:RANGE ON`, `:DMM:AUTO ON|OFF`) are refused with `-224`
and `-200` because the range is held, while a range label (`:DMM:RANGE 2V`) leaves the mode for that function, as from
any other. `:DMM:CONFigure:VOLTage?` replies `error`. The setting commands are kept over power-off.

Where it differs from stock, on purpose: `:DMM:RANGE <label>` checks the frames instead of counting `03`s from
autorange (stock assumes autorange sits at the lowest range); `:DMM:RANGE?` reads the newest frame (stock's lags by
seconds); `:DMM:AUTO OFF` works (stock: error); relative works; OL reads `9.9e+37` in volts and current, where stock's
0 is also a real reading (in ohms, continuity, diode and capacitance it stays 0, as `hds.py` expects); function
queries answer for the function asked for, not the one in the lagging frames; and `:DMM:CONFigure:CURRent` from
another function picks the 10 A range. Current is never selected unasked: only by this command, `:DMM:RANGE mA|A|200mA|10A`
or the double HOR press.

## Serial decode and deep memory

Ours, not in stock (`src/decode_scpi.c`). Behaviour on the screen: [user guide](user-guide.md#serial-decode).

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

## Self calibration

`src/selfcal_scpi.c`: the two steps of Settings > System > Self calibration (user guide), without their prompts. The caller
does what the step asks (zero: both inputs open or grounded; image: Gen Out on CH1 by a BNC cable, a 50 ohm feed-through
is fine), runs the step, polls the state and reads the trims. The names are ours and share nothing with stock's factory
calibration commands, which are never sent. Only on the scope screen; nothing needs a terminator.

| Command | Reply / effect |
|---|---|
| `:SYSTem:TRIM:RUN ZERO\|IMAGe` | Starts a step (about 30 s each by the model's waits, not timed on the scope): `-200` if a step runs, a prompt or Auto Setup is up, another screen is shown, or the step cannot start (`:MESSage?` says why, e.g. the generator's amplitude is fixed by a fallback record) |
| `:SYSTem:TRIM:STATe?` | `<IDLE\|RUNNING\|DONE\|FAILED\|CANCELLED>,<NONE\|ZERO\|IMAGE>,<progress in permille>` |
| `:SYSTem:TRIM:MESSage?` | Why the last run stopped (`CH2 500mV: signal on the input; (12 counts peak-peak); Disconnect it and retry`, `CH1 10mV: no signal; Connect Gen Out to CH1`) or what it did (`Zero offsets stored; largest reading left 0.21 counts`); lines joined with `; ` |
| `:SYSTem:TRIM:ABORt` | Cancels a running step: the trims and every setting back as before |
| `:SYSTem:TRIM:CLEar` | The zero and `5A` trims to zero (stock's registers); `B3` and `D0` trims are left; `-200` while a step runs |
| `:SYSTem:TRIM:UNIT?` | This unit's trim tag, six hex digits (FNV-1a of its calibration record at `0x0807D800`): trims carry it; trims tagged with another unit are not applied at boot and `:DEBug:ILV` and the steps refuse them. Untagged trims (set before the tag existed) are accepted and tagged |
| `:SYSTem:TRIM:RESults?` | Ten entries joined with `;`, 10 mV first, each `<zero CH1>,<zero CH2>,<5A>,<offset CH1>,<offset CH2>,<noise CH1>,<noise CH2>,<image before>,<image after>,<flags>`: the stored zero trims (position DAC units) and `5A` trims, the offsets they remove (tenths of a millivolt at the BNC, from the DAC's size in the unit's record), then from the runs since power-on the peak-peak noise of each quiet input in counts (0: not measured), the image at `5A` 0 and at the trim in tenths of a dB below the tone (`32767`: not measured) and flags 1 zero measured, 2 image measured, 4 `5A` copied from a neighbour, 8 at its limit |

A step ends with the scope's settings, the generator and the trims as they were (a refusal, `:ABORt`, a screen change or
power-off included), apart from the trims it found. While one runs the settings are not stored and keys other than Back are
ignored.

## Debug commands

`src/debug_scpi.c`; over USB or BLE, so day-to-day testing needs no probe. Tools-Bench `hds25s/tools/oscm.py` wraps
them.

| Command | Does |
|---|---|
| `:KEY <n>[,<ms>]`, `:SYSTem:KEY <name>[,<ms>]` | A press of key n (1-18, `keys.h`) or its name (OpenOSC's, `keyev.h`: F1..F4, MODE, CH12, HOR, BACK, SYSTEM or MENU, SAVE, UP, DOWN, LEFT, RIGHT, MEASURE, AUTO, TRIG or REL, PLAY or HOLD) held `ms` (default 100, 30-10000) through the real key path: 1 s or more is a hold, an arrow held 0.4 s repeats ([user guide](user-guide.md#scope-keys)). The same as the SWD write to `status.inject_key` (key in the low byte, ms << 8); `-200` while the last press is still pending |
| `:DEBug:DFLASH?` | The data flash and where the settings are, as `key=value` pairs: `jedec` (must be `C84017`), `state` (`ready`, `absent`, `wrong id`, `region not ours`, `read only`, `fault`), `sr` (status registers 1 and 2, hex), `store` (which log the settings came from: the ring, imported from the internal pages, empty, or the internal pages and why), `sck` (Hz), `prog_us` and `erase_us` (last/longest page program and sector erase; an erase is timed to the poll that saw it end, about a millisecond), `progs`, `erases`, `errors`, `refused` (writes the policy refused), `ring` and `internal` (`v<version>:<length>:<CRC-32 of the payload>` of the newest valid record in the ring and in the frozen internal pages, or `none`: equal values mean the trims came across the import). Reads only the status registers and, for `ring` and `internal`, the records |
| `:DEBug:DFLASH:ETEST` and `?` | A soak of the data flash's erase on one spare sector (`0x711000`, just past the ring): the set form starts it (error if the chip is not ready or a run or an erase is going), `?` gives `state=idle\|running\|done\|failed`, `why` (when failed), `erase_us=<first>/<second>` (each erase, start to the poll that saw it end), `prog_us` (one 256-byte page), `verify` (read back equals the pattern), `blank=<after the first erase>/<after the second>`, `polls` (main-loop polls while an erase ran), `max_gap_us` (the longest time between two polls of the test) and `loop=ok\|stalled` (a gap over 10 ms). The erases are started and polled like the ring's, never waited out; a run takes about 0.2 s. The sector is left erased. Do not change a setting during a run: a ring save would wait for the erase |
| `:DEBug:STATus?` | The status block (`main.c` `struct status`) as an IEEE block, `#3160` + 160 bytes |
| `:DEBug:LOG?` | The waiting log lines, then `LOG END <bytes> <dropped lines>`: the same ring as `LOG?` on USART0 ([development.md](development.md#debug-log)) |
| `:DEBug:SCReen?` | The composed screen (MCU layer plus the FPGA's grid and traces) read back through FPGA `A0`-`A5` and returned as a **PNG file**, raw: no block header, no newline, it ends at its IEND chunk. 320x240, 4-bit indexed, 16 colours (black, white, the UI palette `C0`-`CC` and `CD`), made on the fly by `png_enc.c`; 2-10 KB for real screens, 40.4 KB at the very worst. The read-back takes about 0.3-0.9 s (the settle time is 100 ms; not timed on the scope); the screen isn't redrawn and no command is taken meanwhile. `-200` while a save holds the record buffer. Until 2026-11-30 this was `#6153600` and 153,600 bytes of RGB565 (no other name for the PNG: the command has one form) |
| `:DEBug:GEN:FREQuency <Hz>`, `?` | The sine above the normal 25 MHz limit, up to 50 MHz, for finding where the DDS and the scope's input stop following it: needs the sine loaded, is not in the menus or the settings record, ends with any frequency or shape change and at power-up; `?` replies the override in Hz, 0 when none |
| `:DEBug:ILV <range>,<db3>,<d5a>`, `:DEBug:ILV? <range>` | The interleave trims of the 250 MS/s mode for CH1 range 0-9 (10 mV-10 V/div), applied at once and kept with the settings ([internals.md](internals.md#interleave-correction)): counts added to `B3` (the second ADC half's offset), steps added to `5A` (its gain trim, about 0.14 % a step). `-224` outside the limits (`ilv.h`) |
| `:DEBug:ILV:D0 <n>`, `?` | Steps added to the ADC clock phase `D0` (+-8; the unit's own is the record's +0x12) |
| `:DEBug:ILV:CLEar` | All trims to zero, Self calibration's zero trims included: stock's registers and an untouched record |
| `:DEBug:TEMP?` | The MCU's own temperature sensor (ADC0 channel 16, the thermocouple mode's cold junction): `<degC, smoothed over 10 s, with the offset, one decimal>,<the last 0.3 s average of ADC counts, two decimals>`, e.g. `24.3,1801.50`; `-200` until the first average (0.3 s after boot) or when the counts are not believable (under 1350 or over 2150) |
| `:DEBug:TEMP:OFFSet <degC>`, `?` | The user offset (always degC, as `:DEBug:TEMP?`) added to that temperature, +-50 degC in 0.01 steps, default 0, kept with the settings and over Restore defaults (it belongs to this unit's sensor): set it once, after warm-up, so `:DEBug:TEMP?` matches a thermometer at the board (the offset is large: -22.1 on the unit tried, where the sensor read 40 °C in an 18 °C room). `-224` outside; `?` replies with two decimals |
| `:DEBug:WINDow?` | The screen's window as `scope.c` sets it (`1C`-`26` are write-only): `<start>,<22>,<1E>,<columns>,<length>,<roll>`, start being readout column 0's sample in the deep record |
| `:DEBug:FPGA? <reg>`, `:DEBug:FPGA <reg>,<value>` | Read any FPGA register (hex with `0x`, or decimal); writes are refused (`-224`) for the input relays and attenuator (`2A`, `7F`, `AE`), U15's power (`AA`), the generator output (`90`, `B8`), the panel driver (`FC`), the read-back (`A0`-`A5`), and a backlight (`AD`) above 1000 |

The screenshot is made as it is sent: 40 blocks of 6 rows, each read back into the record buffer, mapped to the 16 colours, encoded
and sent as one IDAT chunk while the last goes out (`scpi_out_t.more`, `usb.c` `stream_refill`). The reply's length is not known at its start, so it has
no block header: a host reads to the IEND chunk (`oscm.py` does, over USB and BLE).

## Screenshots in flash

`src/shots_scpi.c`: the shots the Save key stored (user guide, [Screenshots](user-guide.md#screenshots); format and map:
[internals.md](internals.md#screenshots)). A key press is `:SYSTem:KEY SAVE` (or `:KEY 10`). The picture is the same as `:DEBug:SCReen?` gives (grid and traces in), taken at the key press;
Binary replies go out as base64 over BLE.

| Command | Reply / effect |
|---|---|
| `:SAVe:SHOT:LIST?` | `<count>;<n>,<seq>,<uptime ms>,<screen>;...` oldest first, `n` from 1, `count` at most 20: `0` when empty |
| `:SAVe:SHOT:DATA? <n>` | The shot's PNG file as it was stored, raw like `:DEBug:SCReen?`'s (ends at its IEND chunk), after its CRC-32 is checked against the slot's header. `-224` for an `n` outside the list, `-200` (reply `error`) when the file fails its CRC. Index `n` shifts when a save drops the oldest: the list's `seq` is the stable number |
| `:SAVe:SHOT:CLEar` | Erases every slot, polled (about 5 s, no stall); `-200` while a save or a read is going |
| `:SAVe:SHOT:STATus?` | `state=idle\|erasing\|saving\|clearing\|nochip,count,keep=20,slots=21,next,ready,seq,last=none\|ok\|failed,hold_ms` (the last frozen time), `prep_ms`, `max_poll_us` (the longest save step), `saves`, `fails` |

## Migration image (`build/migrate.bin` only)

The migration image (`docs/install-recovery.md` section 7) adds these over USB or BLE; the main image has none of them.
Tools-Bench `oscm.py migrate` and `oscm.py bench` wrap them.

| Command | Does |
|---|---|
| `:SYSTem:MIGRate?` | Where the migration stands, as `key=value` pairs: `import` (`ok`: the settings are safe in the data flash), `slotA`, `slotB` (the V2 loader slots' versions, 0 = not valid), `old_slotA`, `old_slotB` (the V1 slots), `scan_us`, `old_scan_us` (what stage 0's slot scan of the V2 and V1 slots costs, measured with DWT), `stage0` (`known-old`, `new`, `newer`, `blank`, `unknown`), `page_crc` (CRC-32 of the page at `0x0800C800`), `blob_crc` (the CRC-32 to type, and `blob_ver`), `cell_mv`, `usb`, `ready` (`yes`: the rewrite would pass every gate now) and `why` (every reason, `; `-separated), `last` (the last result: `none`, `waiting for a quiet moment`, `rewritten`, `failed: the old stage 0 is back`, `FAILED: stage 0 needs SWD`, or a refusal) and `rewrite_us` (the window's time) |
| `:SYSTem:MIGRate:REHearse` | Into loader A' with the rehearsal mailbox (a toast first): the loader takes an image and writes no flash; a power cycle returns. Error if A' is not valid |
| `:SYSTem:MIGRate:STAGE0 <blob CRC-32 hex>` | The one rewrite of stage 0, at the next quiet moment 300 ms after a toast "Layout update: do not power off". Error `-224` for a wrong CRC, `-200` for any other refusal (`last` says which: a page that is not a known old stage 0, a V2 slot invalid, settings not safe, the cell below 3900 mV, not quiet); every gate is checked again at the window |
| `:DEBug:BENCH?` | The zero-wait flash against the slow flash (H1-H3), `key=value`: `hclk`, `fmc_ws`, `fmc_wsen`, the kernels' and regions' addresses, and milli-cycles per byte (per word for `w_`) of `exec_fast`/`exec_slow` (a CRC kernel run from a copy in each zone, data in RAM), `rd_fast`/`rd_slow` (the fast kernel reading 8 KB of flash below and above `0x08040000`), `w_fast`/`w_slow` (word reads), with `n_<name>` the bytes used and `crc_equal` |

## Over BLE (USART0)

Every command the main image accepts over USB works on USART0 too, so with the cable unplugged Tools-Bench `oscm.py
--ble ...` and `hds.py --ble ...` do what they do over USB (`src/uart_scpi.c`, `tests/test_uart_scpi.c`).

- *Lines.* `\n` ends a line, `\r` is ignored, up to 256 characters. The main loop runs one line at a time through the
  same tables as USB and sends the reply before taking the next. A line that is too long, arrives with the ring full
  or after a receive error is dropped whole and queues `-363` (`:SYSTem:ERRor?`); its reply never comes.
- *Replies.* Text replies end in `\r\n`, as the loader and stock's UART. `LOG?` (exactly that line: the log's waiting
  lines, then `LOG END`) and `:SYSTem:LOADer` alone on a line (no reply, into the loader over UART) are caught before
  the tables. A `:SYSTem:LOADer` joined to other commands with `;` is not supported.
- *Binary replies.* The bridge's UART path cuts binary at the first zero byte, so a reply with a binary block, a part
  sent by pointer (screenshot, waveform and header, `:DEBug:LOG?`), a streamed one, or a control character other than
  CR, LF and TAB (`:DEBug:STATus?`) goes out as one line `B64 <base64>\r\n`: standard padded base64 of exactly the
  bytes USB would carry, including the `\n` after a block. Tools-Bench's `hds25s_ble.py` turns the line back into
  those bytes, so `query_ieee()` and `query_block()` work unchanged. A damaged line (bytes lost on the way) fails the
  base64 decode and never gives a short block. UTF-8 text such as `2kΩ` stays text.
- *Link rate* (`src/uart_baud.h`, `uart_rx.c`, `uart_dma.c`). One fixed rate, `UART_LINK_BAUD` = 460800 8N1, set at start-up by the
  main image and the loader, the same as the bridge's (Tools-Bench `ble_bridge/main/link_baud.h`; `tools/check_layout.py` compares
  the two). No negotiation, no fall-back: the pair is built and updated together (before 2026-11-30 it was 115200; a scope and a
  bridge of different generations do not talk). BAUD register at PCLK2 = 120 MHz: `0x104` (+0.16 %); the C3 side divides 40 MHz
  (-0.002 %, ESP-IDF knowledge). Reception is DMA0 channel 4 (USART0_RX, User Manual 10.3), circular, at the highest software
  priority so the LCD flush on channel 0 cannot starve it, into a 2 KB RAM ring (44 ms at 460800, 22 ms at 921600) that the
  main loop drains by reading the channel's remaining-count register: no interrupt per byte, so the USART's one-byte buffer
  never waits on the CPU (a byte is 21.7 us at 460800, 10.9 us at 921600). 2 KB covers a frame drawn (about 7 ms) or an
  Auto Setup step. It does not cover a flash erase in the loader (45 ms typical, 800 ms worst) nor the loader-slot write after boot
  (1-2 s): the host sends nothing then, and a line lost to it is sent again. Transmit stays interrupt driven, one byte a
  call, with a 1,024-byte ring (22 ms). `:SYSTem:UART:BAUD?` (this link only, alone on its line) answers
  `<rate>,<bytes received>,<framing or noise events>,<overrun events or ring laps suspected>,<XOFF pauses>,<longest pause ms>,<pauses ended
  by the timeout>`: a damaged byte drops its line whole, and the counters say whether the rate is too high. The error flags are sticky
  (cleared by reading STAT0 and then DATA, GD32F30x User Manual Rev 3.4 p. 457, and DATA is read by the DMA), so an event is counted
  once, not at every poll that still sees the flag: the poll reads STAT0 before the DMA count, and a flag seen again with no byte
  stored in between is the same event (`uart_rx.h`; before 2026-11-30's fix 192 received bytes showed 41,771 flags). `cmake
  -DUART_BAUD=921600` builds an experiment (both ends, with the bridge built the same).
- *Flow control (bridge to scope).* The bridge's radio carries less than the line (a screenshot is 46 kB/s of base64; the radio about
  20-45 kB/s), so the bridge holds the scope back with in-band XON/XOFF: **XOFF (0x13) when its UART FIFO passes a high-water mark,
  XON (0x11) below a low one** (`ble_bridge/main/flow.h`: high = FIFO size minus the larger of 3 KB and 1/8, low = a quarter of high; 128 KB:
  114,688 and 28,672 bytes; 8 KB: 5,120 and 1,280). Neither byte is ever part of a command or of base64 or text replies (the replies are
  printable or CR LF; only `LOG?` and binary go as base64), so the receive path takes them out of the stream before the line ring sees
  them (`uart_rx.c`, in the loader too); they work anywhere in a line. At XOFF the transmit interrupt stops being fed (`uart_scpi.c`
  `uart_scpi_tx_pop`: the 1,024-byte TX ring stays queued, only the byte in the data register and the one in the shifter go on:
  two bytes), at XON the main loop starts it again. The bridge repeats XOFF every 250 ms while it holds the scope and XON twice, 250 ms
  apart, after it lets go, and **a pause that gets no XOFF for 1 s ends by itself** (`UART_FLOW_TIMEOUT_MS`, counted in the last field of
  `:SYSTem:UART:BAUD?`), so a lost XON, or a bridge that reset, cannot hang the scope. The bridge sends flow bytes only after its FIFO
  first passed the high mark: a short reply (the bridge's own `*IDN?` self-test, every ordinary command) never meets one, so a
  scope or bridge image that doesn't know them is not disturbed by them. What can still arrive after XOFF is the scope's main-loop
  pass before it sees the byte (a screenshot's passes are a few ms; 10 ms is 0.5 KB) plus whatever the bridge's own TX had queued
  ahead of the XOFF (0.25 KB), which the 3 KB of headroom and the bridge's 8 KB driver ring cover many times over. The loader sends
  replies of at most 130 bytes, one per command and only after the host's command, so it neither pauses nor needs to: it only drops the
  bytes. Host-tested against the bridge's real `flow.h`/`fifo.h` on a model of the wire and a slow radio: `tests/test_flow_link.c`.
- *Timing.* `:DEBug:SCReen?` is a PNG of 2-10 KB now (13,000 base64 characters at most: 0.3 s at 460800 baud, 40 KB at the very worst: 1.2 s;
  it took 18 s as 153,608 bytes of RGB565 at 115200) and holds USB and screen redraws off meanwhile; `:DEBug:STATus?` 0.2 s; a deep record (8,004 bytes) 0.9 s.
- *Flash stalls.* Settings writes and loader-slot writes stall the CPU up to 800 ms and the scope has no flow control toward
  the bridge (only the bridge can pause the scope), so bytes arriving meanwhile are lost (a command goes unanswered, and the host asks again). Send nothing for
  about 12 s after `:SYSTem:LOADer:UPDate` or the 5 s after boot at which the loader update runs.

Checked on the scope on battery: `*IDN?`, `:SYSTem:LOADer:SLOTs?`, scope queries, `LOG?`, `:KEY`, `:DEBug:STATus?`,
the deep record, and (at 115200 baud, as RGB565) five `:DEBug:SCReen?` in a row (18.0-18.1 s each, no loss) with the fixed bridge image (the
scope-off check needs the line low for 1 ms: Tools-Bench `hds25s/docs/bridge-ota.md`). How the link is built (rings,
RAM, pacing): [internals.md](internals.md#scpi-over-usart0).
