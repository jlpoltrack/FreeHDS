# Changelog

Versions are the main image's (`*IDN?`'s last field, System > About). The loader has its own number (`loader V<n>`).
History before 2026-11-30 was squashed (tag `pre-squash-20261130`).

## 0.10 (2026-12-01)

- After an update or at power-on the screen stays dark until the main image's first frame, instead of showing the
  loader's last picture for about half a second (the fault screen lights itself).
- Code and docs trimmed: unused functions, historical plans and research (tag `v0.9` keeps them), one OpenOSC comparison
  (`docs/openosc-compare.md`), `docs/todo.md` with open items only.

## 0.9 (2026-12-01)

Review follow-ups, checked on the loopback:
- Freq, Period, Ctr and Duty keep the count taken with the trace when stopped (the gate counter counts on: they followed
  the live input).
- Measure items from Ctr on are stored in their own byte, so a downgrade to 0.6 keeps the settings and trims.
- Reg 29 with CH2 off carries CH1's coupling in both fields, as stock (no visible difference measured).
- The meter's Settings menu repeats a held key; Restore defaults ends the key beep before its save.

## 0.8 (2026-12-01)

- System > Wake on (Keys only, Meter, Scope, Both; `SYST:POW:WAKE`): activity on the screen on show restarts Dim after
  and Auto off, as OpenOSC #169. Meter: a tenth of the range, an autorange step, OL turning into a value.
- Number editor: leading zeros muted; on the frequency grid Left x10, Right /10, F2 edits digits.
- ZT703S generator nodes (`SOUR:LEV:PROF|LOW|HIGH|PATH`, `SOUR:SQU:DRIV`) answer NAN and -241, as OpenOSC.
- USB counts as attached only while the host sends frames: a pulled cable clears the top bar USB tag and no longer
  keeps the scope from Auto off.
- Measure Span Record follows every stop (a quick Single kept the previous record's values); the Restore defaults box
  closes on a mode change (it stayed armed behind the scope screen).
- On macOS a shot saved while the drive is mounted appears after Eject and replug (documented).

## 0.7 (2026-12-01)

**Renamed OpenHDS** (was OpenScopemeter; repo Hardware-OpenHDS). `*IDN?` now answers `OpenHDS,HDS25S,<serial>,<version>`,
the USB product is `OpenHDS HDS25S` and the drive is labelled `OPENHDS`. Tools-Bench and the BLE bridge accept both names.

Scope:
- Channel coupling DC, AC and GND, a 20 MHz bandwidth limit per channel, Grid on or off, a key beep.
- Timebase Mode Auto, Roll (from 20 ms/div) or Normal; Acquire Mode Peak (peak detect).
- The FPGA's gate counter is the frequency source wherever it has a count: 7-digit Counter and Duty in the panel.
- Measure Span Record: when stopped, max, min, pk-pk, mean and RMS come from the whole 8000-sample record.
- Rows with no hardware path were removed: Invert, Depth (always 8K), CH1 Display (always on), Persistence and Averages.

All screens:
- System opens Settings on the meter (Meter page: trend span, trend graph, auto hold, debug line) and the generator,
  with one System page shared by all three.
- Every menu setting has an SCPI command; OpenOSC's command set is the only dialect (stock's Owon forms are gone).
- Screenshots as PNG made on the device; the Save key keeps 20 in the data flash.
- USB is a composite device: SCPI, a read-only drive (screenshots, calibration, log, settings) and a serial port.

Meter:
- The thermocouple mode is removed: the MCU's sensor cannot serve as the cold junction (about 10 degrees off).
  Settings from 0.6 still load; one left in that mode starts in DC V.

Platform:
- Flash layout V2: the main image in zero-wait flash, settings in the SPI data flash, two loader slots updated by the
  main image (loader V12). Updates over USB or BLE with `oscupdate.py`; BLE flow control (XON/XOFF) at a fixed 460800.
- Review fixes from 2026-11-30 (fault screen, stalled updates end after 30 s, and others: docs/reviews/).
