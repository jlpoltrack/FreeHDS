# OpenOSC's SCPI command set against ours

Every command of OpenOSC's SCPI interface (the ZT703S/ZT706S firmware, GPL-3.0), what it does, what we have, whether the
HDS25S hardware allows it, and what to do. Our commands are in [scpi.md](scpi.md); the UI and key comparison is
[ui-openosc-compare.md](ui-openosc-compare.md) and the issue and PR review [openosc-prs-issues.md](openosc-prs-issues.md).
Written 2026-11-30 from OpenOSC's command parser (`src/scpi/*.cpp`), `docs/SCPI_DESKTOP.md`, `docs/AWG.md`,
`docs/SCOPE_TRIGGERS.md` and the wiki's SCPI Reference and USB and Remote Mode pages, all read, nothing copied: the wording
and the tables are ours. No scope was touched.

**Read at:** OpenOSC main `2ada125` (2026-11-30 23:01 UTC, "Add the OpenOSC Upstar badge", release v0.22.13, highest issue/PR
number #250), wiki `d96b22b` (2026-11-30 22:38 UTC). Full hashes: `2ada12550e5ab25838b4df0f14e29ecc9b02e5d8` and
`d96b22b28a8df2dc611f748c04a25231db0ce7b5`. The next review starts there.

Effort: S = under a day, M = a few days, L = a week or more (as in the sibling documents).

## How to read this

- **A command** is one row of the tables below, counted by its `n` column: a header with its query form and its short aliases
  (`TIM:SCAL`, `TIM:MAIN:SCAL`) is one; a row that bundles siblings says how many. `*OPC` and `*OPC?` count as two.
- **Ours:** `same` (the header and the behaviour match), `equiv` (the same function under another name or reply format; the
  name is given), `missing`.
- **Rec:** `-` nothing to do, `alias` (a new name for something we have), `add` (new function, no hardware obstacle),
  `n/a` (the hardware or a design decision rules it out), `usbdev` (in progress on the `usbdev` branch).
- **usbdev** marks what the parallel task builds for zoyi_gui: the brief's own list (`SYST:CAP?`, `WAV:FRAM?`, `WAV:ENV?`,
  `WAV:MEAS?`, `WAV:POIN:MODE`, a CDC serial port, a USB drive) and, as I read it, every command zoyi_gui sends to read or
  change a setting of the scope, meter or generator (grep of zoyi_gui `19d4f79`, 2026-11-30: `CHAN<n>:`, `TIM:`, `TRIG:`,
  `ACQ:SRAT|MDEP|ROLL`, `RUN|STOP|SING`, `WAV:` set-up and read, `CONF:`, `SYST:DMM:` settings, `SOUR:`, `OUTP`,
  `SYST:MODE|PAR|REM`). The branch had not merged when this was written, so check the row against its `scpi.md` when it
  lands. Telemetry and diagnostics that zoyi_gui polls but that are not settings (`MEAS:FCNT`, `SYST:DMM:RES?`, `SYST:PERF?`,
  ...) are not marked usbdev; their rows say "zoyi_gui polls it".
- **Hardware:** the HDS25S has Owon's stock FPGA bitstream (edge trigger only, 4000 or 8000 points a record, 12 measurement
  items per channel from FPGA registers, a hardware counter, no 512K records, roll from 100 ms/div by itself), the U15 meter
  chip, and a generator with a 8192 x 14-bit table engine. Our own FPGA design is not assumed
  ([fpga-own-design.md](re/fpga-own-design.md)).

## Status after the switch (2026-11-30, overnight)

OpenOSC's command set is now the firmware's only dialect (owner): stock's Owon forms (`:HORizontal`, `:CHn`, `:TRIGger:SINGle`,
`:DATa:WAVe`, `:DMM:*`, `:FUNCtion:*`, `:CHANnel`, `:MODe`, `:RUNNing`, `:DEBug:SCReen?`) are gone and Tools-Bench speaks the
new names. Done from the ranked list below: 1 (`AUT`; `AUTO` is the meter's, as in OpenOSC's DMM profile), 2, 3, 4, 5, 7 (the
renames: `DEC:STAT`, `DEC:RES?`, `DEC:DATA?`, `DEC:UART:BITS|PAR|STOP`, `DEC:SPI:SCLK|BITO`; thresholds and RS-232 not), 8,
11 in part (`SYST:DMM:HOLD:MODE MAN|AUTO`), 16 in part (`RATE`, `SOUR:VOLT`, `SYST:DMM:PACK?`, `SYST:DMM:TEMP:CJUN`) and 17.
Ours where OpenOSC has none: [scpi.md](scpi.md). The "Dialects" paragraph and the clashes table below describe the state
before the switch; the tables' `Ours` column was not redone row by row.

## Summary

OpenOSC has **191 commands** (116 table rows) in main at `2ada125`; counted by the rule above, from `src/scpi/*.cpp` and its
docs (`SYST:CAP?`, `WAV:SPEC?` and `BODE:*` are in test builds only and are not counted).

| Ours | Commands | Of which |
|---|---|---|
| same | 11 | nothing to do |
| equivalent under another name | 74 | 50 in progress (usbdev), 5 fine as they are (our loader, the bridge link, the screen), 8 need an alias, 11 need new function behind the name |
| missing | 106 | 13 in progress (usbdev), 33 not applicable (hardware or design), 5 aliases, 55 worth adding |

By recommendation: **63 in progress on usbdev**, 66 add, 13 alias, 33 not applicable, 16 nothing to do. So 79 of 191 are
ours to do (66 new behaviour, 13 names), most of them small: by effort 32 are S, 18 S-M, 22 M, 6 M-L and 1 mixed. The 33
not applicable are almost all the trigger types, the ZT703S generator levels, the file system, the interleave and
performance switches, and the parallel mode. Counts are of commands, not of effort: the decoder (G2-G19, 31 of the 79) and
the arbitrary generator are the large items.

