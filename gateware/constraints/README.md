# Constraints

- `timing.sdc`: clocks and the bus's pad delays. Real.
- **There is no pin file, on purpose.** Which FPGA ball reaches which part is unknown ([docs/gateware.md](../../docs/gateware.md),
  "Pinout"), so TD places the pads where it likes, and `build.tcl` stops after routing and timing: without `pins.adc` it
  writes **no bitstream**, so there is none to load by mistake. A wrong pin could drive against the ADC, the MCU or the
  configuration flash.
- `pins.adc` comes with the pin map, each ball confirmed on the board. It must never assign the configuration balls
  (SPI1's four lines, PROGRAMN, INITN, DONE) or JTAG, and it gives NE, NOE and NWE a pull-up, so an MCU that doesn't
  drive them can't cause accesses.
