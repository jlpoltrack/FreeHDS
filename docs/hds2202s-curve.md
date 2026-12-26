# The sin(x)/x curve drawn by the MCU

**Built 2026-12-25/26, in simulation only: it has run on no scope.** The owner wants the same features on every board, even where one does them more slowly. On the others the FPGA draws the
[curve](gateware-firmware.md#interpolation) at every pass; the [HDS2202S's image](hds2202s.md#size-and-timing) has no room for it. There the MCU works it out, from 1 to 25 ns/div (up to a sample a column), 20 times a second,
and writes it to the FPGA's two [reference slots](gateware-registers.md#reference-slots), which the image paints in the channels' colours. It is the same curve to the bit, at 1.2 to 1.3 ms a picture with one
channel and 2.3 to 2.6 with two (computed). It needs an image with REF_SHOW bit 2, so the next one made for this board; an older one keeps its straight lines.

## What it doesn't do

- **20 pictures a second, each of one capture.** The other boards' FPGA draws all of them, 66 pictures a second. The band of a frame's other captures stays dim behind the curve, as straight lines, so a rare pulse still shows.
- **Measurements are of the straight lines**, as before on this board: Pk-pk misses the crest of a single record by at most 4.9 % at 100 MHz and 19 % at 200 MHz (computed); running hardly at all, as each capture's samples fall
  elsewhere. Widths, periods and edge times step by 1 ns. The curve can stand a little above what Max says.
- **Persistence adds up straight lines:** its edge can lie inside the curve's crests.
- **Two references more to draw for the MCU:** while the curve has the slots, all four are in its frame, over the curve.
- **The trigger's place is the straight line's crossing,** as on every board: at 200 MHz up to 0.03 ns off at the middle of the wave and 0.12 at half its height (computed), 1 and 3 columns at 1 ns/div.
- **A slot changed in mid-frame** shows for one frame the old curve above and the new one below. Both have the same trigger, so it looks as noise or jitter does.
- Straight lines, as on the other boards: peak, roll, a thinned record, high resolution (from 10 us/div) and "All" segments.

What reads the screen's points (`WAV:VIEW?`, a saved reference, the amplitude) gets the curve, the same as is drawn.

## How it works

| Part | What |
|---|---|
| `sinc.c`, `sinc_coef.h` | The filter: two products an instruction (`SMLAD`), code and table in the fast flash; the columns' highest and lowest, the rows and the pen (`sinc_rows`, `trace_cols.v`'s rules). Portable C with the same pairing on a host |
| `scope_hw_fh.c` `curve_poll` | When a picture is due; the record's points, the slots, REF_SHOW and TRACE_CTRL's channel bits. `fh.mcu` says whose curve it is: a capability of the image, never the model |
| `refs_app.c` | `scope_ref_slots()` is 0 while the curve has the slots, so the MCU's frame draws every reference |
| `traces.v`, `trace_layer.v`, `trace_pixel.v` | REF_SHOW bit 2: slot 0 is CH1's bright rows in C2, slot 1 CH2's in C3, and TRACE_CTRL's channel bits then show the dim rows alone |
| `acquire.v`, `hds2202s/ls_acquire.v` | ACQ_CMD bit 3: the next capture waits |

- **Running:** the newest record at most every 50 ms, and only if a new one came; an average as it stands. **Stopped, a Single, zoom, position, V/div:** one picture a change, then nothing. No picture is made while a screenshot reads
  the FPGA back.
- **Segments, running:** the newest of them. A ring of few (2 to 10 of 2 to 17 us each, simulated) is written over within one read, so the second try lets the next one wait, as below. Segments are read by raw addresses, value by value,
  so it waits longer: 0.1 to 0.4 ms for one channel, 0.2 to 1.1 ms for two (5 to 25 ns/div; the table below). A trigger in that time passes unrecorded: once a picture, 20 times a second at most, so up to 2 % of the time, and once more
  for each channel that a host reads (`WAV:VIEW?`, `:DEBug:WAVe:SCReen<n>?`) or a reference saves, up to 0.55 ms each. An image without the wait can't stop them, as that would empty the ring: it shows lines and tries again after 50 ms.
