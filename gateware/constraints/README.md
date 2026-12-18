# Constraints

- `timing.sdc`: clocks and the bus's pad delays. Real. `timing_bus.sdc` the same for stage 2's `fh_bus_top`, whose
  pin file `gw_build.py --top fh_bus_top` takes from `pins.adc`'s lines for its own ports.
- `balls.csv`: what stock's gateware does with each ball ([docs/gateware-tracing.md](../../docs/gateware-tracing.md)): traced, not
  confirmed on the board. Its signal names are `fh_top.v`'s port names.
- **There is no pin file, on purpose.** `tools/gw_build.py` makes one from `balls.csv` for placement and timing only, and
  `build.tcl` stops after them: without `pins.adc` it writes **no bitstream**, so there is none to load by mistake.
- **Any pin file is checked first** (`gw_build.py`, `tests/test_gw_pins.py`): every port on one ball, and only a ball that stock uses
  in that direction for that signal. A wrong pin could drive against the ADC, the MCU or the
  configuration flash.
- `pins.adc` comes with the pin map, each ball confirmed on the board. It must never assign the configuration balls
  (SPI1's four lines, PROGRAMN, INITN, DONE) or JTAG, and it gives NE, NOE and NWE a pull-up, so an MCU that doesn't
  drive them can't cause accesses.
