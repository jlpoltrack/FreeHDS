# OpenHDS: what's left

Open items only; what is built is in [user-guide.md](user-guide.md), [internals.md](internals.md) and
[loader-and-updates.md](loader-and-updates.md). `hds.py`, `oscm.py`, `oscupdate.py`, `blelog.py`, `loopcheck.py`,
`deepcheck.py` and `camshot.py` are Tools-Bench `hds25s/tools/`; `fpgashot.py`, `mcuflash.py` and the other SWD and
analysis tools are in `tools/re/`. Items about stock or the BLE bridge are in Tools-Bench `hds25s/docs/todo.md`.

## Order of work (owner, 2026-11-30)

1. **The Fable review, to the end** ([reviews/2026-11-30-codebase.md](reviews/2026-11-30-codebase.md)): done C2-C7 and the
   stale `test_record` (C8 was a false finding); C10, L1, L2 and the host bugs (`oscupdate.py` RUN check and window,
   `c3update.py` lock, the bridge's static FIFO), installed 2026-11-30. Noticed then: over BLE, `WAV:FRAM?`'s second
   8000-point channel doesn't fit the 192-byte rest and goes as zeros (`zoyi_scpi.c` `frame_more`; the GUI is USB-only). Then: migration removal with loader V11 (C1, C9, drop the `GFX_FAST`/`LCD_DMA`
   forks); the OpenOSC command switch (`openosc-scpi-compare.md`, one command per job, items 1-6 there, `DISP:DATA?` as BMP
   for zoyi_gui); cleanup (AGENTS.md trim, tests at -O2 and into CI, fault handler, dead code, triage of the 14 "possible"
   findings); restructuring (one owner per shared buffer, one reply reader, `scope.c`/`scope_ui.c` split, one generator UI).
2. **Then the muted menu rows** ([muted-settings.md](muted-settings.md)): build CH1 Display, AC/GND coupling, Peak, Averaging,
   4K/8K depth, record-span measurements, Duty, Key beep, and fix Generator Shape (stale guide; the menu path turns the output
   on). Investigate on the scope: Invert, BW limit, forced roll, the gate counter, persistence, grid (each row names its test;
   coupling, BW limit and invert need Gen Out on CH1).
