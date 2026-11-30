# OpenScopemeter: what's left

Open items only; what is built is in [user-guide.md](user-guide.md), [internals.md](internals.md) and
[loader-and-updates.md](loader-and-updates.md). `hds.py`, `oscm.py`, `oscupdate.py`, `blelog.py`, `loopcheck.py`,
`deepcheck.py` and `camshot.py` are Tools-Bench `hds25s/tools/`; `fpgashot.py`, `mcuflash.py` and the other SWD and
analysis tools are in `tools/re/`. Items about stock or the BLE bridge are in Tools-Bench `hds25s/docs/todo.md`.

## Needs the owner at the scope

1. **Meter:** DC V about +2.95 V from the second meter's diode output, then the leads swapped (screen and `hds.py dmm`
   agree, range `20V`); a 1 kOhm resistor (about 986.7 Ohm, `RANGE?` `2kΩ`; then `:DMM:RANGE 20kOHM` and `200OHM`: OL on
   200 Ohm); diode and continuity with a diode and a short, and **when the buzzer sounds** (our firmware never writes the
   FPGA buzzer register `0xAB`, so a beep means U15 drives it); a capacitor of known value; mA (about 3 mA from a 6632B
   through 1 kOhm, `--func DCA` then `:DMM:RANGE mA`): the red current band, and that AC mA reads near 0 with the leads
   open (a 3.97 mA reading appeared once while switching).
2. **The real screen:** colours (the palette is picked from read-back RGB565 values), legibility, trace colours, menus
   and the key scheme with the real keys: holds, arrow repeat, F4 Analyze, Auto Setup on real signals and on rolling
   timebases, horizontal position (`re/horizontal-position.md`, "Checks on the scope"). The number editor starts on a
   fine digit (10 mV for the trigger level), but the scope rounds the level to whole counts (40 mV at 1 V/div), so 10 mV
   steps land unevenly: a per-item step would fix it.
3. **The Play/Pause light** follows Run and Stop on our firmware (PB9 low = lit; confirmed by eye on stock levels).
4. **The lower V/div ranges (10 mV-200 mV) and the attenuator relay, on the scope** (built 2026-11-30 from stock's
   emulated steps, never run on the hardware): Gen Out through 50 ohm into CH1, a sine sized to about 6 divisions at
   each range (amplitude after the terminator about half the set value, the generator's minimum is 10 mV): the
   screen and deep-record amplitude, the DC offset at 0 V input (generator off), the trigger level in volts, a
   screenshot of a few ranges; stepping 200 mV <-> 500 mV both ways and watching that the amplitude stays right
   (that the pulse really switches the relay: *likely* latching, never confirmed) and the click; then the same on CH2
   with the cable moved. Also a power cycle after leaving on a low range: the stored range is applied after the boot
   setup, which pulses nothing (stock's boot does not either), so a relay left the other way would show here.
5. **Battery off USB** at low charge, for linearity below 3.9 V and the thresholds in `powermgr.h` (a run-down log over
   BLE with Tools-Bench `hds25s/tools/battlog.py` is the way). After a power cycle the icon should show a value.
6. **The power key during an update:** whether holding it can cut power in hardware (the loader ignores it then).
7. **The loader screen:** the backlight and panel coming up after F1 at power-on (not yet seen); the hardware test plan
   in `install-recovery.md` section 6, steps 3-8.
8. **Always judge** the picture, frequency readings and battery after a real power cycle: a probe flash resets only the
   core, and leftover FPGA, panel and ADC state from stock hid three bugs on 2026-11-29 (AGENTS.md).
9. **AC Hz with a real signal** (F2 on the meter, `05` works with open leads): a known frequency into the meter jacks
   (a signal strong enough for the meter input; dbscrN found the scope's own cal output too weak) to check the
   Hz/kHz/MHz prefixes and the readings. Stock's `02` (U15 relative, byte 7 bit 6) could be tried on DC V.
10. **Charging bolt on the real screen:** the 5x5 white bolt over the battery icon (drawn only while PB0 is low) is
    small; judge it by eye and say if it needs a bigger or different mark.

## Open, without the owner (Gen Out on CH1, USB, SWD)

- **I2C and SPI decode on hardware:** only host-tested. The generator gives one line, so wire a board with I2C/SPI on
  CH1/CH2, or check the two-channel record read with two generator signals.
- **Decode:** a frame starting under the tag is not shown; a decode that holds a frozen display and refreshes it (about
  2 Hz), if boxes are wanted while running (`internals.md`, "Deep read and decode alignment"); timebases under 200 ns
  in the deep read.
- **Measurements:** a 200 mVpp sine at 1 V/div against stock (below the period comparator's 8-count band). At the new
  lowest ranges one count is 0.4 mV, so the 8-count band is 3.2 mVpp: check frequency on a 10 mVpp signal there.
- **Offset at 0 V input on the lower ranges** (scope, generator off, 1 kHz deep record mean / `:MEASurement:AVERage?`,
  2026-11-30, build 500f8be): 10 mV/div -2.8 / -2.8 mV (0.28 div), 20 mV -3.2, 50 mV -1.9 / -2.6, 100 mV -3.4 / -5.0,
  200 mV -4.5 / -6.9, 500 mV -11 / -18, 1 V +0.6 / +4.6, 2 V +3.4 / +21.7, 5 V +10 / +65 mV. Our `50` at position 0 is
  stock's emulated value at every range (`test_scope_vdiv.c`, which compares `50`/`51` at positions 0, +40, -100 and
  +60 with this unit's record, 360 steps), so the offsets come from the record's position DAC points as stock uses
  them, not from our code: whether stock reads the same on this unit is not known. Check by flashing stock back is
  ruled out, so compare against the owner's memory or a second unit; a per-range offset trim (the ADC's zero) is
  what stock's own self-calibration would fill, and it must not be run (AGENTS.md).
- **V/div while stopped and in roll mode:** stock rescales the stored record with `6C`/`6D` (and `6E`/`6F`, `70`/`71`)
  after a V/div change while stopped, and restarts the acquisition 300 ms after one in roll mode (`internals.md`,
  "Vertical ranges"); ours does neither, which a thousandfold step makes visible.
- **UI:** at -3.5 to -4 div the trace and the ground marker hide under the soft-key line; the cursor-2 tag overlaps the
  measurement panel. A per-item step for the number editor (above).
- **BLE update:** a resent line has not occurred on the scope (the model tests cover it); an update on battery without
  USB; a faster USART0 (about 14 s at 230400 baud for the 140 KB image, 11 s at 460800) needs the bridge, and stock, to
  change too. Windows over USB are possible but gain little (4.2 s, 3 s of it flash).
- **Return to stock through the loader** (`install-recovery.md` section 3) is not built; stock is restored over SWD.
- **Meter extras, per-channel readouts, a meter panel, decoder table view:** see the backlog in
  `ui-openosc-compare.md` and `feature-wishlist.md`.
