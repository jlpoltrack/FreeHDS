# Gateware plan: the full design first, then the scope

Written 2026-12-17 (owner: build the whole design before the hardware work, instead of block by block on the scope). It replaces
the phases that stood in [gateware.md](gateware.md), which keeps the facts, the flash procedure and the decisions. Blocks and
structure: [gateware-design.md](gateware-design.md); what each feature is worth: [gateware-capabilities.md](gateware-capabilities.md).

**Goal:** one image that does all FreeHDS uses stock's for, with 64K samples, better triggers and a better generator, with
firmware that runs on stock's gateware or ours. All of it is written, simulated and timed before it is loaded once; on the
scope it is unlocked part by part.

**Why this order now:** the old plan went step by step because nobody knew what the balls did. Stock's image has since been
traced ([gateware-tracing.md](gateware-tracing.md)), so nearly everything can be written against known signals.

## What it rests on

| Assumption | Evidence | Checked by |
|---|---|---|
| The unit's V8 image uses the balls as V6.1.0's does (owner, 2026-12-17: assume so) | Seven different 242/272 images up to V6.1.0 agree. The V8 image is a different file: it ends at `0xB5425`, V6.1.0's at `0xB47EB`, and no image here has the hash of the unit's flash, which equals the HDS272S V8.8.2 package's | `fpgaio.py` and `trace.py` on the unit's own backup, before anything of ours is loaded (stage 1) |
| The bus order | traced; 106 of 108 registers fit | the mapping gateware (stage 1) |
| The ADC's bits, format and clocks | traced; its clock edge is open | the test pattern first, then a known signal (stage 4) |

## In the first full image, and not

| In | Left out, for a later image |
|---|---|
| Panel, backlight, buzzer, probe compensation, meter lines | Persistence |
| Front end: gain, coupling, attenuator, bandwidth limit, positions, trims | Live decoding and serial triggers (the MCU decodes the record) |
| Capture up to 64K, peak detect, high resolution, roll | Segments, averaging in the FPGA |
| Triggers: edge, pulse width, runt, window, slope, timeout, holdoff, Nth edge | Lock-in for the Bode plot, digital filters |
| Traces, graticule, stopped-record zoom, reference traces | Intensity grading |
| Measurements FreeHDS shows, both frequency counters | Statistics in the FPGA, histograms |
| Generator: sine, square, ramp, pulse, arbitrary as now | AM, FM, PM, sweeps and bursts: after parity works on the scope |
| | FFT: never, the panel does it (owner, 2026-12-17) |

Budget: below 75 % of the LUTs, 125 MHz with 0.3 ns for jitter, all 16 ERAM32K for the record, and 64 ERAM9K of which the
frame takes 38. If it doesn't fit, features leave from the bottom of the list, never the timing margin.

## Work before the hardware

Each package ends with: testbenches passing, TD routed at 125 MHz with the pins of the draft pin file, registers documented,
a commit. 0 comes first; A to E don't wait for each other except where said; F grows along with them.

| # | Package | Contents | Done when |
|---|---|---|---|
| 0 | **Stock's numbers** | From the traced image: the panel's whole line and frame counts, its sync widths, the setup port's bit format and its start, the reset's timing; where `AE`, `7F`, `59`, `5A`, `5B` go (no ball found for any of them yet); the PLL's clocks, learned from designs of our own with other PLL settings | a table in `gateware-tracing.md`, each value with how it was found |
| A | **Panel and system outputs** | `panel.v` for the placeholder: timing, data enable, setup port, reset; layers `03`, backlight, buzzer, probe compensation. At stock's indexes, outside the lock: the bootloader and the resident loader use them | a panel model rebuilds the picture pixel by pixel; the loader's own register sequence, replayed, gives its screen |
| B | **Front end** | gain, coupling, attenuator, bandwidth, position PWMs, trims as digital gain and offset per ADC half. Behind the lock; safe levels at reset | every output at its safe level through reset, lock and an MCU that stops; the attenuator's sequence equals stock's as `test_scope_vdiv` holds it |
| C | **Capture and triggers** | high resolution, roll, two thresholds with a sequencer for the timed triggers, holdoff | random captures against the Python model, as for the edge trigger |
| D | **Traces and measurements** (after C) | columns of minimum and maximum, interpolation, graticule, zoom of a stopped record, references, measurement registers, counters | pictures and numbers equal to a reference model's |
| E | **Generator** | phase accumulator, table, square and pulse by comparison, amplitude, offset, output off | codes equal to a model's; output off from reset until enabled |
| F | **Firmware** | a driver interface between the scope code and the registers, stock's driver moved behind it unchanged, ours beside it; the ID registers choose at boot | on stock's the register trace is identical (`tools/regtrace.py`); on ours the host tests drive the simulated gateware (Verilator) through the same interface |
| G | **Whole image** | all blocks, draft pin file, timing; the routed image read back with `fpgaio.py` and `trace.py` | every ball has the direction, standard and source the table says; no ball driven that stock doesn't drive |

Branch `gateware-draft` has an untested first version of most of A to E with other indexes: read it for ideas, then write each
block new against its testbench.

## Safety

- **The draft pin file can't become a bitstream.** It is `constraints/pins-traced.adc`, used for placement and timing.
  `build.tcl` writes a bitstream only with `constraints/pins.adc`, which comes from stage 1 (AGENTS.md).
- **A ball is driven only if stock's image on this unit drives it**, with the same standard, and for the same purpose.
- **The lock** stays shut until the firmware opens it: relays, gains, DACs, generator, ADC power and clocks, meter lines.
  Panel, backlight and buzzer work without it.
- **At reset and whenever locked:** generator off as stock's `B8` = 1 gives it, its DAC at 0, attenuator lines as
  they were found to rest, positions in the middle.
- **Stock stays the golden image**, and the way back is proven before ours is written ([gateware.md](gateware.md)).

## On the scope

| Stage | Do | Goes on when |
|---|---|---|
| 1 | The steps of "When the hardware arrives" in [gateware.md](gateware.md#when-the-hardware-arrives): backup, trace it, golden copy, way back proven, pins mapped | table, trace and mapping agree; then `pins.adc` is made |
| 2 | The full image, locked: bus test, ID, scratch, frame memory, reload back to stock | no error in a million accesses |
| 3 | Panel and backlight | FreeHDS's screens stand still and have the right colours |
| 4 | ADC clocks on: test pattern, then live samples with the front end as stock left it | a known signal reads the same as with stock's gateware |
| 5 | Front end, one line at a time, the attenuator last | each range reads the same as with stock's |
| 6 | Capture, triggers, traces, measurements | the host tests that need a scope pass |
| 7 | Generator, first with nothing connected to its output | amplitude, offset and frequency as with stock's |

## Owner's decisions needed

- **Pin file for the outputs.** The mapping gateware confirms only the bus. The plan takes an output's ball as confirmed when the
  trace of the unit's own backup names it; AGENTS.md asks for a "pin map confirmed on the board". Needed before stage 2.