3. **Done 2026-12-01 (installed; owner to try):** System opens Settings on all three screens, with that screen's pages plus one shared
   System page (owner's proposal 2026-11-30; meter: trend span, thermocouple, auto-hold, debug line; generator: what its
   screen doesn't show).
4. **Done 2026-12-01: all temperature functionality removed** (owner, 2026-12-01; records with the old thermocouple block or function still load): thermocouple mode read
   about 10 degrees off, and the MCU's sensor can't serve as the cold junction (not a code problem). Goes: `tcmeter.c`, the meter's
   TEMP function and screen, `CONF:TEMP` and `SYST:DMM:TEMP:*`, `:DEBug:TEMP`, the settings fields (a `VERSION` bump or a block
   left as spare), the user guide, the host library's TEMP entries.
5. **Done 2026-12-01:** renamed OpenHDS (repo Hardware-OpenHDS), `CHANGELOG.md`, tag v0.7. Later: the macOS drive does not mount by itself (`diskutil mount`
   works; **not reproduced 2026-12-01**: it mounted at plug-in and after each of five reboots. Found instead: a Save does not
   reach a mounted drive on macOS. It sends no command while idle (0 in 10 s), and a read answered "medium changed" or
   "no medium" only stalls and keeps the old list; only a re-attach shows the new shot. Owner chose to document Eject and replug:
   user guide, internals), the display timeout counting only keys (**done 2026-12-01**: System > Wake on, `SYST:POW:WAKE`, as OpenOSC #169), a Save hold of 854 ms (expected 300-600)
   and a 30 ms longest step (**explained 2026-12-01**: 849 ms again, of which 610 ms waiting for the FPGA's A4 flag, about one
   block of 40 per display refresh, plus the 100 ms settle; the log now says `screen read: 40 blocks, N ms waiting`. The FPGA
   sets it; the 30 ms step is a block that waited two refreshes, and keys and USART0 queue meanwhile), waveform CSVs and meter logging on the USB drive.

## For the owner: validate (overnight run 2026-11-30)

Nothing from the overnight run is on the scope: every main image since loader V11 carries the V11 loader blobs, and
loader changes are not installed unattended. The scope still runs the image installed before the run (`*IDN?` 0.6,
loader V10, stock-era `:MODe` dialect); it was left on its meter screen, link up. The generator was not touched.
Commands run from Tools-Bench `hds25s/` with its venv active; `APP` is
`../../Hardware-OpenHDS/build/release-check/arm/app.bin` (build it with `tools/release_check.sh` at `ed54c07` or later).
On any failure: hold F1 at power-on (loader screen), install the previous image with `oscupdate.py`, and note it here.

1. **Install (loader V11 rides along):** `python tools/oscupdate.py $APP`, then `python tools/oscm.py status` and
   `python tools/hds.py query "*IDN?"`: `OpenHDS,HDS25S,...`. `python tools/oscm.py slots`: within a minute the
   slot that did not start this boot holds V11 (`oscm.py log`: the loader manager's write). Power-cycle; `oscm.py slots`:
   V11 started (7th field). The other slot keeps V10 as the rollback loader (an equal version is never rewritten).
   *Done 2026-12-01 over BLE (15.7 s, 0 resent): A = V11, B = V10, started by slot A; power-off dark and clean.*
2. **F1 at power-on:** the loader screen, backlight and panel up (item 7 below), `V11` in a corner, Play/Pause blinking;
   F1 again starts the image. **F2 at power-on:** boots through the other slot (`oscm.py slots`, 7th field).
3. **C9:** right after the F2 boot through B (V10, which passes no slot word), leave the scope 2 minutes, then `oscm.py slots`:
   last write `NONE`, A still V11. The C9 path proper (a V11+ loader naming its slot on a rollback boot) needs both slots at
   V11 or later; it is covered by `test_loader_mgr` until the next loader version is installed.
   *Done 2026-12-01: F1 showed the V11 loader screen; F2 booted through B (started by `?`), 136 s up: last write NONE, A = V11.*
4. **C1, a stalled update:** `python tools/oscupdate.py $APP` and Ctrl-C after a few seconds of progress. On the scope the
   power key does nothing for about 30 s, then the loader shows the update failed and the power key works again (hold it:
   off). Power on: the image is cut, so the loader stays; rerun `oscupdate.py $APP` to finish.
   *Done 2026-12-01 over BLE: killed at 41 %, "Update failed" after the timeout, the power key switched off, the loader stayed
   at power-on, reinstalled in 17.2 s.*
5. **Fault screen (P10):** `python tools/hds.py query ":DEBug:FAULT"`: a red box with PC, LR, CFSR, HFSR, BFAR (CFSR
   `00010000`, an undefined instruction), then the scope powers off after about 19 s. Power on: normal boot.
   *Done 2026-12-01 over BLE: the fault box showed, then the scope powered off (the BLE sender sees the link drop).*
6. **OpenOSC commands on the scope** (built and host-tested only): `python -m unittest discover -s tests` passes offline;
   then on the scope `python tools/hds.py status`, `hds.py dmm -n 5 --func DCV` (meter screen first: `hds.py query "SYST:MODE DMM"`),
   `hds.py awg` (shows the generator; leave `OUTP` off unless Gen Out goes to CH1), `hds.py capture`, `hds.py meas`.
   With Gen Out on CH1: `python tools/loopcheck.py` and `python tools/deepcheck.py`, both passing as before the switch
   (decode via `DEC:RES?`/`DEC:DATA?`). The temperature toasts are dropped from the list: the feature goes (work order item 4).
   *Done 2026-12-01: 80 offline tests; over BLE `status`, `awg`, meter queries and `dmm`; over USB loopcheck timebases (22/22)
   and decode (4/4), deepcheck gaps (no step) and window (all at the firmware's start), `status`, `meas`, `capture`. Seen: the
   first `*IDN?` over BLE after a boot got no reply (the retry did), and USB's error queue then held `-363 Input buffer
   overrun`: look into it.*
7. **zoyi_gui:** `~/Downloads/ZoyiGUI.app/Contents/MacOS/zoyi_gui cu.usbmodem13403` (Show all serial ports if needed):
   trace, timebase, V/div, trigger, run, single, stopped record, the meter view; the screenshot is `DISP:DATA?`'s BMP
   (the app rejects a PNG); `pump N f/s` in its console.
   *Done 2026-12-01: trace (1 kHz, 5.04 Vpp, RMS 1.77 V, FC1 1.000000 kHz), controls, stop/single, screenshot (BMP) and the
   meter view work. The overview strip showed a flat line with a notch until it was clicked, then the record: check which
   query the app makes for it at connect.*
   *zoyi_gui's generator panel sends ZOYI-only queries (`SOUR:LEV:HIGH?`, `:LOW?`, `:PATH?`, `:PROF?`, `SOUR:SQU:DRIV?`):
   -113 here, so the panel shows `Path ERROR`. To do: answer them `NAN` as the other probes in `zoyi_scpi.c`, so the app hides
   those rows. Its frequency box accepted 10 MHz on Square; the scope kept 1 kHz (refused).*
   *The number editor's leading zeros are too faint (owner, 2026-12-01: missed at a glance, so a frequency change looked like
   many presses): draw them so the digits to the left are seen, and mark the selected digit clearly (`src/ui/widgets.c`
   number editor; check in the preview). Proposed, owner to decide: Left/Right on the 1-2-5 grid jump a decade.*
8. **Generator menu (one generator UI):** Settings > Generator > Shape with the output off: the output stays off (it
   used to turn on); Frequency/Amplitude/Offset limits as on the generator screen.
   *Done 2026-12-01: shape changes from the menu left the output off; Square stopped at 5 MHz.*
9. **Muted rows** ([muted-settings.md](muted-settings.md), each row names its test), Gen Out on CH1 (1 kHz sine 1 Vpp):
   Invert, BW limit (`:DEBug:FPGA 2E`), forced roll (`26 1` at 20 ms/div), the gate counter (`41`-`48`), persistence,
   grid (`:DEBug:FPGA CD 0`), AC/GND coupling.
   *Done 2026-12-01: results in [muted-settings.md](muted-settings.md) "Measured on the scope". Build: coupling, BW limit,
   roll both ways, the gate counter, persistence, grid (frame and grid as one), key beep. Invert by display gain fails.*
10. **Backlight at power-off:** hold the power key to the end of the box: the screen goes fully dark at once (`0xAD` = 0, not
    yet seen on the scope), then off. Auto off and battery cut-out keep their lit box.
    *Done 2026-12-01 (with step 1's power cycle): dark and off without issues.*
11. **C3 (Self calibration gives back the trigger level):** trigger level 5 div above 0 V on CH1 (at 1 V/div: `hds.py set --ch 1 --scale 1 --trig-level 5`),
    System > Self calibration, step 1 with inputs open, Back at step 2: the level is where it was (`hds.py status`).
    **C7 (power key on the generator screen):** open the number editor on Frequency, tap the power key (0.25-1 s): the edit
    stays open, only the screen redraws.
    *Done 2026-12-01: C3 with CH1 at -3 div and the trigger at +6 V (5 div above 0 V needs a moved trace: the level is clamped
    to the screen): after the zero step (about 30 s) and Back, both came back. C7: the editor stayed open.*
12. **Idle settings:** `hds.py query "SYST:DISP:TIM?" "SYST:DISP:DIM?" "SYST:POW:TIM?"` match the menu; check that the dim
    timer counts only keys (USB traffic alone should not keep the screen bright).
    *Done 2026-12-01: 60 s, 6 %, auto off 0; 80 s of USB queries without keys: the screen dimmed.*
13. **Possible-finding fixes needing the scope:** P6, `oscm.py status` `readout_timeouts` in Normal sweep with no trigger
    for a minute (should stay 0 or count slowly, the screen keeps drawing); P1, `oscupdate.py` over USB and `--ble` both
    still enter the loader (DMA stopped before the jump); P14, `python tools/baudtest.py` over BLE 5/5.
    *Done 2026-12-01: P6, 60 s of Normal sweep without a trigger at 1 us/div: no new readout or timeout, about 1,000 loops a
    second. P1: updates entered the loader over BLE (three) and USB (8.7 s). P14: baudtest 5/5 whole, bridge drops 0.*

**Follow-ups from the validation (2026-12-01):**
- The first `*IDN?` over BLE after a boot got no reply and USB's error queue then held `-363`; the scope counted one framing
  event. Lead: since P14 a framing error drops every line of its pass, so a glitch as the bridge wakes may cost the first
  command. Check `:SYSTem:UART:BAUD?` counters right after a boot, before and after the first BLE command.
  **Checked 2026-12-01:** after a power cycle, the first BLE `*IDN?` (minutes later) answered, framing events 0, no error:
  not reproduced. Guarded on the host: Tools-Bench `HDS25S(ble=...)` asks `*IDN?` first, twice at most (`wake()`).
- zoyi_gui's generator probes (`SOUR:LEV:*`, `SOUR:SQU:DRIV?`): **done 2026-12-01**, `NAN` and `-241` as OpenOSC on its other model
  (was `error` and `-113`). Its overview strip at connect: the scope's side checked 2026-12-01 (Tools-Bench
  `zoyiconnect.py` replays the app's connect sequence: the first `WAV:ENV? 400` holds the whole record, no flat bucket);
  next, with the app over USB: its console's `.` lines at connect, to see which state leaves the strip flat.
- The number editor's faint leading zeros: **done 2026-12-01** (muted colour, was the frame colour); the decade jump: **done 2026-12-01** (owner: Left x10, Right /10 on the grid, F2 to digits).
- `:DEBug:FPGA` takes a decimal register number: **done 2026-12-01** (`docs/scpi.md`).
- Then the work-order items: the muted rows to build (muted-settings.md "Measured on the scope"), and removing temperature.

**What the run did** (commits `c9a3f2b` to `ed54c07`, all pushed; every one passed `tools/release_check.sh` and the
Tools-Bench hds25s tests): removed layout V1 and the migration (1a); loader V11 with C1 and C9 (1b); moved every SCPI
command to OpenOSC's set and the host library with it (item 2); the possible findings triaged, nine fixed, a fault screen,
host tests at -O2 with shots and loader_update in CI, dead code, AGENTS.md 467 to 264 lines (learnings in
`docs/learnings.md`) (item 3); `res.c` for the shared-resource gates, `scope_meas.c` and `selfcal_ui.c` split out, one
generator UI (item 4; register writes identical by `regtrace.py`); 1,016 B of RAM back and a candidate list in
internals.md "Static RAM" (item 5); the thermocouple toasts (item 6). **Left:** one reply reader for USB and USART0 (rewrites
both reply paths; `usb.c` has no host test, so it waits for a session with the scope); the RAM candidates marked not done;
AGENTS.md further toward 150 lines (what is left is rules); the Tools-Bench AGENTS.md hds25s part was rewritten for the
dialect, not shortened.

## Needs the owner at the scope

1. **Meter:** DC V about +2.95 V from the second meter's diode output, then the leads swapped (screen and `hds.py dmm`
   agree, range `20V`); a 1 kOhm resistor (about 986.7 Ohm, `RANG?` `2` (2 kΩ); then `RANG 3` (20 kΩ) and `RANG 1` (200 Ω): OL on
   200 Ohm); diode and continuity with a diode and a short, and **when the buzzer sounds** (our firmware never writes the
   FPGA buzzer register `0xAB`, so a beep means U15 drives it); a capacitor of known value; mA (about 3 mA from a 6632B
   through 1 kOhm, `hds.py dmm --func DCMA`): the red current band, and that AC mA reads near 0 with the leads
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
   **PB0 never went high at full charge** (2026-11-30: cell 4.19-4.21 V on the meter for over an hour, PB0 still low, ADC still
   about 70 mV above the cell): likely the running scope's own draw keeps the charger out of termination, or PB0 means
   "USB present". Identify the charger IC (photo near the USB socket or the cell connector) and watch PB0 with the load low.
   Effect today: the bolt stays on USB, and the -90 mV correction reads about 20 mV low near full.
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
11. **Thermocouple mode and the MCU sensor** (built 2026-11-30, host-tested only): after a power cycle, `:DEBug:TEMP?`
    must answer about `<room degC>,1800` (counts near 1800 at 25 degC; a reading of 0 or 4095, or one equal to ch13's
    count, means IDATA2 is not the third rank or the sensor is off: `battery_init`'s `ADC0_ISQ` = `0x2835E0`) and the
    battery percentage must read as before. Set `:DEBug:TEMP:OFFSet` against another thermometer. Then a type K
    thermocouple in V/COM (polarity both ways), F1 to `°C`: room temperature within the sensor's offset, a warm
    finger on the tip rises (about 0.25 degC a count); an unplugged thermocouple reads about 0.1 mV (not detectable); a mV source (the 6632B through a
    divider) at 4.10 mV with a fixed 25.0 junction should read 100.1 degC on K; the offset of U15's DC mV
    (0.12 mV with open leads: shorted leads would show the real zero, and a zero setting is not built); high
    resolution against a slow warm-up (does the 3 s filter show 0.01 degC changes, and does the latched junction keep
    the trend flat while the board warms). Not done: VREFINT (ch17) to correct the sensor for VDDA, a thermocouple
    zero (shorted leads), type N/R/S/B. °F is built (Right key, `SYST:DMM:TEMP:UNIT`): check its screen and the REL delta (x1.8).
12. **Flash zones** (built 2026-11-30 from the manual, `internals.md` "Flash speed"; not measured; since V2 the whole image is in the fast
    area, so this checks the loaders instead: item 18): after a power cycle the
    log's `ui: scope draw N us` should be lower than before (6.5-8.8 ms in the earlier logs; item 19 has the numbers since the memset fix), and
    `status.loops` per second no worse. Optional: set `0x4002103C` bit 7 over SWD (`CEE`, untested, undocumented; read
    first, write only that bit) and compare `ui: draw` after a re-boot of the screen; clear it again if anything looks off.
13. **Autorange false frame** (built 2026-11-30, host-tested only): no dedicated check planned (owner, 2026-11-30). If a stray
    value ever shows in Min/Max at a range change, raise `METER_JUMP_SKIP` or skip until the count changes.
14. **Current jack hint** (built 2026-11-30): wording settled, `A jack` and `mA jack` as the case marks them (owner). Left: one look at
    the red band, which needs the owner's second HOR press with the leads off (AGENTS.md never selects current unasked).
15. **Trend spans** (built 2026-11-30, host-tested): on the meter screen (CH1/2 for the trend view) Up/Down through 10 s, 1 min, 10 min,
    1 h with a signal that moves (a pot on the 6632B): the bar of a column should cover the noise at the longer spans; check the 10 s
    span's 42 ms columns (the reading only changes about twice a second, so most columns are one point) and that the span survives a
    power cycle (a record of 120 bytes, from an earlier build, must load with the 1 min default).
16. **Auto hold on the scope** (built 2026-11-30, host-tested; the beep and the timing are guesses): first the buzzer alone, which selects nothing: `oscm.py fpga AB 1`
    then `oscm.py fpga AB 0` (the guard allows `0xAB`): a short beep is the register the code pulses for 100 ms, none means the buzzer is elsewhere. Then on
    the meter screen, DC V with a source (the 6632B at 3 V, or a battery): hold Trig/REL 1 s (the toast says `Auto hold`, the bar `AUTO HOLD` muted), connect the source: about a second
    later the reading holds with a beep and `AUTO HOLD` lights; lift the leads (OL then 0): the reading stays; connect another voltage: it
    replaces the held one after a second; a drift of a few mV (inside 10 counts) does not; Back clears Min/Max/Avg; Play (tap) lets go;
    held again turns it off. Check `SYST:DMM:HOLD:MODE?` over USB and, in resistance, a resistor then the open leads. Judge whether 3 counts is steady enough on this
    meter's noise (`METER_AH_STABLE_COUNTS`) and 1 s long enough (`METER_AH_STABLE_MS`).
17. **C1: settings in the data flash: done** (2026-11-30, on the scope; SPI clock since raised to 30 MHz, to be checked as above): JEDEC C84017 at 15 MHz, the record came across
    byte for byte (`ring=` and `internal=` equal), trims, MCU offset and unit tag unchanged, a change kept over a reboot,
    85 saves with no error (program about 0.1 ms). Left: H7 (a power cut during a save) is host-tested only.

18. **C2: layout V2 and the migration: done** (2026-11-30, all over BLE on the cell at 4.04 V): the data-flash erase
    15-31 ms (`dflash-etest` verify ok; its `loop=stalled` was a 15.6 ms gap, one UI frame, shorter than the 31 ms
    erase, so the loop kept running: read the verdict against `erase_us`); slow flash about 2-4x the zero-wait area
    (a word read about 19 cycles more), slot scan 10.2 ms (V1: 7.8); the V7 loader rehearsed from A' at 6.8 kB/s; stage 0
    rewritten, N installed, slots 7/7, settings ring unchanged, trims kept, draw 6.6 ms. The migration code was deleted
    on 2026-11-30 (overnight run; tag `layout-v1-migration`, loader and stage 0 bytes unchanged). Left: F1/F2 at
    power-on in the new layout (in the owner's validation list below).

19. **Frame by DMA, faster draw** (built 2026-11-30, host-tested and emulated only; assumptions in `internals.md` "Frame path"):
    flash, power cycle, then `oscm.py log`: `lcd: DMA self-test ok, frames by DMA` (FAILED means the pairing or the channel is
    not as assumed: frames then go by the CPU and nothing is lost), `lcd: first frame by DMA in N us` (expect about
    3,200-3,400), and the scope's `ui: scope draw N us = clear + fill + text + rest` (expect about 2,000 total, from 6,600;
    the meter and generator lines come on their first visit). Then: (a) `status.loops` per second with the screen
    changing (a signal and the cursors, `oscm.py status` in a loop) against the build before; (b) screenshots (`oscm.py shot`)
    during menu use and the generator's number editor, every few frames: any torn rows, stripes or old pixels mean the
    FPGA does not take register accesses between the frame's half-words, or the frame was read while drawn; the
    escape was `-DLCD_DMA=OFF` (gone since V11: a fault falls back to the CPU by itself); (c) `lcd: DMA transfer hung` or `transfer error` in the log
    after a long run means the channel stopped by itself and the CPU took over (DMA off until reboot); (d) the power-off
    box (hold the power key 0.3 s and let go, then hold to the end) and the first frame after a screen switch. The
    loaders take the fast text path from V11 (built 2026-11-30, not installed).

20. **USART0 at 460800 by DMA** (built 2026-11-30, host-tested only: `uart_rx`, `uart_baud`, `uart_scpi` ctests; the same list with
    the bridge's side and recoveries is in Tools-Bench `hds25s/docs/bridge-ota.md`). In order, scope first: a. update the main image over
    BLE (the bridge is still at 115200: it carries loader V9), then power-cycle; `oscm.py status` over USB. b. Over USB:
    `:SYSTem:UART:BAUD?` answers `460800,0,0,0`, and `mdw 0x40013808` is `0x104` over SWD if a probe is on. c. After
    the bridge update (Tools-Bench check 2): BLE is back, `oscm.py --ble status`; `python tools/baudtest.py` over BLE: 5/5 shots
    whole, and `:SYSTem:UART:BAUD?` framing flags 0 and overrun flags 0 (a count above 0 while the LCD flushes means the DMA
    request lost an arbitration: report it). d. The DMA assumptions to confirm: channel 4 is USART0_RX (the ring fills at all);
    the error flags clear by the DMA's next read of `USART_DATA` (the counts do not run away); the very-high priority really beats
    the LCD flush (`oscm.py shot` while the menu redraws, counters stay 0). e. `oscm.py slots` shows both slots at 9 after a
    second boot, then `oscupdate.py --ble build/app.bin` of the image already installed: about 12-14 s, 0 resent. Left: the
    loader's ring is 2 KB; a longer window needs thought about the line ring's three slots.

## Screenshot checks (owner, over BLE or USB)

PNG screenshots (`src/png_enc.c`, `scrpng.c`, `shots.c`; built 2026-11-30, host-tested only; the SPI clock is now 30 MHz). 1. Boot log
`data flash: ready ... sck 30000000 Hz`, `oscm.py dflash`: `jedec=C84017`, `ring=` with the same CRC as before the update, then `oscm.py dflash-etest` `verify=ok`.
2. `oscm.py shot` (and `--ble shot`): a PNG that opens, grid and trace in it; then `:SAVe:SHOT:STATus?` after a Save: `inexact=0`
(the composed screen holds only the 16 colours: if it is above 0 say how many and look at the shot), `hold_ms` (expected 300-600) and `max_poll_us`
(a block's read-back: the first timing of it), `png_bytes` (2-10 KB). 3. `oscm.py key 10` (Save) on each screen and in a menu: toast `Saved n/20`, `oscm.py shots`
lists them, `oscm.py shots get all -o /tmp/s` gives PNGs equal to the screens, read twice they are byte-identical, and after a power cycle the list is the same.
4. A scope running with a trace: the save does not break the acquisition (the trace is back after the freeze), and the key and a USB/BLE command sent during it
are not lost. 5. 22 saves: the count stays 20 and the oldest is gone. 6. `oscm.py shots clear`, then `shots` shows 0. 7. A noise-like screen (the
decode screen with a fast signal) still fits (the worst case is a 40 KB file, host-tested).

21. **XON/XOFF flow control, bridge to scope, and the error counts** (built 2026-11-30, host-tested only: `uart_rx`, `uart_flow`, `uart_scpi`,
    `flow_link` (needs Tools-Bench) ctests; loader V10, since `uart_rx.c` is the loader's too; the bridge's side and its hardware checks are
    in Tools-Bench `hds25s/docs/bridge-ota.md` "Flow control"). Order: the scope first (main image, then loader V10 about 5 s after boot,
    `oscm.py slots` shows 10 and 10 after a second boot), then the bridge (`c3update.py`). a. Over USB: `:SYSTem:UART:BAUD?` now has seven
    fields (`460800,<rx>,<bad>,<over>,0,0,0`). b. Over BLE after both updates: `tools/baudtest.py`: 5/5 whole, the scope's last three fields
    are the pause counters (pauses, longest ms, timeouts: **timeouts must be 0**), framing and overrun events 0 (or a handful, not
    thousands: the counting fix assumes the DMA's read of `USART_DATA` completes the clear sequence of the manual; if the count
    still grows with every poll while idle, it does not, and the flag has to be cleared another way). c. Assumptions to confirm
    on the scope: the pause really stops the line within two bytes (`mdw`/a logic analyser on PA9 after an XOFF: no more than one
    byte after the XOFF is seen in the DMA ring); the main loop passes during a screenshot stay under 30 ms (`status.loops`). d. Loader:
    flow bytes sent to it are dropped, not run as part of a line (`oscupdate.py --ble` still 12-14 s, 0 resent).

## Open, without the owner (Gen Out on CH1, USB, SWD)

- **Screenshots in flash (built 2026-11-30, host-tested only): the checks are in the section above** ("Screenshot checks").
- **Settings > System > Power key hold:** removed (it never did anything; power-off is the fixed 1 s, `POWER_OFF_MS`).

- **I2C and SPI decode on hardware:** only host-tested. The generator gives one line, so wire a board with I2C/SPI on
  CH1/CH2, or check the two-channel record read with two generator signals.
- **Decode:** a frame starting under the tag is not shown; a decode that holds a frozen display and refreshes it (about
  2 Hz), if boxes are wanted while running (`internals.md`, "Deep read and decode alignment"); timebases under 200 ns
  in the deep read.
- **Interleave trims:** the 5A trims are in (`ilv.c`, `:DEBug:ILV`, [internals.md](internals.md#interleave-correction)); this
  unit's 10 mV-1 V are set by hand (Tools-Bench `results/interleave.md`), 2 V, 5 V and 10 V are not (2 V has a 2.2 % gain
  difference, more than the +-24 limit's 1.7 %; 5 V and 10 V have too few counts from our 5 Vpp generator). Self calibration
  (below) now finds them in the firmware (its 5A trims 12/15/16/16/14/15/13/12 beat the hand values, measured 2026-11-30:
  the hand +24 at 2 V left 0.53 % where its 12 reaches 0.09 %, and that hand measurement was confounded); a second unit
  needs it. The offset difference
  (0.25-0.45 count) and any timing skew are untouched. A CH2-alone mode with its own interleave step is decided against
  (owner, 2026-11-30: stock can do it, with its own interleave correction on CH2).
- **Self calibration on the scope** (built 2026-11-30 on a model; hardware runs 1 and 2 the same day found three faults (a 120-byte settings record from the thermocouple branch was not read, a cabled Gen Out was zeroed in, and a quiet input read 12 counts peak-peak from stale records), fixed; run 3 passed: zero step 30 s, all ranges within 0.16 count, 0.09 / 0.21 count verified; image step 22 s, image -64..-82 dB, results in [internals.md](internals.md#self-calibration); a second unit, and the merged build's settings load with the trims intact, are not yet run; user guide "Self calibration",
  [scpi.md](scpi.md#self-calibration), [internals.md](internals.md#self-calibration)). Test plan, from Tools-Bench `hds25s/`
  with the venv (`oscm.py` talks SCPI): 1. before: with the open BNCs (generator off) the deep-record mean at 10 ms/div per
  range and channel at position 0 (`deepcheck.py` or `:DATa:...`); 2. `:SYSTem:TRIM:RUN ZERO` with both inputs open, poll
  `:SYSTem:TRIM:STATe?` to DONE, `:MESSage?`, `:RESults?`; repeat the means: every range within 0.3-0.5 count, CH1 also at 2
  us/div (250 MS/s) for the half-offset check; the position moved at the end must be as the user left it; 3. with a signal
  on CH2 or a battery on CH1 the run must refuse and `:RESults?` stay as it was; 4. Gen Out to CH1 by BNC (and once through
  the 50 ohm feed-through), `:SYSTem:TRIM:RUN IMAGE`, DONE, compare `5A` with this unit's 13/13/13/12/14/10/8 (24 at 2 V,
  5 V and 10 V copied, `c`) and the image levels with `ilvcheck.py measure` at 0.2 MHz (-62..-70 dB expected, stock -42..-44);
  5. no cable: refuses with `no signal` at 10 mV; 6. Back during each step on the screen: settings, generator off and
  the ranges back; 7. a power cycle: trims kept, trace and trigger unchanged, `:SYSTem:TRIM:UNIT?` the same before and after (the tag is a hash of the calibration record); 8. the time each step takes and the noise
  (`:RESults?` gives each range's peak-peak) at 10 mV/div with open inputs against the 10-count refusal limit.
- **The `~` mark** (built 2026-11-30, host-tested): with 30 MHz at 500 ns/div and 200 ns/div (`freqrep.py`) and a signal that wanders, watch whether `~` appears with the bad reads and not on a steady 1 kHz; a steady signal showing `~` for long means the 15 % or majority rule is too strict. Slow signals and a window with fewer than four periods (OpenOSC's fall-backs) are not done.
- **Counter filter at 500 ns/div:** `freqrep.py 500ns` with 30 MHz on the new image: it read 12 of 30 outside 3 % before
  (`ctrfilter.c`); if the bad reads come in runs longer than a second, the filter cannot help.
- **Measurements:** a 200 mVpp sine at 1 V/div against stock (below the period comparator's 8-count band). At the new
  lowest ranges one count is 0.4 mV, so the 8-count band is 3.2 mVpp: check frequency on a 10 mVpp signal there.
- **Offset at 0 V input on the lower ranges** (scope, generator off, 1 kHz deep record mean / `:MEASure:CHANnel1:AVERage?`,
  2026-11-30, build 500f8be): 10 mV/div -2.8 / -2.8 mV (0.28 div), 20 mV -3.2, 50 mV -1.9 / -2.6, 100 mV -3.4 / -5.0,
  200 mV -4.5 / -6.9, 500 mV -11 / -18, 1 V +0.6 / +4.6, 2 V +3.4 / +21.7, 5 V +10 / +65 mV. Our `50` at position 0 is
  stock's emulated value at every range (`test_scope_vdiv.c`, which compares `50`/`51` at positions 0, +40, -100 and
  +60 with this unit's record, 360 steps), so the offsets come from the record's position DAC points as stock uses
  them, not from our code: whether stock reads the same on this unit is not known. Check by flashing stock back is
  ruled out, so compare against the owner's memory or a second unit; a per-range offset trim (the ADC's zero) is
  what stock's own self-calibration would fill, and it must not be run (AGENTS.md). Self calibration's zero step now fills
  it (above).
- **V/div while stopped and in roll mode:** stock rescales the stored record with `6C`/`6D` (and `6E`/`6F`, `70`/`71`)
  after a V/div change while stopped, and restarts the acquisition 300 ms after one in roll mode (`internals.md`,
  "Vertical ranges"); ours does neither, which a thousandfold step makes visible.
- **UI:** at -3.5 to -4 div the trace and the ground marker hide under the soft-key line; the cursor-2 tag overlaps the
  measurement panel. A per-item step for the number editor (above).
- **BLE update:** a resent line has not occurred on the scope (the model tests cover it); an update on battery without
  USB; a faster USART0 (about 14 s at 230400 baud for the 140 KB image, 11 s at 460800) needs the bridge, and stock, to
  change too. Windows over USB are possible but gain little (4.2 s, 3 s of it flash).
- **Return to stock through the loader** (`install-recovery.md` section 3) is not built; stock is restored over SWD.
- **UI refresh rate:** stays at 10 Hz for now (full frame was about 10 ms: draw 6.7 ms + flush 3.2 ms, measured on 63bce4a, owner,
  2026-11-30; since the DMA flush the CPU spends the draw only, item 19); after the layout project, try 20 and 25 Hz and measure
  main-loop rate, meter and USB behaviour.
- **Meter extras, per-channel readouts, a meter panel, decoder table view:** see the backlog in
  `ui-openosc-compare.md` and `feature-wishlist.md`.

## Composite USB: hardware checks (branch usbdev, nothing below was run on the scope)

In order: (1) loader still updates the main image over USB (`oscupdate.py`), then `oscm.py status`; (2) macOS: the drive mounts
read-only (`diskutil list`, `mount`), `INFO.TXT`, `SETTINGS.TXT`, `LOG.TXT`, `CAL.BIN` open, `SHOT*.PNG` open and match
`:SAVe:SHOT:DATA?`; a Save with the volume mounted closes it and mounts it again with the new file; (3) `ls /dev/cu.usbmodem*` and
`*IDN?` over it (`screen`/`pyserial`); (4) zoyi_gui against the scope (Show all serial ports): trace, timebase, V/div, trigger, run, single,
stopped record; (5) frame rate in the app's console line `pump N f/s`; (6) Windows: drive letter, COM port, WinUSB on interface 0 (Zadig
not needed). Open: `DISP:DATA?` as a BMP; the OpenOSC switch (docs/scpi.md "OpenOSC's desktop commands").
