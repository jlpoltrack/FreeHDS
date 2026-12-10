# The web panel

`panel/` is a browser control panel for the scope: live traces, settings, the scope's readouts, screenshots, the meter
and the generator, over USB with no driver and no app (Chrome, Edge, or Firefox 151+), or over Bluetooth through the
scope's bridge (Chrome or Edge: meter, generator and a preview of the scope's screen; [Bluetooth](#bluetooth-built-2026-12-03)). It is Fyfar's
[OpenOSC Panel](https://github.com/Fyfar/openosc-panel) (MIT, its `LICENSE` kept in `panel/`), imported unchanged at
05c0214 (v0.31.0) in v0.13 and changed for FreeHDS since. The import's own commit `9c8d81c` is kept by the tag
`pre-squash-20261204` (v0.13 is one commit since then), so `git diff 9c8d81c -- panel` shows everything of ours. Upstream's
later commits are reviewed daily by the yoga server's `upstream-pr` job (`panel`, since 2026-12-05), as PRs with a review in
`docs/upstream/<date>-panel.md`; what to take: [upstream/porting.md](upstream/porting.md). It still drives OpenOSC's ZOYI ZT703S and ZT706S as upstream does.

## Use

    cd panel
    npm ci                    # once
    npm run build             # dist/; npm run build:single makes one HTML file (dist/single/), usable from disk
    npx vite preview          # http://localhost:4173 (Web Serial needs localhost or https)

Hosted privately (owner, 2026-12-03): https://panel.example/ on the home server, tailnet only (`tailscale serve`;
Notes-YogaServer `docs/bring-up.md`). The server rebuilds it from `main` within the hour after `panel/` changes (Notes-YogaServer
`tools/freehds-panel/`); sooner by hand: `npm run build` and `rsync -a --delete dist/ yoga:freehds-panel/`. No
GitHub Pages: those would be public. The panel keeps itself for offline use, so a device off the tailnet opens its last
copy: the connect screen's "Panel build <hash> · <date>" (the last commit that changed `panel/`, `vite.config.ts`)
tells which; compare it with `git log -1 --format="%h %cs" -- panel`.

Connect over USB and pick **FreeHDS HDS25S**, or choose Bluetooth and pick **HDS25S** (one Bluetooth client at a time:
disconnect it before `oscupdate.py`, `c3update.py` or `oscm.py --ble`). The panel holds the scope's CDC serial port; other tools still work at the
same time over the vendor interface (`hds25s.py`) or BLE, all through one parser.

## How it knows the scope

- `*IDN?` `FreeHDS` (or `OpenHDS` before 2026-12-04, `OpenScopemeter` before 2026-12-01) and USB 1209:0002 (`src/link.ts`).
- Features from `SYST:CAP?`, not from the version number (`src/device.ts` `openHdsCaps`): FreeHDS numbers its
  versions its own way, so any copy of the panel works with any firmware. `DATA=WAVE;...;MEAS` gives the desktop reads
  (`WAV:FRAM?`, `WAV:POIN:MODE PEAK`, `WAV:MEAS? SCR`). No files (`MMEM`), no qualified triggers, nothing of OpenOSC's
  0.22 level. A firmware feature the panel should use gets a `SYST:CAP?` token first. Of upstream's 0.23 level,
  `VWARN` turns on the meter warning's settings (`FW.vwarn`: the hazard banner follows `SYST:DMM:CONT? WARNING|WARNDC|WARNAC`,
  read in V DC and V AC) and `RSSI` the signal level over Bluetooth (`FW.rssi`: `SYST:WIRE:RSSI?` every 5 s with the
  `*IDN?` watch, the level in the status bar, an amber warning at -81 dBm or a poll over 1 s, "move the scope closer";
  the level comes from the bridge, [bridge-ota.md](bridge-ota.md)); upstream's `v023` gate is split into `vwarn` and
  `rssi` for this.
