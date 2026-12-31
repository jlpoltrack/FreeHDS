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

## The bench run (planned for 2026-12-31, the HDS242S on the bench Mac)

The branch isn't pushed: the firmware is `out/mcu-fft-trial/app.bin` in the build host's clone (yoga; never in git), built from commit 67b7e1ae, SHA-256
`f86e40ad964ac9b21230524b257299176931d0683c5a9ceacba1d64eaa1a153a`. It calls itself 0.26.0 as other builds since that release do, so tell it by the command answering.

By hand first: a BNC cable from Gen Out to CH1, nothing else on Gen Out, the scope on USB. Then, in a FreeHDS clone on the Mac with its `.venv`:

    scp yoga:Projects/Repos/FreeHDS/out/mcu-fft-trial/app.bin /tmp/mcu-fft-app.bin && shasum -a 256 /tmp/mcu-fft-app.bin
    python tools/oscupdate.py --status
    python tools/oscupdate.py /tmp/mcu-fft-app.bin
    python tools/host/hds.py query "CHAN1:PROB 1" "CHAN1:COUP DC" "CHAN1:SCAL 0.5" "CHAN1:OFFS 0" "ACQ:TYPE NORM" "TRIG:SWE AUTO"
    python tools/host/hds.py query "OUTP:LOAD INF" "SOUR:FUNC SIN" "SOUR:FREQ 10007" "SOUR:VOLT 2" "SOUR:VOLT:OFFS 0" "OUTP ON"
    python tools/host/hds.py query "TIM:SCAL 0.0005" ":DEBug:SPECtrum? 1"

The scope screen has to be up. Check with `SYST:ERR?` that the settings were taken. Note which gateware runs (`:SYSTem:GATEware:INFO?`), then:

| Run | Expect |
|---|---|
| `:DEBug:SPECtrum? 1` ten times running, then ten times stopped (`STOP`, then `RUN`) | the transform's time, the second figure, about 11,300 us (more with interrupts). Write down the read's too, the first: not estimated |
| The same reply's rate, frequency and level | 10,007 Hz within a tenth of a step (the rate / 4,096) and the generator's own error, against the scope's frequency counter; level -8.2 dB, give or take 0.5 (1 V is 50 of 128 counts) |
| 100,007 Hz at `TIM:SCAL 0.00005`, 1,000,007 Hz at `0.000005` | the same |
| CH2 on, both channels, `? 1` | the same at its rate; `? 2` answers for CH2 |
| Peak detect (`ACQ:TYPE PEAK`); the meter screen; CH2 off and `? 2` | no figures, and `-230` in `SYST:ERR?` (the query may end in a timeout) |
| UART decode on, one spectrum, then a new decode | the strip comes back right with the next capture |
| The screen and the keys during the ten runs | no visible stall, nothing new and unexpected in `:DEBug:LOG?` (read it before and after) |

Afterwards `OUTP OFF`, back to `ACQ:TYPE NORM`, and the scope's usual firmware with `oscupdate.py`. Results go into the table at the top, with the date and the unit; **over about 25 ms for read and
transform together, or a visible stall, look at that before the screen is built.**

## Open

1. The times on a scope, and the peak against the generator's frequency.
2. The screen, its settings and their commands.
3. A lower sample rate for finer steps lets higher signals fold back into the picture: what the screen says about it.
