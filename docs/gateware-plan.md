# Gateware plan: the full design first, then the scope

Written 2026-12-17 (owner: build the whole design before the hardware work, instead of block by block on the scope). It replaces
the phases that stood in [gateware.md](gateware.md), which keeps the facts, the flash procedure and the decisions. Blocks and
structure: [gateware-design.md](gateware-design.md); what each feature is worth: [gateware-capabilities.md](gateware-capabilities.md).

**Goal:** one image that does all FreeHDS uses stock's for, with 64K samples, better triggers and a better generator, with
firmware that runs on stock's gateware or ours. All of it is written, simulated and timed before any of it is loaded; on the
scope it is unlocked part by part. Reviewed by Fable on 2026-12-17 before the work began; this text has its changes.

**Why this order now:** the old plan went step by step because nobody knew what the balls did. Stock's image has since been
traced ([gateware-tracing.md](gateware-tracing.md)), so nearly everything can be written against known signals.

## What it rests on

| Assumption | Evidence | Checked by |
|---|---|---|
| Stock's V8 image is the reference (owner, 2026-12-19; V6.1.0 before) | The HDS25S's, the HDS242S's and the HDS272S V8.8.2 package's are the same file; all balls, directions and the bus are as in V6.1.0, and [where the two differ](gateware-tracing.md#v8-against-v610) we follow V8 | done: the unit's own backup, read on 2026-12-19 (stage 1.3) |
| The bus order | traced; 106 of 108 registers fit | the mapping gateware (stage 1) |
| The ADC's bits, format and clocks | traced; the edge its data is clear of is open | a slow ramp and a known signal (stages 4 and 5) |

## In the first full image, and not

| In | Left out, for a later image |
|---|---|
| Panel, backlight, buzzer, probe compensation, meter lines | Persistence |
| Front end: gain, coupling (GND too), attenuator, bandwidth limit, positions, trims, clip limits, ADC clock phase | Live decoding and serial triggers (the MCU decodes the record) |
| Capture up to 64K, peak detect, high resolution (with its own record format), roll | Segments, averaging in the FPGA |
| Triggers: edge with DC or AC coupling, pulse width, runt, window, slope, timeout, holdoff, Nth edge | Lock-in for the Bode plot, digital filters |
| Traces, graticule and its colour, stopped record moved and rescaled, reference traces, the 600 screen points and the composed screenshot for the MCU | Intensity grading |
| Measurements FreeHDS shows, both frequency counters | Statistics in the FPGA, histograms |
| Generator: sine, square, ramp, pulse, arbitrary as now | AM, FM, PM, sweeps and bursts: after parity works on the scope |
| | FFT: never, the panel does it (owner, 2026-12-17) |

**Run mode draws the last complete record** (owner, 2026-12-18): a capture that fits half the ring writes the other
half, so readout and the traces never see one half-written; with persistence, a later image may draw every capture as
Keysight does.

**Budget:** below 75 % of the LUTs, 125 MHz with 0.3 ns for jitter, all 16 ERAM32K for the record. ERAM9K is the tight one:

| ERAM9K, of 64 | Blocks |
|---|---|
| The MCU's frame | 38 |
| Generator table, 8192 x 14 as now | 13 (built: TD packs it) |
| Trace columns | 4 (built) |
| The 600 screen points | 4 (built) |
| Reference traces | 2 (built) |
| FIFOs | 0-2 |
| **Sum** | **61-63** |

Settled (2026-12-18): as one 19,200-word memory the frame store took the room of 22 more ERAM9K; split into 38 memories
of 512 words with one read port, it leaves 22 free (58 of 64 placed in a test copy). With the generator built, 55 of
64 were used; with the 600 screen points, 59; with the two reference slots, 61, which leaves 3 for FIFOs.
If it doesn't fit, the reference traces go first (the MCU can draw them), then the generator's table shrinks to a quarter sine
plus 4K arbitrary points. The timing margin never gives.

## Work before the hardware

Each package ends with: testbenches passing, TD routed at 125 MHz with the balls of the draft pin file, registers documented,
a commit. 0 comes first. A and B come next; C before D; E at any time after 0; F grows along with them.

| # | Package | Contents | Done when |
|---|---|---|---|
| 0 | **Stock's numbers and the real pins** | From the traced image: the panel's whole line and frame counts, sync widths, the setup port's bit format and start, the reset; each output's level after configuration and at reset; where `5B` and `D0` end. The draft pin file, and today's design timed with it. What isn't found within a day's work becomes a measurement of stage 1 | a table in `gateware-tracing.md`, each value with how it was found or the measurement that will give it; timing with the real balls known |
| A | **Panel and system outputs** | `panel.v` for the placeholder: timing, data enable, setup port, reset that comes by itself (the loader never writes `F8`); layers, backlight, buzzer, probe compensation, screenshot read-back | a panel model with stock's numbers rebuilds the picture pixel by pixel; the loader's own register writes, replayed, give its screen |
| B | **Front end and ADC** | gain, coupling, attenuator, bandwidth, position PWMs, trims, clip limits. The ADC's clocks from PLL outputs of their own with phase steps, the sampling edge selectable for each half | each ball's level equals stock's traced logic for this unit's stored values; safe with the clock stopped (below) |
| C | **Capture and triggers** | high resolution, roll, AC coupling, two thresholds and a sequencer for the timed triggers, holdoff; the record's read port shared by drawing and readout | random captures against the Python model, with both readers busy |
| D | **Traces and measurements** | columns of minimum and maximum, interpolation, graticule, move and rescale when stopped, references, 600 points, measurement registers, counters | pictures and numbers equal to a reference model's |
| E | **Generator** | phase accumulator, table, square and pulse by comparison, `5B`, `54` and `56` with stock's transfer, output off | codes equal to stock's traced logic for this unit's stored values; off whenever not enabled |
| F | **Firmware** ([gateware-firmware.md](gateware-firmware.md)) | a cut at `scope.h` and `gen.h`: stock's driver behind it unchanged, ours beside it; the ID registers choose at boot. **14.3 KB of fast flash is free** with both drivers hot (step 3, 2026-12-18: ours is 4.2 KB; 18.8 KB after the cut); stock's driver goes cold only if that runs out | on stock's the register trace is identical (`tools/regtrace.py`); on ours the host tests drive the simulated gateware (Verilator) through the same interface (the harness: step 2, 2026-12-18) |
| G | **Whole image** | all blocks, timing, resources | TD's I/O report equals the table ball by ball: direction, standard, drive; every register has the intended value before the first clock |

**This unit's calibration record is the only copy and stays as it is.** It holds values for stock's transfer (`50`, `51`, `54`,
`56` as PWM counts, `59`, `5A`, `5B`, `B2`, `B3`), so ours must turn the same value into the same output.

**Done so far** (2026-12-17): package 0: stock's numbers are in [gateware-tracing.md](gateware-tracing.md#stocks-numbers), with what stage 1
has to measure, and the design meets 125 MHz with the traced balls. Package A: panel, backlight, buzzer and probe output, checked by
a panel model with stock's counts that gets the loader's own register writes. Of B: the front end's lines, the samples'
scaling, the ADC's clock phase in 125 ps steps and the sampling edge of each half, simulated; their safe levels, 0, are
stock's, and stock's traced logic gives the same gain and coupling balls for all of its values of `58` and `29`
(`stockfront.py`, 2026-12-18; `2A` and `2E` sit in pad registers, which take the right data bits on one write clock
each, *likely* their strobes, but can't be run). Package C: every trigger kind, holdoff and AC trigger coupling, high resolution and roll, checked against the
Python model clock by clock, and the record's read port shared, a second reader busy throughout. Of D: the traces and
graticule with stock's geometry (fitted to its real screenshots), a view of the record moved, zoomed in or out and
scaled for each channel, interpolated between points, and run mode drawing only complete records (a capture waits
for the pass reading its half, so captures back to back still let every pass show); pixel by pixel against
a Python model; the composed screen read back at stock's `A0`-`A5`, so the firmware's screenshot code works unchanged;
the measurements of each shown pass, the 600 screen points that change with the screen and both reciprocal frequency
counters on the live samples (2026-12-18), the first two against the Python model for every picture, the counters on
signals of known frequency. The two reference slots (2026-12-18), drawn over the traces under the MCU's frame, against a
model too, so package D is done; the firmware loads them from R1-R4 ([gateware-firmware.md](gateware-firmware.md#references)).
Package E: the generator at stock's registers, so `src/gen.c` drives it unchanged: the DDS over the 8192 x 14 table,
stock's square engine (its 125 MHz / 2f less 10 holds), pulse by comparison, `5B` as a factor, and `54` and `56` with
stock's traced PWM, so this unit's stored values give stock's duty; every DAC code checked against a Python model,
mid-scale whenever the output doesn't play, the clock stopped included. `5B`'s exact bits wait for stage 7.
The firmware's side comes with F. Of G (2026-12-19), the checks that need no pin file, so the full image is ready
once stage 1 gives `pins.adc`: `run.py start` reads every register from configuration, with no write, against its
Reset in [gateware-registers.md](gateware-registers.md) (105 with a value, all equal), and judges every output ball's
levels against stock's (`stock-levels.csv`): all equal but three accepted, each with its reason in
`start_model.py`: the panel's pixel data (the frame store's contents aren't set by configuration), and J14 and K12,
where the trace disagrees with itself (stage 1 watches them). Every TD build holds `route.area` against stock's
balls, directions, standards, drives, pulls and slews, and the bitstream too once there is one; it passes with the
traced balls. Each build writes `summary.json` (resources, slack, seed, build ID, commit). Left for G: the same checks
with `pins.adc`, and its bitstream read back ([gateware-bench.md](gateware-bench.md) stage 3). Roll's display
crosses the ring's end once the ring has been written through
(2026-12-18: the trace pass takes its points modulo the ring; [gateware-firmware.md](gateware-firmware.md)).

Branch `gateware-draft` has an untested first version of most of A to E with other indexes: read it for ideas, then write each
block new against its testbench.

## Safety

- **An image drives only the groups that have passed their stage and the one under test** (owner, 2026-12-19). `build.tcl` writes a
  bitstream only with `constraints/pins.adc` and for a top that `gw_build.py`'s `TOPS` gives a bench stage: `fh_bus_top`
  (stage 2) and `fh_bench_top` (from 3 on: the full design, its groups opened one stage at a time, the others inputs with stock's
  pulls). `fh_top` drives every group, so it gets none.
- **One image for stages 5 to 7** (owner, 2026-12-19: fewer builds and waits between stages): `fh_bench_top` then drives every group, the
  relays, the ADC's routing and the generator too. The groups not yet under test are shut by the lock, so the gateware drives them at stock's
  levels after configuration, and the bench firmware's `BENCH_GROUPS` opens one at a time. What is given up: those balls are
  driven, not just pulled, before their stage; `tb_top` checks that the generator's never move while shut.
  `tools/gw_build.py` refuses a port without a ball and a ball that stock doesn't drive that way.
- **A ball is driven only if stock's image on this unit drives it**, with the same standard, and for the same purpose.
- **The lock has a bit for each group:** panel, ADC, front end, generator. The meter's lines are no group (2026-12-18): they
  keep stock's `AA` and its gated T13 from configuration, so meter.c works unchanged, and no current path is
  among them ([gateware-registers.md](gateware-registers.md#the-meters-lines)). Shut, at every reset and while the PLL isn't
  locked, it **forces** the group's outputs to their safe levels without needing a clock; blocking writes, as built so far, is
  not enough. Every output register has the same level as its initial value. Testbenches stop the clock from configuration on, and
  in mid-run.
- **Exception: the panel group opens by itself** in images from stage 3 on, as Owon's bootloader and our resident loader
  draw without knowing a lock.
- **The firmware shuts the lock** before it hands over to the loader, and on a fault.
- **Safe levels** are the ones stock's image gives each ball after configuration (package 0), generator off.
- **The attenuator:** K3 and C3 are plain levels written by `2A`; `AE`/`7F` only act on the capture's logic, so there is no pulse for
  ours to make (traced 2026-12-17). Ours changes the two lines only on a write that names the channel, at most every 100 ms, never at
  lock, reset or a lost clock ([gateware-design.md](gateware-design.md#vertical-scaling)). Stage 1 compares the supply current at 200
  and 500 mV/div: is a coil held?
- **Stock stays the golden image**, and the way back is proven before ours is written ([gateware.md](gateware.md)).
- **Through stage 5 nothing is connected** to the inputs, the generator or the meter jacks, unless a step says so. Stop if the scope
  draws more current than with stock's gateware.

## On the scope

Every stage's commands, expected output, stop conditions and measurements: [gateware-bench.md](gateware-bench.md).

| Stage | Do | Goes on when |
|---|---|---|
| 1 | The steps of "When the hardware arrives" in [gateware.md](gateware.md#when-the-hardware-arrives): backup, its FPGA image traced, golden copy, way back proven, pins mapped. A baseline under stock: every range and coupling with a known signal, the generator read by the scope itself, current drawn, a cold start into the loader (does the panel show without `F8`?), and package 0's open measurements | table, trace and mapping agree; then `pins.adc` is made |
| 2 | **A small image: bus and clock balls only** (`fh_bus_top`; every other ball stock uses an input with the pull of stock's level there), read back first with `fpgaio.py` and `trace.py`. One run of seconds (`gw_bench.py stage2`): IDs, bus test, then the ADC port's own count through `ADC_LIVE` (the MXT2088 has no test pattern; frame memory and the pattern through the record wait for stage 3's full image), reload back to stock | the read-back equals the table; no error in ten million accesses |
| 3 | The full design (`fh_bench_top`), read back the same way, driving only the bus and the panel; then the buzzer, probe compensation and meter lines | FreeHDS's screens stand still and have the right colours |
| 4 | ADC group: clocks on, phase and edge swept on a slow ramp | bit order right; no jump in 10 million samples over a wide part of the sweep |
| 5 | Front end, one line at a time, the attenuator last; the attenuator lines' level from configuration to the first FE_ATT write, booted at 200 and 500 mV/div | each range and coupling reads as in the baseline; the relay doesn't move before that write |
| 6 | Capture, triggers, traces, measurements | the host tests that need a scope pass |
| 7 | Generator, first with nothing connected | amplitude, offset and frequency as in the baseline |

## Owner's decisions

| Question | Needed before |
|---|---|
| **E6 while the generator's group is shut.** Built: low, stock's level after configuration (Safety above). Stock's firmware means 1 by "off" (`B8`), and E6 is 1 under stock whenever the output is off after boot. What E6 switches is unknown. Stock's firmware writes `B8` = 1 as its first FPGA write, which argues against low; and E6 is the one generator line that still acts if the clock is lost | stage 7 |
| **Gen Out while the group is shut.** `56`'s PWM is then 0, as at stock's power-on, which gave about +3.5 V DC at Gen Out (`src/gen.c`). Under stock it keeps its 0 V code through the loader; ours drops it when the firmware shuts the lock before a hand-over. Keeping `56` running while shut would go against the Safety rule above (shut means the levels after configuration). It starts with the first full image (stage 3), not stage 7, and comes back at every hand-over and fault | stage 3 |
| **The DAC when the clock is lost.** The pads go to `2000` at once, but the DAC latches only on a clock edge: if the PLL's output stops with its lock (as the simulation's model assumes), the DAC keeps its last code. Whether the real PLL drops lock and stops when the 10 MHz stops, and on which edge the DAC latches, only the board shows | stage 7 |
| **The relay rule** in AGENTS.md is written for stock's registers (`AE`, `7F`, 400 ms) and takes them for the coils. Ours has no such pulse. Decided (below): FE_ATT is written once after a reload, to the stored ranges, and otherwise only on a range change. Stage 5 checks that the lines' level between configuration and that first write does not move the relay | stage 5 |

**Decided** (owner, 2026-12-18 unless dated):

- An output's ball counts as confirmed when the trace of the unit's own image names it (2026-12-19), with the rule that an
  image drives only the groups that passed and the one under test (Safety above). What this leaves: a ball whose purpose,
  level or timing we have wrong shows only in how the scope behaves.
- No temperature tests, no probing on the board, no JTAG (2026-12-19). In their place: what an image can drive is proven from its
  bitstream, its first run is seconds long and ends by itself, and groups open one at a time. J4 and G3 (they route
  the inputs to the ADC's halves) and the relays are driven from stage 5's image on, at stock's levels, each checked through the scope's
  own behaviour, one after the other, in the one image for stages 5 to 7 (owner, 2026-12-19; [gateware-bench.md](gateware-bench.md) stage 5).
- The generator's codes are stock's. (`5B` = `FFFF` was taken to wrap by half scale, as stock's seemed to; the tracing
  simulator had a carry wrong. Neither stock's nor ours wraps, 2026-12-19.)
- No supply current is measured (no meter fits the USB line): what a first power-up of ours rests on is in
  [gateware-bench.md](gateware-bench.md), rule 5.
- Gen Out at about +3.5 V while the generator's group is shut is accepted at the bench, with nothing connected to it
  until stage 7; stage 7 finds `56`'s code for 0 V, and the gateware holds it while shut before any release runs ours.
- Stage 4 uses the position DAC and the compensation output (no external generator); the stock-against-ours
  tolerances are 0.2 division, 3 % and 0.5 % until stage 1's repeated runs give tighter ones.
- Segmented capture is the first feature after stage 6 has proven capture on the board; reference traces stay at
  two, in the spare ERAM9K (more, if ever wanted, drawn by the MCU in the UI layer).
- If stage 1 finds that the FPGA doesn't fall back on golden, the work goes on: the MCU rewriting the FPGA's flash
  (proven in stage 1) is the way back; no JTAG rescue on the bench for now.
- The gateware's VERSION stays `0001` until an image is first loaded onto a unit; from then every image that changes a
  register's behaviour raises it.
- The attenuator holds its state at boot: never a safe range first. `scope_hw_fh.c` takes the lines as they read
  back and writes FE_ATT once, after the stored settings are in (`scope_settled`), only for a channel whose line
  differs; otherwise only when the user changes a range (`test_gw_scope` boots through `main.c`'s order: none at
  200 mV/div, one at 500). Stage 5 checks that the lines' level between configuration and that write does not move the relay.
- The frequency counters follow the trigger level, not the measurements' levels of the screen: FREQ_LEVEL holds each
  lane's level (the source's as the trigger's, the other channel its own), with TRG_HYST, 12 counts at least.
- Stop never blocks the main loop: a Stop over a capture that writes over the record shown waits for it (`WAIT`), also
  for one armed past its time (Normal, Single) or triggered late, and a second Stop stops at once; this replaced a Stop
  past its time stopping at once ([gateware-firmware.md](gateware-firmware.md) step 5). Confirmed 2026-12-19.

**Provisional choices, to confirm** (made for the owner by the coordinating agent on 2026-12-18 and 12-19, and
labelled "provisional, <date>: chosen for the owner, to confirm" where the code and docs give them; each stands until
the owner says otherwise):

- A change of acquisition mode, a screen change, and Auto Setup or self calibration ending on a scope stopped or
  stopping, stop at once without waiting.
- Under stock's gateware a stored Hi-res, a record longer than 8K and the trigger kinds' block are kept, not applied
  and not saved back; `ACQ:TYPE HRES` answers `-241` there.
- The decoders and CSV saves take a long record's first 8000 values, `WAV:MEAS?` a window's first 8000, Span Record
  the 8000 the screen shows; references take the screen readout.
- With the trace layer off (a Single armed) the MCU draws every shown reference on its frame.
- The runt has no width condition: `TRIG:MODE RUNT` is taken at any condition, a `TRIG:WHEN` other than `ANY` while
  Runt is set is `-221`, and its page has no When or times.
- Auto Setup from another trigger kind sets Edge, rising (OpenOSC's), keeps it on success and gives the kind back
  otherwise.
- A trigger kind other than Edge takes triggered records at the timebases that would roll (OpenOSC's); Edge rolls.
- Stage 4's code sweep steps FE_POS only just past the ADC's end codes, not its whole 0-30000, and its build opens the
  ADC's and the front end's lines (`-DBENCH_GROUPS=0x06`: the attenuators stay shut)
  ([gateware-bench.md](gateware-bench.md)).