- One session for scope, meter and generator: `SYST:MODE` changes only the screen (upstream's parallel mode).
- The board's tables are swapped in at connect (`useBoard`): 29 timebases 5 ns-10 s, V/div 10 mV-10 V at 1x, probes
  1/10/100/1000, one 8000-point record; generator sine 25 MHz, square and pulse 10 MHz, ramp 1 MHz, 0.01-5 Vpp, duty on
  the pulse, output always off at power-up. Hidden: interleave, memory depth, thermocouple, power-on restore. Files shows only SCREENSHOTS: the Save key's
  shots over `MMEM:CAT?`/`MMEM:DATA?` (firmware whose `SYST:CAP?` lists `FILES`). The panel follows the scope's Mode key
  (`SYST:MODE?` once a second, a change it didn't make). Bode pairs CH1 and CH2 from one `WAV:FRAM?`: separate record
  reads each restart the acquisition and never share one.
- While the scope runs, the trace comes from `WAV:VIEW?` (the screen's 300 columns, read without stopping the
  acquisition; firmware whose `SYST:CAP?` lists `VIEW`, older reads records) and the measurements are the panel's own on it: a record read stops and restarts the acquisition, which
  blanks the scope's own trace for a moment, and at the panel's rate the screen stayed blank (2026-12-03). The record is
  read when stopped and for the FFT, decode and X-Y, which then flicker the scope's screen. The panel shows the middle 10
  of the screen's 12 divisions. Export (CSV, PNG, PulseView `.sr`; upstream 0.36) reads the full record of both
  channels from one stopped record: a running scope gets `STOP`, then `RUN` or `SING` again (each read of a running
  scope is a fresh record, so CH1 and CH2 used to come from two).
  Acquisition > Live trace > Record reads the record while running too: 8000-point resolution in the browser, the
  scope's own screen mostly blank (kept with the panel's view settings).
- **Reference waveforms are the scope's own R1-R4** (owner, 2026-12-07; upstream 0.38 keeps two in the browser): the
  Reference menu saves CH1 or CH2 into a slot, shows or hides it, sets Follow or Fixed and clears it, all with the
  scope's `:REFerence<n>` commands, so the scope and the panel show the same ones and they survive a power-off. The
  panel reads `REF:STAT?` once a pass (every 1 s, 3 s over BLE) and `SETup?`/`DATA?` only after a save or clear; it
  draws them where the scope does (its screen columns, the timebase not followed), dimmed and dashed in the channel's
  colour (upstream's look; the scope draws violet). Upstream's Load CSV is not taken. Gated on `SYST:CAP?` `REF`.
- Queries the scope doesn't have are answered `NAN` in the panel and never sent (`src/openhds.ts`), so the error queue,
  which every link shares, sees no `-113` from it. `SYST:LOADer` is blocked, as upstream blocks OpenOSC's firmware commands.
- **Firmware update over USB** (connect screen, or the menu with an HDS25S): `src/fw/` and `src/views/FwUpdate.tsx`, its
  own WebUSB connection to the scope's vendor interface (the link above is closed first), the sequence of
  `oscupdate.py` over USB. Chrome or Edge; Linux needs a udev rule for 1209:0002, Windows the loader's WinUSB
  descriptors (to do). [web-flasher.md](web-flasher.md).
- **First install with a debug probe** (connect screen): `src/swd/` and `src/views/SwdInstall.tsx`, a CMSIS-DAP v2
  probe over WebUSB doing what `tools/re/mcuflash.py` does: backup of the whole flash first, `install.bin` into the
  app range only, back to stock from the backup. Chrome or Edge; backup and install tried on the owner's unit. [web-flasher.md](web-flasher.md#3-first-install-with-a-probe-built-and-tried-2026-12-07).

## Checks

- `npm run check`: upstream's 1,260 checks and our own plus `check-openhds` (a fake HDS25S that knows only our commands: connect,
  the three views and the device info must send nothing it would refuse) and `check-fwupdate` (the USB update against
  a fake scope that hands over to its loader: the image arrives whole; refusals and a failed END begin or run nothing) and
  `check-swd` (the SWD install against a fake probe and GD32: only the app range changes, in `mcuflash.py`'s order;
  a bad verify runs nothing; the refusals).
- `npm run hw`: the panel's own code against the scope on USB, Node standing in for Web Serial (finds the scope's port
  by its USB IDs, never another usbmodem): connect, frames, settings, readouts, screenshot, a meter reading, the
  generator; the Mode key; then every setting changed from the store as a click does (scope, generator, meter: never a
  current function), read back from the scope and kept by the panel, the Files dialog, and with `BODE=1` a short sweep
  (gain needs CH2 on a circuit's output). Everything is put back and compared. Not while a browser holds the port.
- `npm run hw:fwupdate -- ../build/app.bin`: the panel's USB update on the scope from Node (node-usb's WebUSB).
- `npm run hw:swd -- info` or `-- backup out.bin`: the SWD code's read-only part on a real probe and scope.
- `tools/panel_cmd_probe.py [--ble] [--dmm]` asks the scope every query the panel uses and lists what it answers.
- `tools/viewcheck.py` checks `WAV:VIEW?` on the loopback: the edge at t = 0 and the record's levels at nine timebases.

