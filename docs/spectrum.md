# A spectrum on the MCU

A trial since 2026-12-30 (owner), on the branch `mcu-fft`: the transform and one debug command, **no screen yet, and not run on a scope**. It would replace "no FFT on the scope"
(2026-12-17, `upstream/porting.md`) if the owner keeps it. The alternative in the FPGA is on the branch `spectrum`: 16,384 points, but a second image without five of the scope's features.

## The transform

`fft.c`: the record's middle 4,096 samples to 2,048 levels in dB, in place, 16-bit fixed point with one exponent for all, Hann's window.

| | |
|---|---|
| Frequency step | the sample rate / 4,096: 244 Hz at 1 MSa/s |
| Time | 11.3 ms at `-Os` (7.8 ms at `-O2`) by `tools/cyclemodel.py`'s instruction costs, without interrupts; not measured. A screen frame has 50 ms |
| Flash | 3.5 KB: 3.0 KB of the fast zone (2 KB of it the sine table) and the debug command |
| RAM | none of its own: the samples are read into the record buffer and transformed in the decoder's 8 KB, so a decode and a spectrum can't share the screen |
| Accuracy (`test_fft`, against an exact transform) | bins within 30 dB of the highest are right to 0.06 dB for sines, 0.2 dB for noise of two counts; the others are off by -81 dB of the highest bin rms or better for sines, -66 dB at worst |

`:DEBug:SPECtrum? [1|2]` ([scpi.md](scpi.md)) runs it on the scope and gives the time of the read and of the transform, and the highest peak.

## The view (owner, 2026-12-30)

A screen of its own, not an overlay on the scope's, without a waveform strip: the spectrum over the whole grid, 80 dB at 10 dB/div. Mock-ups only. Proposed with it: "Clipped" in
the top bar, F1 to F3 Span, Center and Level, a peak list that can be turned off, two cursors. Under our gateware it can be drawn through the reference slots.

## Open

1. The times on a scope, and the peak against the generator's frequency.
2. The screen, its settings and their commands.
3. A lower sample rate for finer steps lets higher signals fold back into the picture: what the screen says about it.
