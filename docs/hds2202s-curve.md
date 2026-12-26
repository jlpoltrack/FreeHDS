# The sin(x)/x curve on the HDS2202S, drawn by the MCU

**Proposal, 2026-12-25. Nothing here is built.** The owner wants the same features on every board, even where one does them more slowly. On the others the FPGA draws the
[curve](gateware-firmware.md#interpolation) at every pass; the [HDS2202S's image](hds2202s.md#size-and-timing) has no room for it (95 % of the slices, 1.4 ns short, no multiplier left).
Times are from an emulator, not a scope ([how far to trust them](#what-a-picture-costs)); nobody has run any of it on an HDS2202S.

**Recommended:** the MCU works out the curve 20 times a second and writes it to the two reference slots, which a small change of the image paints in the channels' colours. That takes 1.1 to 1.4 ms a
picture with one channel and 2.1 to 2.6 ms with two, so 2 to 5 % of the MCU's time. **The alternative** needs no new image: the MCU draws the curve in its own frame, for 19 to 29 % of its time.

## Where it can be shown

The MCU can't write the record or the trace's columns, so three places are left:

| | Reference slots, today's image | Reference slots, image changed | The MCU's frame, today's image |
|---|---|---|---|
| Colour | one for both slots, palette entry CB (violet) | CH1's and CH2's | CH1's and CH2's |
| Writing it | 301 writes a channel, 68 us | the same | a whole frame: 5.6 to 8.4 ms, and 2.5 (one channel) or 4.0 ms (two) for the lines |
| Channels | one, with CB set to its colour while no reference shows; two can't be told apart | two | two |
| References | both slots taken: the MCU draws R1 to R4 in its frame, as it does while a Single is armed | the same | both slots stay theirs |
| Persistence, a frame's other captures (dim) | hidden with the trace | can stay, below the curve | hidden with the trace |

- **The live trace can be hidden** without stopping it: TRACE_CTRL bits 0 and 1 only decide what is painted (`trace_pixel.v`), so passes, measurements and the 600 points go on (read from the
  Verilog, not simulated for this). It has to be hidden or dimmed: a straight line beside the curve would show at every crest. But these bits also hide that channel's dim rows.
- **A slot changed in mid-frame:** it has one bank and the panel reads it as it is written. Most updates land while the panel draws (15 ms a frame), so for one frame the rows above are the old curve's and those
  below the new one's. Both are of the same trigger, so it shows only as noise or jitter does. The MCU's frame tears the same way, but over its 6 to 12 ms.
- **The change of the image:** a new bit 2 of REF_SHOW. Set, slot 0 stands in for CH1's bright rows and slot 1 for CH2's, in C2 and C3, and the channels' bits then decide the dim rows alone. That is one register
  bit and a choice in front of `on4` and `ref4` in the two copies of `trace_pixel.v`: no memory, no multiplier, some ten LUTs (estimated, not built). An older image reads the bit back as 0,
  so the firmware can tell without a FEATURES bit. The files are shared, so the other boards' next image would have it too, unused.
- **The real price is a new image**, not its size: three seeds that meet timing (0.08 to 0.21 ns are left now), the simulations, and the tester's proof and install once more. It should go with the next image made for another reason.

## What a picture costs

Measured with `tools/cyclemodel.py`'s cycle counts over this branch's real image, with the trial linked in (15.3.Rel2, `-Os`; the trial isn't in git). A sine on each channel, three-pixel pen; ms:

| ns/div | Points a column | Samples read | One channel | Two channels | At 20 a second |
|---|---|---|---|---|---|
| 1 | 0.04 | 29 | 1.12 | 2.10 | 2.2 and 4.2 % |
| 2 | 0.08 | 42 | 1.31 | 2.48 | 2.6 and 5.0 % |
| 5 | 0.2 | 77 | 1.22 | 2.39 | 2.4 and 4.8 % |
| 10 | 0.4 | 137 | 1.23 | 2.40 | 2.5 and 4.8 % |
| 20 | 0.8 | 258 | 1.24 | 2.44 | 2.5 and 4.9 % |
| 25 | 1 | 318 | 1.36 | 2.56 | 2.7 and 5.1 % |
| **50** | 2 | | lines | lines | nothing: more than a point a column is lines on every board |

- **The parts**, a channel: 0.95 ms for the filter and the columns' highest and lowest (0.76 at 1 ns/div, where a third of the values repeat), 0.15 for the rows and the pen, 0.07 for the slot. Once a picture: 0.01 to
  0.08 ms to read the samples (a word has both channels, or two samples of one) and 0.04 to 0.15 to hold the captures for it and start them again.
- **The filter as it is takes 19 to 21 ms a channel**, not the "some 5 ms" of [gateware-firmware.md](gateware-firmware.md#interpolation): that is about its instructions alone. The other 13 ms are the slow flash's, where its table
  and `screen_curve` lie. A value takes 569 cycles.
- **The new one takes 63 cycles a value**: two products an instruction (`SMLAD`; `SMLADX` for the half of the table that is the other turned round), unrolled, code and the 1 KB table in the fast flash:

      s = 256;  s = SMLAD(c[j], two points from p + 2j, s) for j = 0 to 7;  value = SSAT(s >> 9, 16)

  **The same to the bit as `sinc.c`:** 2,560 sets of 16 points over all 64 phases, at even and odd addresses, random and at the range's ends, none different; and all 600 screen points of `screen_curve` at the six
  timebases, both channels. The rows and the pen are new code, not yet compared with the gateware's.
- **How far to trust it:** the model was 0.5 to 3.6 % low on frames measured on an HDS242S, which has the same MCU, but those are drawing and bus. It leaves out code and table meeting on the flash's bus, up to one cycle in ten here. Allow 15 %.

## Pictures a second

**20, with one channel or two, at every timebase from 1 to 25 ns/div:** at most 2.6 ms (3 with the allowance) of each 50. A key waits no longer than now: a frame alone takes 6 to 11 ms on a scope, and the curve goes in a pass of the main loop
that sends none. The panel's own 66 a second would cost 9 to 17 %; 20 is the MCU's frame rate now, and enough to judge first.

The alternative's 20 a second need a whole frame each: 9.3 ms with one channel, 11.9 with two, 14.7 with the fullest strips, so 19, 24 and 29 % of the time, during which keys, USB and BLE wait.
At 10 a second half that.

## How it would behave

- **Running:** the newest record, 20 times a second, only if a new one came. Captures follow each other every 16 to 33 us, so one may complete during the read: then they are stopped for a second read and started again, as
  the readout does today (`fh_screen`). At most some 0.25 ms in 50 are lost, 0.5 %. With a slow trigger nothing is stopped, and to 5 ns/div
  the read (6 to 21 us) mostly fits between two records, so trying again comes first.
- **A trigger rate far above 20:** the curve is of one capture in up to 1,500 (one channel) or 3,000 (two). With the changed image the others stay as the dim band behind it, drawn as lines, so a rare pulse still shows; without it they don't.
- **Single, Stop, zoom, position:** one picture for each change, then no cost. The slot is filled as the record is taken, so no lines flash up first. A stopped record keeps the curve wherever it is zoomed to a point a column or less,
  also one taken at 500, 250 or 125 MSa/s.
- **Lines, as on the other boards:** peak, roll, a thinned record, and so high resolution (from 10 us/div).
- **Persistence:** the band stays that of the lines, so its edge can lie inside the curve's crests. With the alternative there is none: Persistence on would have to give lines.
- **Thin trace:** the MCU makes either pen, one row's work.
- **Segments:** the one shown, running (read raw, as now) or stopped. "All" stays lines: 239 of them would take 0.3 s.
- **Measurements stay the FPGA's, from the lines, so from the samples** as now on this board. Pk-pk misses the crest of a single record by at most 4.9 % at 100 MHz and 19 % at 200 MHz (computed), running hardly at all, as each capture's samples
  fall elsewhere. Widths, periods and edge times step by 1 ns. The curve can stand a little above what Max says. `WAV:VIEW?` and saved references would take the new filter, so they match the screen.
- **References:** all four work, drawn by the MCU, over the curve; they cost their time only when the frame is drawn.
- **The trigger's place** stays the straight line's crossing: at 200 MHz up to 0.03 ns off at the middle of the wave and 0.12 at half its height (computed), 1 and 3 columns at 1 ns/div. The MCU could find it on the curve later.
- **The setting is the one there is:** Display > Interpolation, `DISP:CONT INTERPOLATION`, the stored byte 250. An image without the new bit greys it, as now.

**What is worse than the FPGA's curve on the other boards:** 20 pictures of one capture each, not 66 of all of them; the dim band, persistence and readings are of lines. **What isn't:** the curve itself, which is the same to the bit. At 1 GSa/s it
is off by at most 1.7 counts for a sine of 100 counts up to 200 MHz, lines by 5 at 100 MHz and 20 at 200 (computed).

## The work

| Part | What |
|---|---|
| `sinc.c`, `sinc_coef.h` | The new filter and the columns, with plain C for the host tests; its table moves to the fast flash (out of `COLD_RODATA`). `screen_curve` uses it too, on every board |
| `scope_hw_fh.c` | When it runs, the read, the rows, the slots, TRACE_CTRL's channel bits, a stop and a new view; `can_sinc` true with the new bit |
| `refs_app.c` | The slots given up while the curve has them (`scope_ref_slots()` 0) and loaded again after |
| `traces.v`, `trace_layer.v`, `trace_pixel.v` | REF_SHOW bit 2; `gateware-registers.md` with it |
| Size (estimated from the trial) | Fast flash 2.3 KB of 30.4 free, slow 0.6 KB less the table's 1 KB, RAM 1.3 KB of 9 |

**Tests:** `test_sinc` (new against old, every phase); `test_gw_curve`: on the other boards' model, which has the FPGA's curve, **the slots' picture must be the FPGA's, pixel for pixel**, thin and thick; `test_gw_ls`: one and two channels, Single,
Stop, zoom, segments, references, an image without the bit; `tb_ref` and `tb_trace` for the bit; the emulated check above for the instructions the host doesn't have.

**Risks:** the image's timing, a few tenths of a nanosecond either way at any change; a stop up to 20 times a second, which today happens only at a readout: each start begins holdoff, the Nth edge and
the AC-coupled trigger's mean anew (`ls_acquire.v` `clear`), so with a fast signal those may trigger less steadily; a slot left on screen after a change of setup, so it is hidden first, as `refs_app.c` does.

**Only the tester can show:** the real times; whether 20 a second looks smooth, and the tear; the curve over the dim band of lines; a real 100 to 200 MHz signal, which the scope's own generator (25 MHz) can't give.

## Recommendation

1. The filter, the read and the slots in the firmware, with REF_SHOW bit 2 in the next image made for this board. **One channel can be tried before that,** on the image he has, with CB in the channel's colour and references off:
   it shows the speed, the tear and the look with a firmware alone.
2. **If no further image is wanted:** the MCU's frame, at 10 a second with two channels, without persistence and the dim band. Filter, read and tests are the same, so step 1's work isn't lost.