- **The straight lines are hidden** by TRACE_CTRL's channel bits, which only decide what is painted: passes, measurements and the 600 points go on. In a running picture they stay on, for the dim band.
- **References are never lost:** they are kept outside the slots. Going in, the curve waits until `refs_app.c` has let go of the slots (its next frame, which sets REF_SHOW to 0), so no reference shows as a trace, or stays while no trigger comes; going out, REF_SHOW is 0 before the slots are theirs, and they are loaded again.
- **The setting is the one there is:** Display > Interpolation, `DISP:CONT INTERPOLATION`. An image that can't show the curve greys it, keeps it, and the log says so once.

### Captures wait for a read, they aren't stopped

Captures follow each other every 16 to 33 us on the HDS2202S, so one can overtake the read of the last (22 to 94 us, below). The readout of a host used to stop them for the second try. Twenty times a second that would unsettle the
trigger, as a start begins the AC mean and the holdoff anew (`clear`). Simulated on the HDS2202S's model at 5 ns/div:

| | Left alone, or after a wait | First record after a stop and a start |
|---|---|---|
| AC coupling, a 1 MHz sine of 50 counts riding on 15 kHz of 50: the value at the trigger, level 0 | -2 to 0 counts | -52 to +48; still -49 to +36 after 50 us, -4 to +3 after 200 us, settled after some 5 ms |
| Bursts of ten pulses every 40 us, holdoff 39 us: the pulse triggered on | the first, always | another in 8 of 40, in 5 of 40 at the second record |
| DC coupling, short holdoff | steady | steady |

So the image has a third way: **ACQ_CMD bit 3 makes the next capture of a run wait in its filling, with the trigger, holdoff and mean running on**, until the next write of ACQ_CMD (0 lets it go, a start or a stop does what it
always did). It stands for one read of the points; they are worked out after it. `:DEBug:CURVe?` counts stops: 0 with such an image. A host's readout, `WAV:VIEW?` and a reference's save read the same way (`scope_hw_fh.c` `curve_read`).
Until 2026-12-26 they looked for a newer record only once the curve was worked out: captures stood 2.6 ms for each, and with segments running none came.

## Time and size

