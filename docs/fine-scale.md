# Fine time and V/div (experiment)

Can the scope show values between its fixed steps (29 timebases, ten V/div)? This is the test firmware and the bench plan
that answer it. **Nothing here has run on a scope yet** (2026-12-14). The code is compiled only with `-DFINE_TEST=ON`;
without it the images are byte-identical to a build without the experiment.

## What is being tested

**Time.** A division is 25 columns, so s/div = 25 x samples per column (`1E`) x divider (`12`) x 8 ns, or 4 ns at 250 MS/s.
Stock uses a few combinations. The planner (`timebase_fine_plan`) takes the fastest rate at which 300 columns fit the 8000-sample
record (26 samples a column at most):

| Asked for | Setup | Resolution |
|---|---|---|
| 100 ns-2.6 µs, one channel | 250 MS/s, 1-26 samples a column | 100 ns |
| up to 5.2 µs (two channels: from 200 ns) | 125 MS/s, 1-26 samples a column | 200 ns |
| 5.2 µs-99 ms | divider 2 and up, 13-26 samples a column | 4 % at 5 µs, under 0.6 % from 100 µs |

100 ms/div and slower (roll) isn't covered. Under 100 ns a column is a fraction of a sample (`25`); stock uses the factors 2, 5, 10
and 20 (4 and 40 too with two channels), others only through `:DEBug:FINE:RAW`. The trigger delay `22` is calibrated only at
stock's samples per column; `cal_tdelay_fine` draws a line between those (on this unit -87, -147 and -177 at 10, 20 and 25).

**V/div.** The analog steps are the attenuator (`2A`) and a 3-bit gain code (`58`), with nothing between. Two candidates:

- The display gain `6C`/`6D` (`0x400` = x1). Known to scale a stopped record; stock and FreeHDS write x1 while running. It adds
  no ADC resolution: 300 mV/div from the 500 mV range has 15 counts a division instead of 25.
- The trims `59`/`5A`: about 0.14 % of gain a step, linear over the +-24 steps Self calibration uses. The factory values are all
  927-949. A true vernier needs the gain down to x0.4 (the 200 to 500 mV step), about 430 steps if it stays linear. Open: the direction, the
  register's width, where the response ends, and whether the two ADC halves stay matched.

## Build and install

```
cmake -S . -B build/fine-test -DCMAKE_BUILD_TYPE=Release -DFINE_TEST=ON
cmake --build build/fine-test --parallel
.venv/bin/python tools/oscupdate.py build/fine-test/app.bin
```

The loaders in it are the normal ones. To go back, install a normal `app.bin` the same way.

## Commands

All in RAM, gone at `:DEBug:FINE:OFF` and at power-off. The settings record keeps the nearest listed timebase.

| Command | Does |
|---|---|
| `:DEBug:FINE:TIMebase <s/div>` | The nearest fine timebase (`300ns`, `1.3ms`); `-224` out of range or while stopped. The screen shows its name. An arrow or `TIM:SCAL` goes back to the list |
| `:DEBug:FINE:TIMebase?` | `<on>,<s/div>,<12>,<14>,<1E>,<25>,<22>` |
| `:DEBug:FINE:RAW <12>,<14>,<1E>,<25>` | The registers themselves, for setups the planner doesn't choose |
| `:DEBug:FINE:SHIFt <n>` | Added to `22` at a fine timebase (samples, *likely*): moves the trace against the trigger |
| `:DEBug:FINE:TRIM <d59>,<d5a>` | Added to the trims; `-224` if either register would leave 0-4095. `?`: `<d59>,<d5a>,<59>,<5A>` |
| `:DEBug:FINE:GAIN <ch>,<g>` | The display gain while running, 256-4096, 1024 = x1. `?`: both channels |
| `:DEBug:FINE:OFF` | Stock's registers and the nearest listed timebase |

While the experiment is on: `TIM:SCAL?` gives the nearest listed timebase (`:DEBug:FINE:TIMebase?` the real one); with a trim or
gain set, every reading in volts and the trigger level still assume the listed V/div. Don't run Self calibration then.

## Bench plan

Gen Out to CH1 with a plain cable, nothing else connected. `tools/fine_check.py` (this repo's .venv, USB) sets everything, prints
a line a point, saves JSON in `out/fine/` and puts the settings back.

| Run | Answers | Good looks like |
|---|---|---|
| `fine_check.py time` | Do in-between timebases work? | `ok` on every line, as on stock's steps printed first: the screen's period within 2 %, the record's within 0.5 %, the edge within 3 columns |
| `fine_check.py interp` | Other interpolation factors? | The `new` factors as clean as stock's |
| `fine_check.py gain` | Does the display gain act while running? | In the saved pictures the trace grows by the gain about its position; the readout column says whether `:DEBug:WAVe:SCReen` sees it too |
| `fine_check.py trim` | How far do the trims go? | The last line: usable gain down to x0.4 is a full vernier; offset steady, halves within about 1.5 % |
| `fine_check.py trim --half 59`, `--half 5a` | Do the halves respond alike? | The same curve |
| `fine_check.py trim --freq 20e6` | Does the bandwidth hold? | The same curve as at 1 MHz |

The trim sweep moves 4 to 64 steps at a time and stops when the trace clips, distorts, stops responding or falls under a quarter. It stays within 10 bits
unless `--max` says more: the register's width is a guess. By hand: turn CH2 on at a fine timebase (it replans for 125 MS/s), stop and pan.

## If it works

Left out on purpose until the results are in: a Coarse/Fine choice for F1 and its SCPI command, fine values in the settings
record, `TIM:SCAL` taking any value, volts, cursors and trigger level at a fine V/div, saved references, and Auto Setup.

## Results

None yet.
