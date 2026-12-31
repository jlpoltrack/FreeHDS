# A spectrum image: a live FFT in the FPGA

Started 2026-12-30 (owner), on the branch `spectrum`. **Nothing of it is in an image yet, and none of it has run on a scope.** It would be the second image of
[gateware-images.md](gateware-images.md), whose storage and switching are still open; whether the scope gets an FFT at all is the owner's call once the steps below are done.

## Built: the transform alone

16,384 real samples, windowed, to 8,192 levels in dB. It works in place in half of the record's memory, so the other half can fill meanwhile.

| File in `gateware/rtl/` | What it does |
|---|---|
| `fft_core.v` | 8,192 complex values (even samples real, odd ones imaginary), 13 passes of one butterfly a clock, 16 bits with one exponent for all; then the split into the real signal's spectrum |
| `fft_mem.v` | Its memory: two banks of 4K x 32, eight ERAM32K. A value's bank is its index's parity, so a butterfly's two never share one |
| `fft_twiddle.v`, `fft_sine.v` | Cosine and sine from a 512-entry quarter wave and a straight line between entries (`gateware/tools/fft_sine.py` writes the table) |
| `fft_level.v` | Hann's window, made from neighbouring bins instead of a table, and the level: 32 log2 of the power, 0.094 dB a step |

- **Time:** 69,858 clocks, 0.56 ms at 125 MHz.
- **Resolution:** the sample rate / 16,384: 61 Hz at 1 MSa/s, 15.3 kHz at 250 MSa/s.
- **Accuracy** (nine records against an exact transform, `gateware/sim/fft_model.py`): bins within 30 dB of the highest are right to 0.1 dB, 0.3 dB for noise of two counts. Below that a
  sine's record is off by -84 to -91 dB of the highest bin rms, -74 dB at worst. The 8-bit ADC's own noise and distortion aren't in these figures.
- **A power under 16** counts as 0: it lies below the rounding.
- **Size alone** (TD, place seeds 0 to 3, no image around it): 1,582-1,588 LUTs, 1,632-1,634 registers, 5 multipliers, 2 ERAM9K, and the eight ERAM32K it would share with the record.
  125 MHz is met by 1.2 to 1.6 ns.

`python3 gateware/sim/run.py --sim verilator fft` checks every level bit for bit against `fft_model.py`, and that against the exact transform.

## Trial: the whole image with it

A trial of 2026-12-30 for size and timing only: `fh_bench_top` with the transform and a draft of what joins it to the design. **The draft was never simulated**, and the build made no bitstream.

- **Out:** the sin(x)/x curve, averaging, the UART and I2C triggers, CIC2, persistence, and reference traces: the draft draws the spectrum through their two slots, so the drawing takes no new memory.
- **In:** the shown record's samples copied into the low half of the record's memory (captures would keep to the high half), the transform, the highest bin of each of 300 columns, its level as a row.

| | LUTs | Slices of a kind | ERAM9K | Multipliers | Setup slack |
|---|---|---|---|---|---|
| The last build here of today's image, seed 1 | 14,127 | 4,141 (84.5 %) | 64 of 64 | 19 | +0.07 ns |
| The trial, seeds 0 to 3 | 14,559-14,605 | 4,399-4,413 (89.8-90.1 %) | 64 of 64 | 21 | +0.12 to +0.15 ns |

**It meets 125 MHz with every seed, but has no room left:** the limit is 90 % of the slices (4,410), which seed 1 passes by three, and no memory block is free. Dropping five features
didn't pay for the transform and the draft around it. A zoom, a max hold or a second channel's spectrum needs something more to go.

## The view (owner, 2026-12-30)

A screen of its own, not an overlay on the scope's: the spectrum over the whole grid, 80 dB at 10 dB/div, no waveform strip (it takes two divisions, and the noise floor with them).
Mock-ups only so far. Proposed with it: "Clipped" in the top bar, since a clipped signal's spectrum misleads; F1 to F3 Span, Center and Level; a peak list that can be turned off; two cursors.
A peak's exact frequency and level need a readout the draft doesn't have: it gives rows only.

## Open

1. How long the FPGA takes to load on the scope (`tools/gateware.py reload`). Over 2 s, stop.
2. Room: what else goes, or what gets smaller.
3. TD warns of undriven pins at the cosine table: *likely* only the unused second port of the memory it makes of the `case`. `gw_build.py` refuses a build with a warning it
   doesn't know, so this has to be settled first. The table as an initialized array warns of a missing driver instead and costs 1 ns.
4. The draft written properly, with a bench of its own, and captures kept to one half.
5. Zoom: a mixer and a decimator before the memory.
