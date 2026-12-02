# Changelog

Versions are the main image's (`*IDN?`'s last field, System > About). The loader has its own number (`loader V<n>`).
History was squashed on 2026-11-30 and again on 2026-12-01 (the old commits: tags `pre-squash-20261130`, `pre-squash-20261201`).

## 0.11 (2026-12-02)

- Screens refresh up to 30 times a second (was 10): menus, keys, cursors and readouts respond sooner; the traces are the
  FPGA's and unchanged. Measured: the main loop 4 % slower, the meter and USB unchanged.
- Generator amplitudes of 10-19 mVpp come out as set (stock's calibration gave 20 mVpp below its first point). Checked
  with them: the frequency reads 998-1000 Hz for a 1 kHz sine of 10 mVpp at 10 mV/div.
- V/div while stopped rescales the stored record about its position (FPGA `6C`-`71`, as stock), and the measurements and
  waveform replies keep the V/div it was taken at; rolling, a V/div change restarts the acquisition 300 ms later.
- At -3.5 to -4 div the ground and trigger markers show over the soft keys instead of under them; with the cursors on, the
  measurement panels start below the time cursors' tags (tag 2 covered the panel's title).
- The trigger level's number editor steps at least one count (40 mV at 1 V/div at the tip), so every Up/Down press moves the
  level; before, 10 mV steps were rounded away.
- Force trigger (Trigger and Analyze menus, `TFOR`/`TRIG:FORC`): one frame now without a trigger, through FPGA register 30
  (stock's, now understood); a waiting Single capture completes.
- README and AGENTS.md tightened; `tools/loc_report.py` (lines per area).
- Meter: the AC Hz title is "AC Freq" (the longer one ran into the range); AC frequency confirmed on the unit.
- Auto Setup with no signal sets the trigger level to 0 V instead of keeping the old one, which could miss the next
  signal (V/div, timebase and sweep still come back).
- Measure > Source Both (`:MEAS:SOUR BOTH`): CH1 and CH2 panels side by side, the first 4 items each; kept in the
  settings record's former thermocouple byte (0 = one panel, so older records and builds are unaffected).
- Measurement panel: a space between value and unit (`250.0 Hz`); the counter (`Ctr`) at 5 digits (`1.0000 kHz`), as
  more would only show the scope's own clock error.
- Docs: the probe compensation terminal (3.3 V, 1 kHz, always on, needs no firmware) in `docs/hardware/README.md`.
- Auto Setup keeps each channel's position and picks a V/div at which the trace stays on the screen there (it used to
  fit the signal around 0 V, so a moved trace clipped).
- Timebases: 5 ns to 10 s/div, every one checked on the scope (Tools-Bench `tbcheck.py`), so the footer's `EMU` tag
  is gone; stock's 20 s-1000 s are dropped (a stored one loads as 10 s).
- `WAV:DATA`'s time axis: t = 0 is the trigger as measured (it was 32 samples off, up to 255 at 5-100 ns/div, and
  ignored the position's true samples per column at 500 ns); `TIM:OFFS` is in seconds at 25 columns a division (it
  moved the trace 1.2 times as far). `:DEBug:WINDow?` adds the capture's pre, post, fine delay and trigger sample.
- Reference waveforms R1-R4 (Settings > Reference, `:REFerence`): Save keeps a channel's screen trace in the data flash
  (kept over power-off and updates), drawn in violet where it was seen (Fixed) or at its channel's V/div and position now
  (Follow, `:REFerence<n>:FOLLow`); which ones show and follow is kept in the settings. The
  FPGA's own reference slots showed nothing when loaded as stock does, so the firmware draws them.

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
