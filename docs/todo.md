# OpenHDS: what's left

Open items only; what is built is in [user-guide.md](user-guide.md), [internals.md](internals.md),
[loader-and-updates.md](loader-and-updates.md) and [CHANGELOG.md](../CHANGELOG.md). `hds.py`, `oscm.py`,
`loopcheck.py`, `deepcheck.py`, `frontcheck.py`, `tbcheck.py`, `vdivcheck.py`, `refcheck.py`, `forcecheck.py`, `fpgarate.py` are Tools-Bench `hds25s/tools/`; the SWD and analysis tools are `tools/re/`.
Items about stock and bench measurements (battery runtime, the bridge's current) are in Tools-Bench `hds25s/docs/todo.md`. Rewritten 2026-12-01: the work order, the
overnight-run validation and the checks done since are in git history (tag `v0.9`).

## Needs the owner at the scope

1. **Meter:** the red current band, and AC mA near 0 with open leads. Checked with the owner 2026-12-03 (screen and SCPI
   agree): DC V 2.497 V and -2.496 V swapped; 1 kOhm 997.5 Ohm on 2 k and 20 k, OL on 200 Ohm; continuity 0.07 Ohm with the
   beep, none at 1 kOhm; a Schottky diode 0.369 V, OL reversed; 470 uF read 422-430 uF (settles in about 10 s); DC mA
   2.45 mA from 2.497 V through 1 kOhm. A range change downward steps up through every range (about 4 s, as the Range key).
   `SYST:DMM:RANG:LIST?` in capacitance repeats 20 nF and 2 mF (stock's labels for chip ranges 0 and 1, and the 2 mF cap):
   find what range 0 really is, then list each range once.
2. **Battery off USB** at low charge (Tools-Bench `battlog.py` over BLE): linearity below 3.9 V and the `powermgr.h`
   thresholds. PB0 never went high at full charge (2026-11-30): identify the charger IC and watch PB0 with the load low; until
   then the bolt stays on with USB and the -90 mV correction reads about 20 mV low near full. Judge the 5x5 bolt by eye.
3. **The power key during an update:** whether holding it can cut power in hardware (the loader ignores it).
4. **The real screen and keys:** holds, arrow repeat, Auto Setup on real signals and rolling timebases, horizontal position
   (`re/horizontal-position.md`, "Checks on the scope").
5. **Meter extras built and host-tested only:** the current jack hint's red band (the owner's second HOR press with the
   leads off: current is never selected unasked); trend spans 10 s-1 h with a moving signal, and the span kept over a power
   cycle; auto hold (hold Trig/REL 1 s, connect a source: it holds after about a second with a beep, a new voltage replaces
   it, a few mV of drift does not; are 3 counts and 1 s right for this meter's noise: `METER_AH_STABLE_*`).
6. **Screenshots:** 22 saves (the count stays 20, the oldest goes); a noise-like screen (decode with a fast signal) fits.
7. **Frame by DMA:** after a power cycle the log says `lcd: DMA self-test ok, frames by DMA`, and no `DMA transfer hung` after
   a long run (the CPU takes over by itself if it does).

## Open, without the owner (Gen Out on CH1, USB, SWD)

- **Decode:** I2C and SPI on hardware (a board on CH1/CH2); a frame starting under the tag is not shown; boxes while running
  (a frozen display refreshed about 2 Hz); timebases under 200 ns in the deep read.
- **Interleave trims at 2 V, 5 V and 10 V/div** are not set by hand; Self calibration's image step finds them. Not run yet: a
  second unit, and the offset difference (0.25-0.45 count) and timing skew are untouched.
- **Measurements:** a 200 mVpp sine at 1 V/div against stock; the `~`
  mark with a wandering signal at 500 and 200 ns/div (`freqrep.py`).
- **UI:** at -3.5 to -4 div the trace hides under the soft keys (the FPGA's layer shows only where the MCU draws 0; the
  ground and trigger markers are drawn over the keys since 2026-12-02).
- **BLE:** an update on battery without USB.
- **USB:** Windows (drive letter, COM port, WinUSB on interface 0). The CDC serial port works on macOS (2026-12-02: `*IDN?`,
  the screen readout and a 38,518-byte `DISP:DATA?` in 0.8 s over `/dev/cu.usbmodem*`).
- **zoyi_gui's overview strip** is flat until clicked: the scope's side is checked (`zoyiconnect.py`); next its console at
  connect, over USB.
- **Code:** one reply reader for USB and USART0 (both reply paths; `usb.c` has no host test); the RAM candidates marked not done
  in `internals.md` "Static RAM" (about 1 KB of static RAM is left before the stack reservation).
- **UI refresh rate:** 30 Hz since 2026-12-02 (`DRAW_MS` 33, `CHECK_MS` 10; measured: 28.7 frames/s with the readouts
  changing, the loop 953 passes/s against 996 at 10 Hz, U15 and USB unchanged). Left: the battery current against 10 Hz
  (PPK2); estimated under 10 mW more against the scope's 2.35 W, only while the screen changes.
- **Return to stock through the loader** (`install-recovery.md` section 3) is not built; stock is restored over SWD.

## BLE bridge (`bridge/`)

- **Scope-off deep sleep:** after the next real power-off of the scope, `tools/c3update.py --stats` should read
  `off_sleeps`/`gpio_wakes` = 1/1 (the 1 ms scope-off check is installed and checked with five screenshots in a row,
  2026-11-30, but not through a power-off).
- **False wakes:** the scope's TX line (GPIO4) has no external pull-down; the internal one (~45 kΩ) held it through a
  long scope-off period on USB (1 GPIO wake, 0 false). If false wakes ever show, fit 100 kΩ (1 MΩ is weaker than the
  internal pull).
- Decided (owner, 2026-11-24): no pairing and no dropped-link update test; a hobby project, risk accepted
  ([bridge-ota.md](bridge-ota.md), Security).

## Deferred (owner)

- Waveform CSVs and meter logging on the USB drive (2026-12-01).
- A CH2-alone interleave mode (2026-11-30).
- The backlog of meter extras, per-channel readouts, a meter panel and the decoder table view: [openosc-compare.md](openosc-compare.md).