**Dialects.** OpenOSC speaks two: a Rigol DS1000-style scope (`CHAN1:SCAL`, `TIM:SCAL`, `TRIG:EDGE:LEV`, `WAV:DATA?`) with
`*IDN?` `DS1052`, and an Owon XDM1041-style meter (`CONF:VOLT:DC`, `MEAS?`, `READ?`) with `XDM1041`; SOUR/OUTP and
`SYST:` are shared. We speak stock Owon HDS (`:CH1:SCALe`, `:HORizontal:SCALe`, `:DMM:*`, `:FUNCtion:*`, `:MODe`), because
`hds.py` and the owner's rule ([ui-openosc-compare.md](ui-openosc-compare.md) section 13) want stock names. Most of the
`equiv` rows are therefore a name and reply-format alias layer, which the usbdev task starts for what zoyi_gui sends.

## Ranked: missing and worth adding

Only items with no hardware obstacle, not in progress on usbdev, ordered by what a script or desktop client gains per day of
work. IDs point into the tables.

| Rank | Item | Why | Hardware | Eff | IDs |
|---|---|---|---|---|---|
| 1 | `:AUToscale` (and `AUTO` as its short form) | Auto Setup exists behind the AUTO key and `:SYSTem:KEY AUTO`; a named command is what VISA tools and scripts look for | MCU logic (`autoset.c`) | S | B5 |
| 2 | Meter in one query: `SYST:DMM:RES?`, `SYST:DMM:RANG:LIST?`, `READ?`, `MEAS?` and `FUNC?` aliases | Function, value, status, range, hold, relative, sequence and time in one reply instead of several round trips; zoyi_gui polls the first two; over BLE a round trip waits for the radio's connection interval, so fewer is better | U15 frames, all fields exist | S-M | E2, E6, E7, E9, E10 |
| 3 | Status registers and sync: `*ESR?`, `*STB?`, `*ESE`, `*SRE`, `*OPC`, `*WAI`, `SYST:VERS?` | Many VISA wrappers read `*ESR?` or `*STB?` after every write; today they get `-113` and an error-queue entry | MCU only | S | A4, A5, A7 |
| 4 | Counter value and quality: `MEAS:FCNT?`, `CHAN<n>:FCNT?`, `MEAS:FCNT:QUAL?` | Our `:MEASurement:CHn:FREQuency?` hides whether the counter or the screen gave the number; expose the filtered counter and the agreement group size as a quality word; zoyi_gui polls the first and the third | Counter registers `41`-`48`, `ctrfilter.c` | S-M | B25, B26 |
| 5 | `DISP:DATA?` as a 4-bit BMP in a definite block | Scopehal, zoyi_gui and generic tools expect a block; our PNG has no length up front (made on the fly, `:DEBug:SCReen?`), a 4-bit BMP of 320x240 is 38,518 bytes (54 header, 64 palette, 38,400 pixels) known in advance. Over BLE the PNG (2-10 KB) stays far cheaper than 38.5 KB, so keep both | FPGA read-back as now | M | A12 |
| 6 | Arbitrary generator `SOUR:ARB:DATA`, `:SRAT`, `:POIN?`, `:SOUR?` | The one generator feature OpenOSC has that we lack; the stock bitstream's table is 8192 x 14 bits and our UART test signal already loads custom tables (`gen.c`). RAM is the catch: a 16 KB block does not fit, so stream the bytes into the table as they arrive and keep no read-back | Table engine `8B` = 0, `84` data | M | F8, F9 |
| 7 | Decoder over SCPI as OpenOSC names it: `DEC:STAT`, `DEC:RES?`, `DEC:DATA?` (CSV block), the UART framing nodes (`BITS`, `PAR`, `STOP`, `BITO`), manual thresholds and hysteresis, then RS-232 | The first four are renames and one new reply; thresholds expose what auto-detect picks today | 8K record | S-M | G2-G4, G11, G15, G16 |
| 8 | Idle settings `SYST:POW:TIM`, `SYST:DISP:TIM`, `SYST:DISP:DIM` | The menu already has the three values; scripts on battery want them | settings only | S | A13 |
| 9 | `SYST:REM ON|OFF` remote lock | Keys ignored while a script runs, a notice on screen; ours lets the panel and `:KEY` race | key layer | S-M | A8 |
| 10 | Grouped `ACQ:STAT?` and `ACQ:SETT?` | Eleven and twenty-six replies in one line; worth it over BLE, but only after the Rigol-name aliases exist | MCU only | S-M | B22 |
| 11 | Hold modes `SYST:DMM:HOLD:MODE` MAN, DEL, STAB, AUTO and their eight settings | We have manual and auto hold only; Delayed and Stable are the UI work first ([ui-openosc-compare.md](ui-openosc-compare.md) item 8) | MCU arithmetic | M | E12, E13 |
| 12 | Thermocouple types N (then R, S, B) in `SYST:DMM:TEMP:TYPE` | We have K, J, T, E; N is a table like K's; R, S and B are poor on U15 (owner's decision, [openosc-prs-issues.md](openosc-prs-issues.md) D3) | DC mV | S (N), M (R S B) | E18 |
| 13 | SPI word nodes (`DEC:SPI:BITS`, `WORD`, `PAUS`, `POIN`), RS-485, LIN | Protocol work on the 8K record; RS-485 needs both channels and a difference | 8K record, two-channel read | M each | G14, G17, G18 |
| 14 | CAN and CAN FD decode with its six settings | Largest decoder; sample-point logic and bit stuffing; the 8K record limits long frames at slow rates | 8K record | M-L | G19 |
| 15 | Per-file delete `MMEM:DEL`, and `MMEM:CAT?` and `MMEM:DATA?` as names for the screenshot list | The Save list's own delete is planned ([openosc-prs-issues.md](openosc-prs-issues.md) D1); the aliases are thin | data flash slots | S | A24, A25 |
| 16 | Stubs for scopehal-style clients: `TIM:VERN`, `CHAN<n>:BWL`, `RATE`, `CHAN<n>:RANG`, `SOUR:VOLT`, `SYST:DMM:PACK?`, `SYST:DMM:TEMP:CJUN` | Cheap names that stop `-113` from client start-up sequences; each accepts only what the hardware has | - | S | B15, C5, C7, E8, E17, E19, F4 |
| 17 | `FUNC2 FREQ` / `MEAS2?` (frequency on AC volts) | U15's `05` byte is approved and already toggles cleanly; zoyi_gui sends `FUNC2` (usbdev covers the setting, the reading is the missing part) | U15 `05` | S-M | E3 |
| 18 | `WAV:VIEW?` | A min/max preview in at most 1024 buckets; falls out of `WAV:ENV?` | 8K record | S | D8 |