## Bluetooth (built 2026-12-03)

Measured at 460800 baud, before the panel had BLE (`hds25s_ble.py`, one query at a time) against USB:

| | USB (CDC) | BLE |
|---|---|---|
| a round trip (`*IDN?`) | 1 ms | 60 ms |
| one frame (`WAV:FRAM?`, ~1.1 KB) | 5-6 ms | 60 ms |
| the scope's readouts (`WAV:MEAS? SCR`) | 1 ms | 30 ms |
| the status queries of a pass (7) | a few ms | 450 ms (the counter queries wait for a count) |
| the settings read (19, every few seconds) | a few ms | 590 ms |
| screenshot (38 KB BMP) | ~0.2 s | 1.4 s |

A scope pass (status, frame, readouts) costs about half a second over BLE one query at a time; the panel's four-deep
pipelining would bring it to roughly 2-4 frames a second, against 20 or more over USB. Meter (3 readings a second at
most) and generator need only a few queries and would work as well as over USB.

Building it would need a Web Bluetooth transport for the bridge's Nordic UART service (upstream's is for OpenOSC's
module), `B64` line decoding for binary replies and XON/XOFF dropped from the stream, about 150 lines in `src/link.ts` and
`src/transports.ts`. Against it: a live scope at 2-4 frames a second, the bridge kept awake (it sleeps
between commands otherwise) for as long as the panel polls, and Web Bluetooth only in Chromium browsers. Decided (owner, 2026-12-03): the meter,
generator and scope over BLE, the scope from the screen view (`WAV:VIEW?` at 1.5 Mbaud: 39 ms with CH1, 64 ms with both; a
two-channel record 0.35-0.42 s; at 460800 85-93 ms and about 1 s), status every 1.5 s and settings every 4 s and after an edit
over BLE (`scope.ts` `slowLink`: every 0.5 s they took most of the link); the view is labelled a Bluetooth preview
(USB is the scope's full link). While a reply is overdue the panel sends an empty line each second (`link.ts` `next`): the
bridge sleeps 2 s after the last write, and Auto Setup's reply came later, Record mode off there, FFT, decode and X-Y slow; Bode USB only. The panel decodes
the bridge's `B64` lines (`link.ts` `unB64`). As upstream's wireless links (0.38), a Bluetooth link silent through four
resyncs in a row (about 17 s) is closed and reopened (`link.ts` `DEAD_SYNCS`), and an edit waits 6 s for its reply
(3 s on USB). Each resync marks its try with `*ESE n` and `*ESE?`, which the scope has. Wi-Fi is OpenOSC's
wireless module only (it joins a network and serves the panel itself); the bridge has no Wi-Fi.