`tools/curvemodel.py` (an emulator with the Cortex-M4's cycle counts; some per cent low, allow 15 %), three-pixel pen, ms a picture, the whole poll:

| Points a column | One channel | Two channels |
|---|---|---|
| 0.05 | 1.15 | 2.28 |
| 0.2 | 1.26 | 2.60 |
| 0.5 | 1.27 | 2.51 |
| 1 | 1.29 | 2.55 |

So 2 to 5 % of the MCU's time at 20 a second; a key waits no longer than for a frame (6 to 11 ms). A readout of 600 points takes 2.3 to 2.6 ms, where the old filter took 19 to 21 ms, on every board. The same tool runs
the ARM instructions against the table one product at a time: 4,800 columns of five values, none different.

**How long the next capture waits,** by the same tool: the instructions of the read in the built image, 20 clocks for each access to the FPGA (the tests on the Verilated core count these alone: 85 us for two channels at 0.8 points a column, where the instructions make it some 850), and an FPGA that says the record was written over until
it is told to wait. Microseconds, a picture and then a readout of one channel; not measured on a scope. The points a column are the HDS2202S's at 5 and 25 ns/div:

| Points a column | Channels | Running | Segments |
|---|---|---|---|
| 0.2 | 1 | 22, 22 | 117, 117 |
| 1 | 1 | 62, 62 | 428, 428 |
| 0.2 | 2 | 22, 22 | 178, 97 |
| 1 | 2 | 94, 94 | 1069, 540 |

`app.bin` grows by 2.5 KB, the fast flash by 3.2 KB (the table's 1 KB with it), RAM by 1.3 KB. The FPGA: some ten LUTs and 11 registers by Yosys, within what one mapping differs from the next. **With TD** (2026-12-26, commit `7324a34`, averaging in the HDS2202S's): [its image](hds2202s.md#size-and-timing) and the others' `--mcu-curve` test image (`7324A341`, seed 0: 89.2 %, 0.105 ns) meet 125 MHz.

## On the other boards: comparing the two

Their FPGA keeps its own curve; nothing changes there. `:DEBug:CURVe MCU` gives them the MCU's until `AUTO` or the next start; it isn't in a menu, nor stored. `:DEBug:CURVe?` says whose curve it is and what it costs
([scpi.md](scpi.md)).

| FPGA image | With `:DEBug:CURVe MCU` |
|---|---|
| 0.26.0's (88F7B640) and older | The curve in the right place and shape, both channels in the references' violet; no lines, no dim band and no persistence under it; captures are stopped for an overtaken read, so the trace of a burst can jump, DC or AC coupled (HDS242S, 2026-12-26: 15 to 20 of 20 reads on another cycle, none with the FPGA's curve) |
| Built with `tools/gw_build.py --top fh_bench_top --mcu-curve` | The channels' colours, the dim band, the wait: as on the HDS2202S |

That option sets `FH_MCU_CURVE`, 0 in `fh_regs.vh`: without it the two bits are not in these boards' image. Yosys proves `traces` and `acquire` then the same as before the change (`equiv_status -assert`).

**The bench test** (HDS242S, USB, Gen Out to CH1 and CH2), some 4 minutes, first with the image it has, then with the one above:

    .venv/bin/python tools/curvecheck.py            # --ch1 with one cable, --quick for fewer sines

It compares points and pixels of a stopped sine at seven views and lines at an eighth, the trigger with bursts and a holdoff, pictures a second, main-loop passes and frames, and two references before, under and after. **To look at by hand**, with a 10 MHz sine at
20 ns/div and `:DEBug:CURVe` going from `AUTO` to `MCU`: is 20 a second smooth, does the tear show, and do keys answer as fast.

**Measured on an HDS242S, 2026-12-26,** with `7324A341`, one channel: 24 of 24 views without a point or pixel of difference at 1, 10 and 25 MHz; no read of 240 on another cycle (bursts, DC and AC, long and short records) and no capture
stopped; 17 to 18 pictures a second of 1.2 to 1.5 ms; up to 22 % fewer main-loop passes with records of 4096; the references as before. Two channels weren't measured.

**What an HDS242S can't show about the HDS2202S:**

- 1 and 2 ns/div and 1 GSa/s, where a column is 0.04 to 0.08 sample, and signals of 100 to 200 MHz: its generator ends at 25 MHz.
- How often a read is overtaken: its whole-memory captures last some 131 us and more, against 16 to 33. `ACQ:MDEP 4096` in the script comes nearest.
- `ls_acquire.v`'s own wait, and its trigger of eight samples a clock.
- That image's room and timing, and its converter's gains and noise.

## Tests

- `test_sinc`: the filter against the plain sum, every phase; 120,000 columns and rows against `trace_cols.v`'s rules written out.
- `test_gw_curve` `mcu`: the MCU's picture and points are the FPGA's, pixel for pixel, in twelve views (5 to 500 ns/div, moved, past the record's ends, fine V/div, both pens, Linear), one channel and two, records, averages, high resolution and a segment; on an image without the bit
  the same in violet. `mcu_running`: 20 a second, no fewer captures, the bits, and everything back at the end. Both also on `gw_model_curve` (`--mcu-curve`).
- `test_gw_refs` `curve`: two references into the frame, the curve, and back into the slots, against the reference drawing; also in by the timebase alone, with a trigger and without one; references saved from 2 and 10 running segments.
- `test_gw_curve` `mcu_segments`, `test_gw_scpi` `view_segments` (on `gw_model_curve`), `test_gw_ls` `segment_reads`: 2 and 10 segments running, one channel and two: each screen read, `WAV:VIEW?` and reference has one segment's points, no capture stopped or
  started, and with the FPGA's curve no write of ACQ_CMD. They charge the MCU's own time for the curve (`gw_mcu_time.h`), which the core's clock hasn't.
- `test_gw_ls` `curve`, `curve_running`, `curve_segments`, `curve_average`, `curve_older`, `pause`: a 143 MHz sine from 1 to 25 ns/div, Stop, Single, zoom, V/div, persistence, segments (stopped, and running at 2, 10 and 200), a running average, Linear; no capture started or stopped for it; an image without the bit; the table above.
- `tb_ref` (`ref`, `ref_ls`) for the slots' colours, `tb_restart` (`restart`, `restart_ls`) for the wait.