Not worth doing, with the reason in the tables: qualified triggers (pulse, runt, slope, video: the FPGA trigger word is
edge only), `ACQ:MDEP` beyond 8000, `ACQ:INT` switch, `SYST:CLOC:MODE` (the ADC clock is fixed), `SYST:PAR` parallel use
(screens are exclusive and simultaneous use is unproven), the generator's ZT703S level and square-drive nodes, `OUTP:STAR REST`
(the output starts off by the owner's rule), and everything file-based except the screenshots.

## Name and reply clashes to settle first

These affect the usbdev work and every alias above. Same header, different behaviour:

| Header | OpenOSC reply | Ours | Consequence |
|---|---|---|---|
| `TRIG:STAT?` | `TD`, `WAIT`, `RUN`, `AUTO`, `STOP` | `AUTo`, `TRIG`, `STOP` (stock) | The short forms are the same header, so a Rigol client already reaches ours and reads the wrong words |
| `TRIG:SWE?` | `AUTO`, `NORM`, `SING` | `AUTo`, `NORMal`, `SINGle` | Same, and a client comparing case-sensitively misses it |
| `TRIG:EDGE:SOUR?` | `CHAN1` | `CH1` | `CHAN1` as an argument must be accepted too |
| `TRIG:EDGE:LEV?` | a number in volts | stock text with units (`480mV`) | Clients parse a float |
| `:DMM:...` | none (`DMM:` is only the parallel-mode prefix) | our own tree: `:DMM:MEAS?`, `:DMM:RANGE` | `DMM:CONF:VOLT:DC` and ours coexist only if the alias table owns the longer paths |
| `*IDN?` | `OpenOSC,DS1052|XDM1041,...` | `OpenHDS,HDS25S,...` | Keep ours; a client keyed to Rigol names needs the aliases, not the identity |
| overload | `1E+9` (Owon's sentinel) | `9.9e+37` in volts and amperes, `0` in ohms | Pick per dialect with the alias, not globally |
| error codes | `-222` range, `-224` keyword, `-221` state, `-230` no data, `-241` hardware | `-224` for any bad value, `-200` for the rest | An alias layer needs the finer codes only if a client reads them |

Settle one rule before adding more aliases: the alias answers in OpenOSC's format when the Rigol name was used and in stock's
format when the stock name was used, and both accept both words in a set. `Header::word`-style matching of values (`CHAN1` or `CH1`) is
the cheap half; the reply format needs a dialect flag per table entry (S per command, M for the table machinery).

## Hardware limits that decide

| Limit | Effect on this list |
|---|---|
| Edge trigger only (FPGA trigger word `31`/`32`) | `TRIG:MODE`, `POL`, `WHEN`, `TIME:*`, `LEV:LOW|HIGH`, `VID:*` cannot be offered; no force-trigger bit is known either, so `TFOR` cannot be told apart from a restart |
| Records of 4000 or 8000 points (`1A`), one rate (`14`) | `ACQ:MDEP` beyond 8000, `WAV:` ranges to 524,288 and `WAV:ENV?` up to that many buckets are limited to 8000; 4000 halves the rate and is not modelled |
| Roll by itself from 100 ms/div (`26`) | `ACQ:ROLL` can be read, not set |
| Interleave by stock's own rule (`14` = 2 on one channel) | `ACQ:INT` cannot be switched; its state follows from the timebase and channels |
| 12 measurement items per channel from FPGA registers | `WAV:MEAS?`'s 15 fields (duty, rising edges, AC RMS, amplitude, top, bottom) are computed from the 8K record on the MCU (usbdev) |
| ADC clock fixed at 125 MHz | No performance profiles (`SYST:CLOC:MODE`) |
| Channels are DC coupled in our code | `CHAN<n>:COUP AC` refused |
| Generator table engine, 14-bit, 8192 entries; output off at start (owner) | Arbitrary waveforms yes; `OUTP:STAR REST` no |
| No file system we may use (`1:` is off limits) | `MMEM:` only for our own screenshot slots; no LOGS, CAPTURES, DECODE or FRA folders |
| RAM about 7.8 KB above the stack reservation | Blocks (arbitrary data, preview) must stream |
| U15 meter chip: range steps only upward, current only by a deliberate command | `CONF:CURR:*` and `CONF:MCUR:*` are deliberate commands, so they satisfy the current rule; nothing selects current unasked |

## Command by command

Columns: ID, the OpenOSC header (short form), `n` commands in the row, what it does, ours, the hardware, the recommendation
and its effort. A row's `Ours` text names our command and its differences.

### A. IEEE 488.2 and system

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| A1 | `*IDN?` | 1 | Identity `OpenOSC,<DS1052 or XDM1041>,<serial>,<version>` by profile | same: `OpenHDS,HDS25S,<serial>,<version>` on purpose | yes | - | - |
| A2 | `*CLS` | 1 | Clears the error queue and event bits | same | yes | - | - |
| A3 | `*OPC?` | 1 | Waits for a meter change, a generator confirm or a Single capture, then `1` | same header; answers `1` at once (our commands finish before they reply; a Single is polled with `:TRIGger:STATus?`) | yes | - | - |
| A4 | `*OPC`, `*WAI` | 2 | Set the operation-complete event; wait | missing | yes | add (no-ops, as `*OPC?`) | S |
| A5 | `*ESR?`, `*STB?`, `*ESE`, `*SRE` | 4 | Event status and status byte registers with masks | missing (the error queue is the only status) | yes | add: event bits from the error class, MAV from a pending reply | S |
| A6 | `SYST:ERR?` (`SYST:ERR:NEXT?`) | 1 | Pops the 8-deep error queue | same (`:SYSTem:ERRor?`); our codes are coarser (`-224` for out-of-range) | yes | - | - |
| A7 | `SYST:VERS?` | 1 | The SCPI version, `1999.0` | missing | yes | add | S |
| A8 | `SYST:REM` | 1 | Remote mode: panel keys locked, screen live | missing (keys and `:KEY` race) | yes | add | S-M |
| A9 | `SYST:MODE` | 1 | Screen: SCOPe, DMM, GENerator (a different meter profile reconnects USB) | equiv: `:MODe OSC\|DMM\|AG` | yes | usbdev | - |
| A10 | `SYST:PAR` | 1 | Scope, meter and generator served by one session | missing; our commands work on the screen that is up | unproven: scope and meter at once ([feature-wishlist.md](feature-wishlist.md)) | n/a (a fixed `0` answer to zoyi_gui's poll is S) | - |
| A11 | `SYST:KEY` | 1 | A panel key, optional hold in ms | same: `:SYSTem:KEY <name>[,<ms>]`, the same names, plus `:KEY <n>` | yes | - | - |
| A12 | `DISP:DATA?` (`HCOP:DATA?`) | 1 | The screen as a 320x240 BMP in a definite block | equiv: `:DEBug:SCReen?`, a PNG with no block header | yes | add: 4-bit BMP block (zoyi_gui sends it) | M |
| A13 | `SYST:POW:TIM`, `SYST:DISP:TIM`, `SYST:DISP:DIM` | 3 | Auto power-off minutes, backlight timeout seconds, dim percent | missing (menu items Auto off, Dim after exist) | yes | add | S |
| A14 | `SYST:PERF?` | 1 | Uptime, core clock, capture and flush counters | missing; `:DEBug:STATus?` is the nearest (loops, flags) | their pipeline | n/a (zoyi_gui polls it; a fixed line is S) | - |
| A15 | `SYST:MEM?` | 1 | The GUI heap's total, used, peak, free | missing; we have static RAM only | no heap | n/a | - |
| A16 | `SYST:STAL?` | 1 | Main-loop passes of 50 ms or more | missing; `status.loops` and the log | their pipeline | n/a | - |
| A17 | `SYST:BOOT?` | 1 | Milliseconds of each boot stage | missing; boot lines are in `:DEBug:LOG?` | yes | n/a | - |
| A18 | `SYST:WIRE:STAT?` | 1 | Counters of the link to the Wireless Module | equiv: `:SYSTem:UART:BAUD?` (the bridge link) | yes | - | - |
| A19 | `SYST:CAL:FACT?`, `SYST:CAL:FACT:FORM?` | 2 | The factory record as read, and its format | missing; the record stays untouched (`:SYSTem:TRIM:UNIT?` gives a tag) | yes | n/a | - |
| A20 | `SYST:CLOC:MODE` | 1 | Performance profile 200, 280, 360 | missing | no: ADC clock fixed | n/a | - |
| A21 | `SYST:REC` | 1 | Restart into Recovery (USB drive) | equiv: `:SYSTem:LOADer` (our loader, by UART or USB) | yes | - | - |
| A22 | `SYST:REC:INST` | 1 | Install a staged image from Recovery | equiv: `:LOADer:*` and `oscupdate.py` | yes | - | - |
| A23 | `MMEM:UPL:DATA`, `MMEM:UPL:END?` | 2 | Firmware upload in 512-byte blocks, checked at the end | equiv: `:LOADer:PUT`, `PUT?`, `END?` ([loader-and-updates.md](loader-and-updates.md)) | yes | - | - |
| A24 | `MMEM:CAT?`, `MMEM:DATA?` | 2 | List and read finished files in SCREENSHOTS, LOGS, CAPTURES, DECODE, FRA | equiv: `:SAVe:SHOT:LIST?`, `:SAVe:SHOT:DATA?` (screenshots only) | screenshots only | alias | S |
| A25 | `MMEM:DEL` | 1 | Deletes one file | equiv in part: `:SAVe:SHOT:CLEar` clears all slots | yes (slot erase) | add per-file | S |

### B. Scope control, trigger and timebase

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| B1 | `RUN` | 1 | Starts acquisition | equiv: `:RUNNing RUN` | yes | usbdev | - |
| B2 | `STOP` | 1 | Stops it | equiv: `:RUNNing STOP` | yes | usbdev | - |
| B3 | `SING` | 1 | Single capture | equiv: `:TRIGger:SWEep SINGle` | yes | usbdev | - |
| B4 | `TFOR` (`TRIG:FORC`) | 1 | Forces a trigger | missing | no force bit mapped | n/a | - |
| B5 | `AUToscale` | 1 | Starts Auto Setup | missing as a command; the AUTO key does it (`:SYSTem:KEY AUTO`) | yes (`autoset.c`) | add | S |
| B6 | `TRIG:STAT?` | 1 | TD, WAIT, RUN, AUTO or STOP | equiv: `:TRIGger:STATus?` (`AUTo`, `TRIG`, `STOP`) | yes | usbdev (see clashes) | - |
| B7 | `TRIG:SWE` (`TRIG:EDGE:SWE`) | 1 | AUTO, NORM, SING | equiv: `:TRIGger:SWEep` | yes | usbdev | - |
| B8 | `TRIG:EDGE:SOUR` | 1 | CHAN1 or CHAN2 | equiv: `:TRIGger:EDGe:SOURce` (`CH1`) | yes | usbdev | - |
| B9 | `TRIG:EDGE:SLOP` | 1 | POS or NEG | equiv: `:TRIGger:EDGe RISe\|FALL` | yes | usbdev | - |
| B10 | `TRIG:EDGE:LEV` | 1 | Level in volts at the probe tip | equiv: `:TRIGger:EDGe:LEVel` (stock text) | yes | usbdev | - |
| B11 | `TRIG:EDGE:NREJ` | 1 | Noise reject on or off | missing; stock has none | partly: a wider hysteresis (lower threshold = upper - 12) is possible, unproven | usbdev for the poll (fixed `0`); a real setting is a trigger-work item | S |
| B12 | `TRIG:POS` | 1 | Trigger position, 0-100 % of the record | equiv: `:HORizontal:OFFSet` (same knob, in divisions) | yes | usbdev | - |
| B13 | `TIM:SCAL` (`TIM:MAIN:SCAL`) | 1 | Time per division, seconds | equiv: `:HORizontal:SCALe` (35 steps, 5 ns-1000 s: wider) | yes | usbdev | - |
| B14 | `TIM:OFFS` (`TIM:MAIN:OFFS`) | 1 | Horizontal position in seconds | equiv: `:HORizontal:OFFSet` (divisions, 0.04 steps) | yes | usbdev | - |
| B15 | `TIM:VERN` | 1 | Vernier on or off (accepted, no effect, for scopehal) | missing | no vernier | alias (accept, answer `0`) | S |
| B16 | `ACQ:MDEP` | 1 | Points per channel; sets the record budget | equiv: `:ACQuire:DEPMem?` (`8K`, fixed) | 4000 or 8000 only | usbdev (query as 8000) | - |
| B17 | `ACQ:SRAT?` | 1 | Planned sample rate | missing; derived from timebase and channels (the header's rate) | yes | usbdev | - |
| B18 | `ACQ:ROLL` | 1 | Auto roll on or off | missing; roll is automatic from 100 ms/div, flag in `:DEBug:WINDow?` | read only | usbdev (query) | - |
| B19 | `ACQ:FRAM?` | 1 | Sequence number of the newest frame | missing; a read restarts the acquisition, so a counter of our reads | yes | usbdev (as far as `WAV:FRAM?` needs it) | - |
| B20 | `ACQ:PROG?` | 1 | Capture progress | missing | their DMA pipeline | n/a | - |
| B21 | `ACQ:INT`, `ACQ:INT:STAT?`, `ACQ:INT:MATC?` | 3 | Interleave switch, state with blocker bits, gain profile match | missing; stock interleaves by rule, our trims are `:DEBug:ILV` | no switch | n/a | - |
| B22 | `ACQ:STAT?`, `ACQ:SETT?` | 2 | Nine and twenty-six replies in one `\|` line | missing | yes | add (after the aliases) | S-M |
| B23 | `TRIG:MODE`, `TRIG:POL`, `TRIG:WHEN`, `TRIG:TIME:LOW`, `TRIG:TIME:UPP`, `TRIG:LEV:LOW`, `TRIG:LEV:HIGH` | 7 | Trigger type (edge, pulse, runt, slope, video) and its qualifiers | missing | no: edge only | n/a | - |
| B24 | `TRIG:VID:STAN`, `TRIG:VID:SYNC`, `TRIG:VID:LINE` | 3 | Video trigger standard, sync, line | missing | no | n/a | - |
| B25 | `MEAS:FCNT?` (`MEAS:COUN?`), `CHAN<n>:FCNT?` | 2 | The hardware counter's frequency for the trigger channel, and per channel | equiv: `:MEASurement:CHn:FREQuency?` (counter and screen merged, no quality) | yes (counter registers `41`-`48`) | add (zoyi_gui polls it) | S-M |
| B26 | `MEAS:FCNT:QUAL?` | 1 | Quality word (CLEAN, FILTERED, UNVERIFIED, UNCERTAIN, CHANGING) and filter count | missing; `ctrfilter.c` holds the group size | yes | add (zoyi_gui polls it) | S-M |

### C. Channels

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| C1 | `CHAN<n>:DISP` | 1 | Channel on or off (never the last one off) | equiv: `:CH#:DISPlay` | yes | usbdev | - |
| C2 | `CHAN<n>:COUP` | 1 | AC or DC | done 2026-12-01: DC, AC and GND (reg 29) | yes | done | - |
| C3 | `CHAN<n>:PROB` | 1 | Probe ratio 1, 10, 50, 100, 500, 1000, 10000 (the 20 and 200 ratios arrived in v0.22.12) | equiv: `:CH#:PROBe 1X\|10X\|100X\|1000X` (owner: no other ratios) | software | usbdev | - |
| C4 | `CHAN<n>:SCAL` | 1 | Volts per division | equiv: `:CH#:SCALe` (10 mV-10 V) | yes | usbdev | - |
| C5 | `CHAN<n>:RANG` | 1 | Full range, eight times the scale | missing | yes | alias | S |
| C6 | `CHAN<n>:OFFS` | 1 | Offset in volts | equiv: `:CH#:OFFSet` (position in divisions, 0.04 steps) | yes | usbdev | - |
| C7 | `CHAN<n>:BWL` | 1 | Bandwidth limit, only OFF accepted | done 2026-12-01: ON and OFF (reg 2E, about 20 MHz) | yes | done | - |

### D. Waveform data

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| D1 | `WAV:SOUR`, `WAV:FORM`, `WAV:MODE`, `WAV:STAR`, `WAV:STOP`, `WAV:POIN` | 6 | Source, byte format, raw mode, window, point reduction | equiv in effect: `:DATa:WAVe:SCReen:CH#?` (600 values, pairs) and `:DATa:WAVe:DEPMem:CH#?` (8000) | 8000 points, not 524,288 | usbdev | - |
| D2 | `WAV:PRE?`, `WAV:DATA?` | 2 | Preamble and the samples as a block | equiv: the screen header and data above | yes | usbdev | - |
| D3 | `WAV:SEQ?`, `WAV:SNAP` | 2 | Frame number; release the held frame | missing | yes | usbdev | - |
| D4 | `WAV:POIN:MODE` | 1 | Stride or min/max per bucket | missing | yes | usbdev | - |
| D5 | `WAV:FRAM?` | 1 | Enabled channels of one acquisition in one block | missing | yes | usbdev | - |
| D6 | `WAV:ENV?` | 1 | The whole record as min/max pairs | missing | yes (8000 points) | usbdev | - |
| D7 | `WAV:MEAS?` | 1 | Fifteen measurements of the window or the record | missing; ours are `:MEASurement:CHn:<item>?` live | computed from the record | usbdev | - |
| D8 | `WAV:VIEW?` | 1 | Min/max preview of the window, 100-1024 buckets | missing | yes | add (after `WAV:ENV?`) | S |
| D9 | `WAV:KEY?`, `WAV:TIM?`, `WAV:EVEN?` | 3 | Record identity for decode matching; timing check; comparator event offset | missing | their software trigger | n/a | - |

### E. Multimeter

The meter commands work only while the meter screen is up (stock's rule, [AGENTS.md](../AGENTS.md)).

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| E1 | `CONF:VOLT:DC\|AC`, `CONF:CURR:DC\|AC`, `CONF:MVOL:DC\|AC`, `CONF:MCUR:DC\|AC`, `CONF:RES`, `CONF:CAP`, `CONF:CONT`, `CONF:DIOD`, `CONF:TEMP` | 13 | Select the function | equiv: `:DMM:CONFigure ...`, `:DMM:CONFigure:VOLTage DC\|AC`, `...:CURRent`, ranges `mV`, `mA` by `:DMM:RANGE` | yes; current is a deliberate command, which is allowed | usbdev | - |
| E2 | `FUNC?` | 1 | Current function name | equiv: `:DMM:CONFigure?` (our names) | yes | alias | S |
| E3 | `FUNC2`, `MEAS2?` | 2 | Secondary display: frequency on AC volts | missing in SCPI (U15's `05` is built, not exposed) | yes: `05`, owner-approved, once per switch | usbdev for `FUNC2` (zoyi_gui sends it); the reading add | S-M |
| E4 | `AUTO` | 1 | Automatic range (in the meter profile) | equiv: `:DMM:AUTo ON\|OFF` | yes | usbdev | - |
| E5 | `RANG` | 1 | Manual range by index 1-8 | equiv: `:DMM:RANGE <label>` (labels, not indices) | yes | usbdev (index to label by function) | - |
| E6 | `MEAS?` (`MEAS1?`, `FETC?`) | 1 | Latest reading, honours hold and relative | equiv: `:DMM:MEAS?` (`%.4e`; overload `9.9e+37`, not `1E+9`) | yes | alias | S |
| E7 | `READ?` | 1 | The next new reading, up to 2 s | missing; U15 sends frames about 30 a second, converting twice a second | yes | add | S-M |
| E8 | `RATE` | 1 | Reading rate, only `F` | missing | fixed | alias (accept `F`) | S |
| E9 | `SYST:DMM:RES?` | 1 | Function, value, status, secondary, range index, auto flag, hold, relative, sequence, time in us | missing | all fields exist in our meter state | add (zoyi_gui polls it) | S-M |
| E10 | `SYST:DMM:RANG:LIST?` | 1 | Full-scale values of the present function's ranges | missing; `:DMM:RANGE?` gives the label | yes | add (zoyi_gui polls it) | S |
| E11 | `SYST:DMM:HOLD` | 1 | Hold on or off | equiv: `:DMM:HOLD` | yes | usbdev | - |
| E12 | `SYST:DMM:HOLD:MODE` | 1 | Manual, Delayed, Stable, Auto | missing; ours has manual and auto (`:DMM:HOLD:AUTO`) | yes (MCU) | add (Delayed and Stable first in the UI) | M |
| E13 | `SYST:DMM:HOLD:DEL`, `STAB`, `BAND`, `REAR`, `COUN`, `ZERO`, `ARM`, `STAT?` | 8 | Hold timing, band, rearm, minimum readings, zero threshold, arm, state | missing; our auto hold has a fixed dead band | yes | add with E12 | M |
| E14 | `SYST:DMM:REL` | 1 | Relative on or off | equiv: `:DMM:REL` | yes | usbdev | - |
| E15 | `SYST:DMM:STAT?` | 1 | Count, min, max, average, quantity, sequence | equiv: `:DMM:STATistics?` (`<min>,<max>,<avg>,<count>`) | yes | usbdev | - |
| E16 | `SYST:DMM:STAT:RES` | 1 | Reset statistics | equiv: `:DMM:STATistics:CLEar` | yes | usbdev | - |
| E17 | `SYST:DMM:PACK?` | 1 | The newest raw meter-chip packet in hex | missing | U15 frames, yes | add | S |
| E18 | `SYST:DMM:TEMP:TYPE` | 1 | Thermocouple type B, E, J, K, N, R, S, T | equiv: `:DMM:TEMPerature:TYPE` (K, J, T, E) | N yes; R, S, B poor on U15 | add N (S); R, S, B owner's decision (M) | S / M |
| E19 | `SYST:DMM:TEMP:CJUN` | 1 | Manual junction -50 to 100 degC, or `NONE` | equiv: `:DMM:TEMPerature:CJ:FIXed` with `CJ:SOURce` | yes | alias | S |
| E20 | `SYST:DMM:TEMP:UNIT` | 1 | C or F for the screen; readings over SCPI always degC | equiv: `:DMM:TEMPerature:UNIT` (ours also converts the readings) | yes | usbdev | - |
| E21 | `DMM:<command>` prefix | 1 | A meter command from the scope profile in parallel mode | missing | parallel use unproven | n/a | - |

### F. Generator

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| F1 | `SOUR:FUNC` | 1 | SIN, SQU, TRI, HALF, POS, RAMP, ARB | equiv: `:FUNCtion SINe\|SQUare\|RAMP\|PULSe` (a triangle is a ramp at 50 % symmetry); no HALF, POS, ARB | table shapes possible | usbdev for the names we have; ARB is F8 | - |
| F2 | `SOUR:FREQ` | 1 | Frequency (the repetition rate for ARB) | equiv: `:FUNCtion:FREQuency` (sine 25 MHz, square and pulse 5, ramp 1) | yes | usbdev | - |
| F3 | `SOUR:PULS:DCYC` | 1 | Duty in percent | equiv: `:FUNCtion:DTYCycle` | yes | usbdev | - |
| F4 | `SOUR:VOLT` | 1 | Amplitude in volts (ZT706S only) | equiv: `:FUNCtion:AMPLitude` | yes | alias | S |
| F5 | `OUTP` | 1 | Output on or off | equiv: `:CHANnel ON\|OFF` | yes | usbdev | - |
| F6 | `OUTP:STAR` | 1 | Output at power-on: OFF or REST | missing | no: output always starts off (owner) | usbdev for the poll (fixed `OFF`, `REST` refused) | - |
| F7 | `SOUR:LEV:PROF`, `LEV:LOW`, `LEV:HIGH`, `LEV:PATH?`, `SOUR:SQU:DRIV` | 5 | The ZT703S DAC's level profile, codes, path, square drive (`-241` on the other model) | missing | no: other DAC | n/a | - |
| F8 | `SOUR:ARB:DATA` (set and query) | 1 | Load or read back 2-1024 codes (0-4095) as a block of int16 | missing | yes: 8192 x 14-bit table; RAM tight, stream it | add | M |
| F9 | `SOUR:ARB:SRAT`, `ARB:POIN?`, `ARB:SOUR?` | 3 | Sample rate, point count, source (NONE, FILE, REM) | missing | yes (DDS step sets the rate) | add with F8 | S |

### G. Protocol decoder

Ours is `:DECode:*` ([scpi.md](scpi.md)): a query such as `:DECode:UART?` captures and replies with the bytes. OpenOSC's is a
state machine you set up, then read the last result.

| ID | OpenOSC | n | What it does | Ours | Hardware | Rec | Eff |
|---|---|---|---|---|---|---|---|
| G1 | `DEC:PROT` | 1 | UART, I2C, SPI, LIN, CAN, CANFD, RS232, RS485, DMX512 or OFF | same for OFF, UART, I2C, SPI (`:DECode:PROTocol`); six more protocols missing (G17-G19) | 8K record | - | - |
| G2 | `DEC:STAT` | 1 | Decoder on or off, keeping its protocol | missing; `PROTocol OFF` ends it | yes | alias | S |
| G3 | `DEC:RES?` | 1 | Status, event counts, lost, clipped, samples, rate, hash | equiv: `:DECode:STATus?` (other fields) | yes | add | S-M |
| G4 | `DEC:DATA?` | 1 | The events as a CSV definite block | equiv: `:DECode:LIST?` (semicolon text) | yes | add | S-M |
| G5 | `DEC:SAVE` | 1 | Saves the CSV on the device | missing | no file system | n/a | - |
| G6 | `DEC:UART:BAUD` | 1 | Baud 50 to 20,000,000 | same (50 to 10,000,000, or AUTO) | limited by record rate | - | - |
| G7 | `DEC:UART:POL` | 1 | Idle high or low | same | yes | - | - |
| G8 | `DEC:UART:SOUR` | 1 | Channel (shared by UART, RS-232, LIN) | same (`CH1`/`CH2` against `CHAN1`/`CHAN2`) | yes | - | - |
| G9 | `DEC:I2C:SDA` | 1 | SDA channel; SCL the other | same | yes | - | - |
| G10 | `DEC:SPI:MODE` | 1 | SPI mode 0-3 | same | yes | - | - |
| G11 | `DEC:UART:BITS`, `PAR`, `STOP`, `BITO` | 4 | Data bits 5-9, parity none/even/odd/mark/space, stop 1/1.5/2, bit order | equiv: `:DECode:UART:FORMat 8N1` (5-8 bits, N/E/O, 1-2 stop, LSB first only) | yes | add the four names, then 9 bits, mark, space, 1.5 stop, MSB first | S-M |
| G12 | `DEC:SPI:SCLK` | 1 | Clock channel | equiv: `:DECode:SPI:CLK` | yes | alias | S |
| G13 | `DEC:SPI:BITO` | 1 | Bit order | equiv: `:DECode:SPI:ORDer` | yes | alias | S |
| G14 | `DEC:SPI:BITS`, `WORD`, `PAUS`, `POIN` | 4 | Word size 4-16, word start by pause or by point, pause time, first point | missing | yes | add | M |
| G15 | `DEC:THR:CHAN1`, `CHAN2`, `DEC:HYST:MODE`, `DEC:HYST` | 4 | Thresholds and hysteresis per channel (auto or manual) | missing; levels are detected (`:DECode:STATus?` shows them) | yes | add | S-M |
| G16 | `DEC:RS232:THR` | 1 | RS-232 threshold | missing | yes | add (with RS-232 as inverted UART) | S |
| G17 | `DEC:RS485:SOUR`, `POL`, `THR` | 3 | RS-485 and DMX512 source (difference or one channel), polarity, threshold | missing | two-channel record, then a difference | add | M |
| G18 | `DEC:LIN:BAUD`, `CHEC`, `SOUR`, `LENG` | 4 | LIN baud, checksum, channel, data length per ID | missing | yes | add | M |
| G19 | `DEC:CAN:SOUR`, `BITR`, `SAMP`, `FD:BITR`, `FD:SAMP`, `THR` | 6 | CAN and CAN FD rates, sample points, source, threshold | missing | yes, frames limited by the 8K record | add | M-L |

## Commands of ours that OpenOSC lacks

One line each (all in [scpi.md](scpi.md)).

- `:DATa:WAVe:SCReen:HEAD?`, `:CH#?` and `:DATa:WAVe:DEPMem:CH#?`: stock's screen header and data (300 max/min pairs) and the 8000-point record; OpenOSC reads waveforms by `WAV:*` only.
- `:MEASurement:CHn:<item>?`: twelve live FPGA measurements by name, one query each; OpenOSC's `WAV:MEAS?` works on a held record only.
- `:CH#:OFFSet`, `:HORizontal:OFFSet` in divisions, and `:TRIGger:COUPling DC|AC`: trigger coupling has no OpenOSC command.
- `:FUNCtion:OFFSet`, `:SYMMetry`, `:DTYCycle` (ramp and pulse), `:FUNCtion:UART <baud>,"<text>"` (a serial-decode test signal), `:DEBug:GEN:FREQuency`: generator offset and symmetry have no OpenOSC command.
- `:DECode:UART?`, `:DECode:I2C?`, `:DECode:SPI?`: one-shot capture and decode in a query; `:DECode:STATus?` and `:DECode:LIST?` as the screen's own record.
- `:DMM:RANGE <label>`, `:DMM:HOLD:AUTO`, `:DMM:TREND:SPAN`, `:DMM:TEMPerature:RESolution`, `:DMM:TEMPerature:CJ:SOURce|FIXed|?`: meter functions OpenOSC has in the menu only.
- `:SAVe:SHOT:LIST?`, `DATA?`, `CLEar`, `STATus?`: the Save key's PNGs in the data flash.
- `:SYSTem:TRIM:*` (RUN, STATe?, MESSage?, ABORt, CLEar, UNIT?, RESults?): Self calibration without the front panel.
- `:SYSTem:LOADer*`, `:SYSTem:UART:BAUD?`, `LOG?`: loader and bridge link control.
- `:KEY <n>[,<ms>]`: numbered keys beside the names.
- `:DEBug:*`: `STATus?`, `LOG?`, `SCReen?` (PNG), `DFLASH`, `DFLASH:ETEST`, `FPGA`, `WINDow?`, `ILV`, `ILV:D0`, `ILV:CLEar`, `TEMP?`, `TEMP:OFFSet`, `BENCH?`, `LOADer:CUT`: the development and bring-up tools; OpenOSC's nearest are `SYST:STAL?`, `SYST:BOOT?` and `SYST:PERF?`.

## Outside upstream: fletto2's test builds

zoyi_gui `19d4f79` also sends names that are not in OpenOSC main at `2ada125`, only in fletto2's test builds (its README
says so): `SYST:CAP?` (a `KEY=value` list of the firmware's data kinds), `WAV:SPEC?` (FFT bins), `BODE:STAT?` and
`BODE:DATA?` (a sweep done by the meter). Not counted above.

| Name | Ours | Rec |
|---|---|---|
| `SYST:CAP?` | missing | usbdev |
| `WAV:SPEC?` | missing; no FFT is built (wishlist: MCU FFT on the 8K record) | n/a until an FFT exists |
| `BODE:STAT?`, `BODE:DATA?` | missing | host tool instead ([openosc-prs-issues.md](openosc-prs-issues.md) note 10) |

## Sources

OpenOSC at https://github.com/bve/OpenOSC (GPL-3.0), read 2026-11-30 at `2ada125`: `src/scpi/engine.cpp`, `common.cpp`,
`system.cpp`, `scope.cpp`, `channel.cpp`, `waveform.cpp`, `meter.cpp`, `generator.cpp`, `arbitrary.cpp`, `decode.cpp`,
`decode_settings.cpp`, `upload.cpp`, `errors.cpp`, `header.cpp`; `docs/SCPI_DESKTOP.md`, `docs/AWG.md`,
`docs/SCOPE_TRIGGERS.md`; wiki pages SCPI Reference, USB and Remote Mode, Third-Party Applications at `d96b22b`.
zoyi_gui: https://github.com/fletto2/zoyi_gui at `19d4f79` (`core/framepump.cpp`, `ui/dmmpanel.cpp`, `ui/mainwindow.cpp`,
`ui/genpanel.cpp`). Ours: [scpi.md](scpi.md), `src/scpi.c`, `src/osc_scpi.c`, `src/meter_scpi.c`, `src/decode_scpi.c`,
`src/debug_scpi.c`, `src/modes.c`, `src/shots_scpi.c`, [re/fpga-registers.md](re/fpga-registers.md),
[feature-wishlist.md](feature-wishlist.md).
