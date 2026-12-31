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

## Open

1. How long the FPGA takes to load on the scope (`tools/gateware.py reload`). Over 2 s, stop.
2. The whole image with it: what has to go, whether it fits under 90 % of the slices and meets timing.
3. The record's memory shared with the capture, the highest bin of each screen column, the drawing.
4. Zoom: a mixer and a decimator before the memory.
