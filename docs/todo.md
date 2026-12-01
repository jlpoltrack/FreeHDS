# OpenHDS: what's left

Open items only; what is built is in [user-guide.md](user-guide.md), [internals.md](internals.md),
[loader-and-updates.md](loader-and-updates.md) and [CHANGELOG.md](../CHANGELOG.md). `hds.py`, `oscm.py`, `oscupdate.py`,
`loopcheck.py`, `deepcheck.py`, `frontcheck.py` are Tools-Bench `hds25s/tools/`; the SWD and analysis tools are `tools/re/`.
Items about stock or the BLE bridge are in Tools-Bench `hds25s/docs/todo.md`. Rewritten 2026-12-01: the work order, the
overnight-run validation and the checks done since are in git history (tag `v0.9`).

## Needs the owner at the scope

1. **Meter:** DC V (a source, then the leads swapped: screen and `hds.py dmm` agree); a 1 kOhm resistor on 200 Ohm, 2 k and
   20 k; diode and continuity, and when the buzzer sounds (U15 drives it in those modes); a capacitor of known value; mA
   (about 3 mA from the 6632B through 1 kOhm): the red current band, and AC mA near 0 with open leads.
2. **AC Hz** (F2 on the meter) with a known frequency strong enough for the meter input: the Hz/kHz/MHz prefixes.
3. **Lower V/div ranges (10-200 mV) and the attenuator relay:** Gen Out through 50 ohm into CH1, about 6 div at each range:
   amplitude on screen and in the record, the trigger level in volts; 200 mV <-> 500 mV both ways (the relay pulse, *likely*
   latching, never confirmed, and its click); the same on CH2; a power cycle left on a low range.
4. **Battery off USB** at low charge (Tools-Bench `battlog.py` over BLE): linearity below 3.9 V and the `powermgr.h`
   thresholds. PB0 never went high at full charge (2026-11-30): identify the charger IC and watch PB0 with the load low; until
   then the bolt stays on with USB and the -90 mV correction reads about 20 mV low near full. Judge the 5x5 bolt by eye.
5. **The power key during an update:** whether holding it can cut power in hardware (the loader ignores it).
6. **The real screen and keys:** holds, arrow repeat, Auto Setup on real signals and rolling timebases, horizontal position
   (`re/horizontal-position.md`, "Checks on the scope"). The trigger level's number editor starts at 10 mV, but the level is
   whole counts (40 mV at 1 V/div): a per-item step would fix it.
7. **Meter extras built and host-tested only:** the current jack hint's red band (the owner's second HOR press with the
   leads off: current is never selected unasked); trend spans 10 s-1 h with a moving signal, and the span kept over a power
   cycle; auto hold (hold Trig/REL 1 s, connect a source: it holds after about a second with a beep, a new voltage replaces
   it, a few mV of drift does not; are 3 counts and 1 s right for this meter's noise: `METER_AH_STABLE_*`).
8. **Screenshots:** 22 saves (the count stays 20, the oldest goes); a noise-like screen (decode with a fast signal) fits.
9. **Frame by DMA:** after a power cycle the log says `lcd: DMA self-test ok, frames by DMA`, and no `DMA transfer hung` after
   a long run (the CPU takes over by itself if it does).

## Open, without the owner (Gen Out on CH1, USB, SWD)

- **Decode:** I2C and SPI on hardware (a board on CH1/CH2); a frame starting under the tag is not shown; boxes while running
  (a frozen display refreshed about 2 Hz); timebases under 200 ns in the deep read.
- **Interleave trims at 2 V, 5 V and 10 V/div** are not set by hand; Self calibration's image step finds them. Not run yet: a
  second unit, and the offset difference (0.25-0.45 count) and timing skew are untouched.
- **V/div while stopped and in roll:** stock rescales the stored record (`6C`-`71`) and restarts a roll 300 ms after a change
  (`internals.md` "Vertical ranges"); ours does neither.
- **Measurements:** a 200 mVpp sine at 1 V/div against stock; frequency of a 10 mVpp signal at the lowest ranges; the `~`
  mark with a wandering signal at 500 and 200 ns/div (`freqrep.py`).
- **UI:** at -3.5 to -4 div the trace and ground marker hide under the soft keys; the cursor-2 tag overlaps the panel.
- **BLE:** `WAV:FRAM?`'s second 8000-point channel goes as zeros (the 192-byte rest; zoyi_gui is USB-only); an update on
  battery without USB.
- **USB:** the CDC serial port (`*IDN?` over `/dev/cu.usbmodem*`); Windows (drive letter, COM port, WinUSB on interface 0).
- **zoyi_gui's overview strip** is flat until clicked: the scope's side is checked (`zoyiconnect.py`); next its console at
  connect, over USB.
- **Code:** one reply reader for USB and USART0 (both reply paths; `usb.c` has no host test); the RAM candidates marked not done
  in `internals.md` "Static RAM" (about 1 KB of static RAM is left before the stack reservation); AGENTS.md toward 150 lines.
- **UI refresh rate:** 10 Hz now; try 20 and 25 Hz and measure the main loop, meter and USB.
- **Return to stock through the loader** (`install-recovery.md` section 3) is not built; stock is restored over SWD.

## Deferred (owner)

- Waveform CSVs and meter logging on the USB drive (2026-12-01).
- A CH2-alone interleave mode (2026-11-30).
- The backlog of meter extras, per-channel readouts, a meter panel and the decoder table view: [openosc-compare.md](openosc-compare.md).
