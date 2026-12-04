# FreeHDS: what's left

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
4. **Meter extras built and host-tested only:** the current jack hint's red band (the owner's second HOR press with the
   leads off: current is never selected unasked); trend spans 10 s-1 h with a moving signal, and the span kept over a power
   cycle; auto hold (tap Trig/REL, connect a source: it holds after about a second with a beep, a new voltage replaces
   it, a few mV of drift does not; are 3 counts and 1 s right for this meter's noise: `METER_AH_STABLE_*`).
5. **Screenshots:** 22 saves (the count stays 20, the oldest goes); a noise-like screen (decode with a fast signal) fits.
6. **The screen in bands** (`frame.c`, 2026-12-03): checked on the scope over USB (screens, no wipe or tear, the power-off
   box, loop rate and reply times: `internals.md` "Frame path"; loader V16 written to slot B and it took the next update
   over USB). Left: a web-panel session over BLE without lost lines (`blelog.py`); loader V17's own screen (F1 held at
   power-on; its title and USB strings say FreeHDS); the meter's and generator's frame times from the `ui:` lines
   after a power cycle (`tools/respcheck.py --screen meter|gen --log`).
7. **Save on Single** (2026-12-03): checked over BLE with Force trigger (`tools/singlesave_check.py`: one shot on, none
   off; the shot shows STOP and the captured trace). Left: a capture by a real trigger (a signal on CH1); a re-armed
   Single within 0.7 s saves nothing; the setting kept over power-off.
8. **Decode > View Table** (2026-12-03): host-tested; on the scope with a real UART, I2C and SPI signal: rows, times from
   the trigger against the strip's boxes when stopped, scrolling while running.
9. **High contrast** (System > Colours, 2026-12-03): the owner found it readable. Left: kept over
   power-off; Restore defaults gives Standard. Daylight and Night were dropped (owner): the plot area is the FPGA's
   black, and C2, C3 and C7 colour the traces and grid as well as our channel and frame colours.
10. **Meter log and waveform CSVs** (2026-12-03, host-tested): the FAT16 drive mounted on macOS (and Windows) with
    `METERnnn.CSV` and `WAVnnnn.CSV` opening in a spreadsheet (and the 330 MB volume mounting on Windows); a log over a
    sector edge (6 min at 1 s) and its REC mark (done 2026-12-03 over BLE); a second log beside the first;
    a Save while stopped gives the CSV with the right volts and times (against `WAV:DATA?`), and Save right after says
    Busy until it is stored; a long log (hours) with the screen dimmed and auto off set.
11. **Meter keys** (2026-12-03): F1/F2 taps checked over BLE; Down/Up showing and hiding the trend and Left/Right its
    span not yet. Left for the owner (a current function puts a shunt across the leads): holding F1 for DC A and F2 for
    AC A, F1/F2 taps between A and mA, F1/F2 held again, F3 and F4 leaving current, and a tap never selecting current.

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
- **Code:** the RAM candidates marked not done in `internals.md` "Static RAM" (about 31 KB of static RAM is free above the stack reservation since the bands).
- **UI refresh rate:** 30 Hz since 2026-12-02 (`DRAW_MS` 33, `CHECK_MS` 10; measured: 28.7 frames/s with the readouts
  changing, the loop 953 passes/s against 996 at 10 Hz, U15 and USB unchanged). Left: the battery current against 10 Hz
  (PPK2); estimated under 10 mW more against the scope's 2.35 W, only while the screen changes.

## BLE bridge (`bridge/`)

- **Clock drift while off** (2026-12-04, [bridge-ota.md](bridge-ota.md) "Clock"): the 17.5 MHz RC / 256 and the learned
  rate are installed; read the drift after a night off (`tools/clockcheck.py --ble`, set the night before with `--set`),
  then after a second night (the rate is learned when a host sets the time after 2 h of sleep). Measure the deep-sleep
  current against the 136 kHz RC (PPK2). If still too far off: a 32 kHz crystal, a periodic wake to recalibrate, the host
  tools setting the time on connect.

- **Scope-off deep sleep:** after the next real power-off of the scope, `tools/c3update.py --stats` should read
  `off_sleeps`/`gpio_wakes` = 1/1 (the 1 ms scope-off check is installed and checked with five screenshots in a row,
  2026-11-30, but not through a power-off).
- **False wakes:** the scope's TX line (GPIO4) has no external pull-down; the internal one (~45 kΩ) held it through a
  long scope-off period on USB (1 GPIO wake, 0 false). If false wakes ever show, fit 100 kΩ (1 MΩ is weaker than the
  internal pull).
- Decided (owner, 2026-11-24): no pairing and no dropped-link update test; a hobby project, risk accepted
  ([bridge-ota.md](bridge-ota.md), Security).

## Features the owner wants (2026-12-03)

A portable scope: FFT, Bode, X-Y, math, masks and the pulse-width or runt trigger are of little use here (owner). Logging on
the USB drive is built (item 10 above).

From Kerry Wong's HDS272S/HDS2102S reviews (2026-12-04, owner chose these):

- **A user's own generator shape:** the unbuilt `SOUR:ARB:DATA` ([openosc-compare.md](openosc-compare.md) item 6); the
  library of stock's shapes is built (2026-12-04).
- **High-voltage mark on the scope:** built for the meter (2026-12-04); the scope's channel peak with the probe factor
  could show it too.
- **Built 2026-12-04, check on the scope:** Measure > Amplitude against Pk-pk on a sine (Gen Out on CH1); the
  generator's Load at 50 Ω with a 50 Ω feed-through (the figures should match the scope's reading); the library
  shapes on the scope at 1 kHz and 1 MHz (Arb, each Wave); the meter's mark on a live source above 48 V DC or 30 V AC.

## Deferred (owner)

- Not to be built (owner, 2026-12-03): the meter's reading on the scope screen and a Power view (research: COM is isolated
  from the BNC ground at DC, and the meter shares no pin, relay or register with the scope; git history of this file), and
  a return to stock through the loader (stock goes back over SWD, `restore-app`).

- A CH2-alone interleave mode (2026-11-30).
- Per-channel readouts in the footer (OpenOSC's; we have the panel for one channel or both) and the rest of the meter
  extras (numbers on the bar scale; [openosc-compare.md](openosc-compare.md) item 8). The meter panel is done: System on
  the meter opens Settings with its Meter page.
