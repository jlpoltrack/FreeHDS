# Gateware design

Status, 2026-12-18: the skeleton, the bus, the system registers, the MCU's side of the display and the capture
(sampling, peak detect, high resolution, roll, every trigger kind, a trigger delay, 64K samples), the traces and graticule (moved, zoomed
and scaled), two reference waveforms, the measurements, the 600 screen points and both frequency counters, the panel, the ADC's clocks, the
generator and the meter's lines are built and simulated, and TD places and routes them at 125 MHz ("Built so
far" below); nothing has been loaded into a scope. The rest is first thoughts (2026-12-16) on an EG4X20 design for the
core in [gateware-capabilities.md](gateware-capabilities.md) (64K samples on one channel, 32K on two). The plan is in
[gateware-plan.md](gateware-plan.md), the safety steps in [gateware.md](gateware.md).

## Built so far

| File in `gateware/rtl/` | Does |
|---|---|
| `fh_bench_top.v` | `fh_top` for the bench stages from 3 on: only the groups open so far are driven |
| `fh_top.v` | Pads, clock, reset (until 0.5 ms after the PLL locks) and the vendor wrappers around `fh_core.v` |
| `bus_slave.v` | The MCU's asynchronous bus into the 125 MHz domain |
| `sys_regs.v` | ID, version, build, status, scratch, the reload request, the hardware lock |
| `frame_port.v`, `frame_store.v`, `palette.v` | The MCU's frame into 38 ERAM9K blocks (one read port, the panel's first) and back out, and its colours |
| `shot.v` | The screen read back as stock's screenshot (`A0`-`A5`), without a buffer: each pixel made on demand from the frame store's MCU port, the palette and the trace layer, traces and graticule included, the next one ahead |
| `frame_reader.v` | The frame as a stream of RGB565 pixels with valid and ready: the interface a panel driver takes |
| `panel.v` | The panel's timing with the counts of stock's V8 image ([gateware-registers.md](gateware-registers.md#the-panels-timing)), at 125 MHz / 19 |
| `panel_port.v` | The panel's reset and the serial port to its setup registers, as V8's; which layers are shown |
| `board_out.v` | Backlight, buzzer, the probe compensation's 1 kHz |
| `meter_out.v` | The meter's lines as stock V8's: T14 from `AA` bit 1, T13 a 54 kHz wave while `AA` bit 0 is 1; open, with no reset (T13 low without the PLL's lock) |
| `adc_port.v`, `adc_phase.v`, `vendor/clock_out.v` | The ADC's data pads, its two clocks (off until the MCU unlocks, opens the ADC group and turns them on) and their phase, and a test pattern |
| `trigger.v`, `trig_step.v` | Every trigger kind on two levels with hysteresis, holdoff and AC coupling, on every sample, two a clock, and the crossing's place between two samples |
| `acquire.v` | One capture: decimation, peak detect, high resolution, roll, pre-trigger ring, a trigger delay of up to 16.7 M words (a counter, no memory), auto and forced triggers; keeps the last complete record shown in its half of the ring while the next fits the other |
| `record_mem.v`, `record_block.v`, `readout.v` | The record in all 16 ERAM32K blocks, and the MCU's way through it at the bus's full pace |
| `traces.v`, `trace_cols.v`, `trace_layer.v`, `trace_pixel.v` | The FPGA's own layer: each frame, 300 columns of each channel's span over a view of the shown record (start in 1/256 point, step in 1/65536, interpolated at the column edges, gain and position for each channel, a 3-pixel pen; roll's across the ring's end once written through) into a double-buffered store (4 ERAM9K), drawn under the MCU's frame with stock's graticule and colours; its read port serves the panel first and the read-back between. Two reference slots beside it (1 ERAM9K each): 300 column spans each, written by the MCU, drawn over the traces |
| `points.v` | The 600 screen points: each column's highest and lowest value's top byte per channel, taken where the column's span is formed, double-buffered as the column store (4 ERAM9K) so the MCU reads what the screen shows |
| `meas.v`, `meas_chan.v` | The measurements of each shown pass over its points in view: extremes, sums, sums of squares, rising edges, widths, rise and fall times, with levels from the last shown pass (four multipliers for the squares); published at once with a sequence count, read by an index and a data port |
| `freq.v` | A reciprocal frequency counter on each lane's live samples, at its FREQ_LEVEL with the trigger's hysteresis (12 counts at least), and a gate in milliseconds |
| `record_port.v` | The record's one read port, shared: readout goes first and is never held (two clocks in a row after RD_POS, then one a read), the trace drawer every clock readout leaves free; a word comes 3 clocks after its grant; readout's addresses wrap inside the shown record's half, the drawer's inside the one it took at its start |
| `gen.v` | The generator at stock's registers: a 48-bit DDS over the 8192 x 14 table (13 ERAM9K: TD packs 9 of the bits as 1K x 9), stock's square engine, pulse by comparison, the factor `5B` (one multiplier), the PWMs of `54` and `56`; the DAC at mid-scale whenever it doesn't play, clock or not |
| `vendor/pll_125.v`, `vendor/fpga_reboot.v` | The PLL, and the multi-boot cell (`rebootn` high from configuration on) |

Registers and the bus timing it needs: [gateware-registers.md](gateware-registers.md). Tests and builds:
[development.md](development.md#gateware).

| 2026-12-19 | LUTs (of 19,600) | Registers | Block RAM | Clock |
|---|---|---|---|---|
| TD 2026.2 SP1, routed at place seed 0, the median of build IDs 0000000, 1111111 and 2222222 | 11454 (58.4 %) | 10283 (52.5 %) | 61 of 64 ERAM9K, 16 of 16 ERAM32K; 15 multipliers | 127.5 MHz; 0.16 ns to spare at 125 MHz after 0.3 ns for jitter (0.12-0.23) |
| Yosys | 29028 (148.1 %) | 11514 (58.7 %) | 16 ERAM32K, 62 ERAM9K | no timing |

The trigger delay, the finer trace step and the counters' own levels (2026-12-18) added 238 LUTs and 252 registers in
TD. On the way the worst path moved by more than 1 ns from run to run, to 106.7 MHz at worst, as placement changed:
the panel's pins, the trigger's AC mean, the measurements' 10 % level, the trace engine's next point and the capture's
state. Each of those is now shorter (`panel.v`'s registered `tick`, `trigger.v`'s `d` kept shifted, `meas_chan.v`'s
`dqa`/`dqb`, `trace_cols.v`'s `kn_to`/`ke_to`, `acquire.v`'s `remain` holding POST from the start), with the benches'
results unchanged. Roll's view across the ring's end (later that day: a flag from `acquire.v`, START's point taken
modulo the ring in `trace_cols.v`) added 30 LUTs, and the meter's lines (`meter_out.v`, T13 and T14 in `fh_top`)
about 25.

The two reference slots (later that day) added 101 LUTs, 94 registers and 2 ERAM9K in TD. The worst path stayed in
the trigger (`trg_i`'s holdoff count to `pm1`), 0.29 ns to spare before and 0.20 after as placement moved; the slots'
logic is not among the ten worst. The tightest hold path is now the bus's write data into slot 1's memory, met by
0.024 ns: TD routes hold, but watch it if a later build reports a violation there.

The trigger's sequencer (later that day) decodes a clock ahead what depends only on the crossings, for both samples
and each value of the state bits they meet, and resolves holdoff last; the AC step's shift and FRAC's division each
lost a comparison. Its outputs are the same on every clock (a formal check of the sequencer against the old one, and
54 M clocks of both side by side). At place seeds 0-2 its worst path has 0.62, 0.55 and 0.38 ns to spare, against
0.44, 0.53 and 0.17 before (the same build ID); 80 registers more, 4 LUTs fewer. Built as committed (942a97a9, the
table): 0.64, 0.52 and 0.17, the last T2 reached through pulse width's candidate into holdoff. The image's worst path
is elsewhere now and moves with the seed and even the build ID: the frame store's read address, the trace columns'
multiplier inputs and points-left count, the capture's state. One build's summary is one sample
([learnings](learnings.md)).

The trace columns' worst paths (2026-12-19) ran into the multipliers' input registers, which TD packs into the DSP
column, so the logic before them ended at a fixed place: the span's three-way choice there read -1.44 ns in one build.
Now Q copies the span into the multipliers' registers, and E's heights go straight to the pen's rows (`up`, `down` take
position and height: one stage less); I applies the missing value's MAX16 or MIN16 and joins the points inside with
the last edge's value, so D compares two values; the engine's `need` is decided a clock ahead, from `k1` and `en`
(k + 1, e + stp) kept beside k and e; `frame_port.v` keeps addr + 1 for the store's 38 address inputs. Outputs are the
same on every clock: 150 M clocks of the old and the new `trace_cols` side by side, 4 M of `frame_port`, and a SAT
proof of the rows for every position and height. Built at seed 0 with build IDs 0000000, 1111111 and 2222222, the
worst path had +0.32, +0.33 and +0.15 ns at high effort (-1.44, +0.31 and -0.32 before) and +0.19, +0.27 and +0.33 at
TD's default (+0.19, +0.18 and +0.15 before); 70 LUTs and 37 registers more. `gw_build.py` places with seed 0 and
tries seeds 1-3 only while timing fails ([development.md](development.md#gateware)).

The panel, setup port and meter lines of stock's V8 image (2026-12-19, the table) cost 11 LUTs and 25 registers; the
three build IDs had 0.16, 0.12 and 0.23 ns to spare. Before the setup port's two compares were registered, they had
0.17, 0.26 and 0.30, but a fourth build ID missed at seed 0 (-1.38 ns) and 1 (-0.25): nets up to 86 % of the delay,
most of them in the screen read-back's graticule (`shot`'s `trace_pixel`), two in the setup port. Seed 2 met it.

Yosys picks its own block type for the frame store, so only TD's block figure counts. TD chose the pads itself, so the
timing will move with the real pin map.

TD runs at its own place and route defaults (effort medium and normal). From 2026-12-18 `build.tcl` set them high
(`set_param place effort high`, `place opt_timing high`, `route effort high`) because the routed speed
spread 120-131 MHz from run to run as placement moved; with the reference slots merged, the trigger's step chain gave
120.2 MHz at the defaults and 124.5 MHz with these. Measured again on 2026-12-19 over nine builds at seed 0 (the
design before the trace columns' retiming, one step of it and the result, each with build IDs 0000000, 1111111 and
2222222): high effort missed 125 MHz in three (-1.44 ns at worst, median +0.15) and TD's default in none (+0.11 at
worst, median +0.19), and place and route took about as long (60-120 s). So `build.tcl` went back to the defaults
on 2026-12-19, and the seed sweep catches a miss either way.

What differs from the first thoughts, and why:

- **The display keeps stock's indexes** (`01`, `02`, `49`, `C0`-`CC`) instead of `C0`-`DF`: Owon's bootloader and our
  resident loader use them whatever gateware runs.
- **One clock so far.** The frame is read at 125 MHz with a pace set by the panel driver, whose pixel clock is a register:
  6.58 MHz against stock's 6.49 (*likely*), 66.5 frames a second. A panel that needs its own clock would need the frame
  store's read side to cross into it.
- **The PLL's feedback stays inside it.** Through a clock output, TD warned of an unpredictable delay, and the clock's
  phase against the oscillator doesn't matter here.
- **One capture per start.** It does not arm itself again: the MCU has to read the record first anyway. Segments and averaging
  are not built, nor are the corrections of the ADC halves' offset and gain. Roll keeps the whole ring, with a count of
  words written, rather than a reading pointer.
- **Settings the capture can't do are refused**, with a status bit, rather than giving a record that looks right.
- **The sixteen memory blocks are written out one by one**, each with its own output register: left to TD as one memory, the
  choice among them sat in the read's own clock and missed 125 MHz by 0.8 ns.
- **The frame is 38 memories of 512 words, each with one write and one read port**, shared by the panel (first) and the
  MCU. Left to TD as one 19,200-word memory, with one or two read ports, it took the room of 22 more ERAM9K: beside the
  record no 43rd would place (2026-12-18). Split, 58 of 64 placed in a test copy.
- **The ADC's clocks** come from a PLL output of their own, moved in steps of 125 ps against ours (ADC_PHASE), and each half's
  data is taken on our rising or falling edge: stock steps its phase per unit too (`D0`). Which setting is clear of the data's
  change is for the board to show (stage 4).
- **An older draft** of the other triggers, segments, trace drawing, generator, counters and a panel driver is on branch
  `gateware-draft`: neither checked nor simulated, with other register indexes. A source of ideas, not to be merged.
- **No bitstream that must not be loaded.** TD places and times every top, but writes a bitstream only for one that drives no
  more than its bench stage allows ([constraints/README.md](../gateware/constraints/README.md)); `fh_top` drives everything.
- **Constraints TD ignores fail the build.** A false path from NE and NOE once cancelled the 15 ns limit to the data pads
  while the timing summary still said met (review, 2026-12-17), so `tools/gw_build.py` reads TD's constraint check too,
  and checks that the bus registers sit in the pads and the reload signal reaches the configuration logic.
- **Settled after the first review** (owner, 2026-12-17), in [gateware-registers.md](gateware-registers.md#rules-for-new-registers):
  three clocks of read latency, the hardware lock, the frame read back by the MCU, and the rules for new registers.
- **One frame buffer**, so a frame can tear while the MCU writes it. A second would need 38 more ERAM9K blocks; 3 are
  left.
- **References as column spans the MCU computes**, not samples the gateware scales: the firmware already draws R1-R4
  from 600 stored points (a reference keeps the screen readout of its save, not the record), so the gateware only needs
  what to paint. A slot is one ERAM9K of 300 {top, bottom} rows with no second bank (written only when a reference, its
  scale or the slots shown change), read at the column store's address in the same clock, and one more comparison and
  colour in `trace_pixel.v`: 101 LUTs. Drawn by the MCU alone (as under stock, where it works today) would have cost
  nothing in the FPGA, but puts the lines in the MCU's frame, which under ours carries only the UI, and reads every shown
  reference from the data flash at each redraw; the owner chose two in the gateware (2026-12-18). A third and fourth
  stay the MCU's.

## Repository layout

```
gateware/
  rtl/            our Verilog, one module per file
  rtl/vendor/     thin wrappers for Anlogic primitives (PLL, I/O delay, DDR), each with a simulation model
  sim/            run.py (lint and every testbench), tb/ (testbenches, the MCU bus), models/ (the vendor cells)
  constraints/    timing.sdc (timing_bus.sdc: fh_bus_top, timing_bench.sdc: fh_bench_top); pins.adc, the balls (README.md)
  build.tcl       TD batch flow (as in gateware.md)
tools/gw_build.py runs Yosys, and TD here or on a build host; reports to build/gateware/ (--top fh_bus_top: stage 2's
  bus-and-clock image, rtl/fh_bus_top.v and fh_bus_core.v, to build/gateware/fh_bus_top/)
```

- The build host and TD path come from the environment (`FREEHDS_TD_HOST`, `FREEHDS_TD_DIR`), never from the repo.
- Plain Verilog that TD, Yosys, Icarus and Verilator all accept (benches too: `run.py --sim verilator`); block RAM by
  inference, checked in TD's area report. Keeping
  vendor primitives behind wrappers leaves a path to an open flow if one appears for EAGLE.
- The BUILD registers carry the git hash; a rebuild must give the same `.bin` apart from it. Our `.bin`
  is a release artifact like `app.bin`, built from the tag; Owon's never enters git.

## PLL settings

TD's PLL wizard needs its graphical window, which the build host has no display for, so it was not run. Its output is
in many public projects, though: about 50 different EG4 PLLs read on 2026-12-17, plus two that come with TD. The five loop filter values
follow from the frequency at the phase detector, and nearly every recent one agrees:

| At the phase detector | GMC, ICP, KVCO, LPF C, LPF R | Seen with a total factor of |
|---|---|---|
| 10 to 17 MHz | 0, 9, 2, 2, 8 | 36 to 100 |
| 24 and 25 MHz | 2, 9, 2, 1, 8 | 21 to 100 |
| 50 MHz | 4, 13, 4, 1, 4 | 16 to 24 |

- **Main gateware:** 10 MHz times 100 is in that list exactly (`0, 9, 2, 2, 8`). The values used before were those for 24 MHz.
- **Mapping gateware:** the oscillator's 203 to 377 MHz are now divided by 16, so 13 to 24 MHz times 32, where 12 MHz times
  36 is the nearest seen. It was 51 to 94 MHz times 8, which no example covers.

Whether the PLL locks is checked on the board: our gateware shows it in STATUS, and without it the mapping one never answers.

## Clocks

- The 10 MHz oscillator feeds a PLL: 125 MHz for the logic, and a second 125 MHz output for the ADC's two clock balls, moved
  by the PLL's dynamic phase shift (built). The step clock is the PLL's own output 0, which reaches it over local routing only:
  `adc_phase.v` holds direction and step still for clocks around each edge, and `gw_build.py` accepts that one warning.
- The LCD pixel clock is divided from the 125 MHz clock (19 clocks, 6.58 MHz; stock passes a PLL output of 6.49 MHz straight
  through), so the frame store and the panel share one clock.
- The MCU bus is asynchronous; its strobes are sampled in the 125 MHz domain (built). Stock's timings, which the
  firmware sets too, leave room: [gateware-registers.md](gateware-registers.md#bus-timing).
- Few clock domains: sample/logic (which also clocks the panel), the ADC's stepped clock, reached only through
  `clock_out.v`'s two registers, and the JTAG/configuration logic that is the chip's own.

## Two lanes everywhere

The ADC gives two 8-bit samples per 125 MHz clock: CH1 and CH2, or in one-channel mode the two interleaved halves
of CH1 (250 MS/s). Treat that as two lanes, A and B, through the whole datapath: correction, decimation, trigger and
memory always handle two samples per clock, and only the meaning changes. One datapath, no separate 250 MS/s path.

## Record memory

- **All 16 ERAM32K blocks as one 32K x 16 memory**: lane A in the low byte, lane B in the high byte. That is
  exactly 64K samples on one channel or 32K per channel, with no other user of those blocks.
- **The ERAM9K blocks for everything else**: the UI frame (38; the panel has no memory of its own), generator tables, FIFOs.
- Ring buffer with the pre-trigger count; the trigger's address and its sub-sample fraction are kept for the readout.
- Decimation writes less often; peak detect writes min/max pairs in the two lanes (half the time span).
- Segments split the address space into N equal parts, each with a trigger timestamp from a free-running counter.

## Trigger

- Each channel gets two thresholds with hysteresis. Crossings give events, which drive a small sequencer: counters
  and comparisons against set times. That one engine covers pulse width, runt, window, slope, timeout, holdoff and
  Nth edge, instead of a separate circuit per type.
- Two lanes means two comparisons per clock in one-channel mode, so a crossing is found to 4 ns before interpolation.
- Sub-sample position: a linear interpolation between the two samples around the crossing, by a small pipelined
  divider (one trigger per capture, so it may take a few clocks). The fraction goes to the readout, and the firmware
  or the trace renderer shifts by it.
- A delay past the record (built, ACQ_DELAY): record words counted after the trigger's before POST's, the ring written
  all the while, so it is one counter and means the same at every DIV; the trigger's word is PRE - DELAY of the record.

## Vertical scaling

Built and simulated on 2026-12-17 (`front_end.v`, `vertical.v`), after stock's traced logic, so a value of this unit's calibration
record does the same in both. A range is three things in a row, for either channel:

| Step | What | Values |
|---|---|---|
| Attenuator | a relay before the amplifier, one line a channel | off to 200 mV/div, on from 500 mV/div |
| Gain code | three lines a channel | five codes, used twice: 10-200 mV and 500 mV-10 V |
| Trim | a multiplication of the samples, **in the FPGA** | about 944 / 1024; one for each half of the ADC |

- **The samples' way:** plus the offset, clipped, times trim / 1024 rounded down, then the capture and the trigger. With GND
  the position's value takes the sample's place: stock has no line for GND.
- **Resolution:** 25 of the ADC's counts are a division. The trim takes 8 % of the range and adds no noise, only rounding;
  high resolution (built) sums the rounded 8-bit samples; keeping the product's fraction, which stock drops, is not done.
- **The attenuator lines are plain levels**, and nothing of stock's holds or times them but the firmware's writes. What the board
  makes of a level is open (a held coil, or a pulse from each edge for a latching relay), so ours suits both: the lines keep
  their level through lock, reset and a lost clock, change only on a write that names the channel, and not more often than every 100 ms.
  **A reload is the exception:** while the FPGA configures, every ball has a weak pull-up, and afterwards both lines are 0. As after
  power-on, the firmware writes FE_ATT then.

## Front end and safety in hardware

- The attenuator's lines, the generator's state at reset and the lock: [gateware-plan.md](gateware-plan.md#safety).
- EXMC data lines are driven only while chip select and read strobe are both asserted.
- The configuration balls (SPI1, PROGRAMN, INITN, DONE) and JTAG stay untouched.
- `fh_top` has a port on every other ball stock's gateware uses, in stock's direction (`tests/test_gw_pins.py`): one
  left out would take TD's pull-up instead of stock's level. The meter's two are open as stock's, outside the lock
  ([gateware-registers.md](gateware-registers.md#the-meters-lines)).
- Optionally: if the MCU stops accessing the FPGA for some seconds, the generator output turns off.

## MCU interface

Keep stock's mapping (`0x60000000 + (index << 17)`, 256 registers of 16 bits) so the firmware's bus setup stays as
it is; the contents are new, except that the display's first registers and the generator's stay at stock's indexes
("Built so far"):

| Indexes | Block |
|---|---|
| `00`-`0F` | System: ID (`FH` `DS`), version, build hash, status, scratch, reboot (`rebootn` with an address) |
| `10`-`2F` | Acquisition: rate, mode, depth, pre-trigger, segments, start/stop, status |
| `30`-`4F` (but `49`) | Trigger: sources, thresholds, sequencer times, sweep, force; trigger address and fraction |
| `50`-`6F` | Front end: DACs, relays, coupling, gain, interleave corrections; the generator's `54`, `56`, `5B` |
| `70`-`7F` | Readout: start address, count, and a data port that gives two samples per read and moves on by itself |
| `80`-`90` | Generator, at stock's indexes (`8F` ours), and `B8` |
| `91`-`9F`, `A6`-`BF` (but `AA`, `AB`, `AD`, `B8`) | Measurements, the 600 screen points and the counters (`91`-`97` built) |
| `C0`-`DF` | Display: palette, trace view; at stock's indexes `A0`-`A5` (screen read-back), `01`, `02` (frame port), `03` (layers), `49` (ready), `AA` (the meter's lines), `AB` (buzzer), `AD` (backlight), `FC` (panel setup) |
| `E0`-`FF` | Debug and spare |

- **Settings are staged and applied together** by one write (stock's `10` works that way), so a capture never sees
  half a change.
- **Data ports read from one address**, so the MCU's DMA can copy a record straight into RAM (memory to memory,
  source fixed): a 64K record in about 5 ms without the CPU.
- **An interrupt line to the MCU** would save polling for triggers and readout: only if the pin map finds a spare
  connection.
- The firmware reads the ID first and picks the stock or the own driver, so a fallback to Owon's golden image still
  gives a working scope.

## Display

- The panel has no memory of its own (traced 2026-12-17), so the MCU's 4-bpp frame lives in 38 ERAM9K blocks, written through the frame
  port and read out at the panel's timing, with the palette applied on the way.
- Traces: per display column, min and max from the record into a small column buffer, drawn as vertical spans during
  scan-out under the UI frame (pixel value 0 stays transparent, as now). Persistence later, if its RAM is worth it.

## Generator

Built (2026-12-18, `gen.v`, [gateware-registers.md](gateware-registers.md)): stock's registers and meanings, so stock's
driver works unchanged; a 48-bit phase accumulator over stock's 8192 x 14 table in 13 ERAM9K; stock's square engine and
pulse by comparing the phase; `5B` as a factor about mid-scale; `54` and `56` as stock's PWMs. Off is mid-scale, stock's
level. Later: modulation, sweep and burst as inputs to phase, frequency and amplitude; if the ERAM9K run short, a
quarter-wave sine plus a smaller arbitrary table (the plan's budget).

## Simulation before hardware

- Models: the MCU bus (register writes and reads with EXMC timing), the ADC (sine, square, noise, an interleave
  mismatch), the DAC (captures codes), the LCD (turns scan-out into PNG files).
- Each block gets a testbench with a reference model; a top-level test replays a firmware register sequence.
- A Verilator model of the core behind FreeHDS's host tests, as `tools/re/fpgaemu.py` stands in for stock's, so the
  firmware's new driver is tested before any hardware: built 2026-12-18 (`gateware/sim/host/`,
  [gateware-firmware.md](gateware-firmware.md#the-host-harness-step-2)).

## Open questions

| Question | Matters for |
|---|---|
| A spare MCU-FPGA line for an interrupt, or PROGRAMN | Polling, image switching |
| How short the EXMC timings may go on the board (simulation: [gateware-registers.md](gateware-registers.md#bus-timing)) | Readout speed |
| MXT2088 S1, S2, DFS wiring | Data format and interleave modes |
