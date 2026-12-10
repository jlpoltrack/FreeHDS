# Porting from OpenOSC: what to take

Guidance for whoever reviews OpenOSC's new commits for FreeHDS: the yoga server's daily `upstream-pr` job, which opens
one PR per day with its review in this folder as `<date>-openosc.md`. Read it before sorting a commit into ported, needs
the owner, deferred or dropped. AGENTS.md's rules come first; [openosc-compare.md](../openosc-compare.md) holds the full
comparison and the hardware limits.

**Keep it current:** when the owner answers a "needs your call" item, or turns down a port, add a line to
[Decided](#decided-dont-propose-again) (date, the decision, one line of reason) in the commit that answers the PR.
A report that proposes a decided item again was written without reading this file.

## Always port

- **SCPI changes**: new commands, renamed ones, reply forms, `SYST:SET` paths, `<menu>:CONT` rows. OpenOSC's command set
  is our only dialect. Where the hardware lacks the feature, take the name and give a fixed or `0` reply (as
  `generator.reference_output`), and say so in `docs/scpi.md`.
- **Fixes to logic we share**: measurement maths, decoders, meter conversions and the meter chip's frame handling,
  generator shapes, Auto Setup's search, trigger-level steps. Check first that our code has the bug: many of OpenOSC's
  fixes are to code we wrote differently (the 2026-12-05 report found four already behaving).
- **Small key behaviour on screens we share with it** (a held-arrow rate, a card's press-again cycle), when it doesn't
  touch a decision below.

## Never port

- **Their hardware**: ZT703S/ZT706S calibration (interleave, zero, ADC rates), the SPI NOR journal and FAT work, the
  ESP32's Wi-Fi and network firmware (our bridge is BLE only), LVGL and display-driver details, their FPGA.
- **Anything an AGENTS.md rule forbids**: selecting a current path unasked, new bytes to U15, relay changes outside
  `scope.c`, factory commands, a bridge that answers commands itself, settings that break the record's growth rules.
- **Translations and language rows**: FreeHDS is English only (P4 in openosc-compare.md).
- **Release bookkeeping**: version bumps, changelog-only and CI-only commits.

## Ask the owner first ("needs your call")

- A new setting or menu row, or a change to what a screen shows or where.
- New notices, pop-ups or sounds.
- Anything of effort L (a week or more), or a new view (FFT, split decode, X-Y).
- Anything near the safety rules (meter current, relays, the generator's output at boot), even when upstream did it.

Say in the item how it sits beside what FreeHDS already does, and which line of Decided it touches, if any.

## Decided: don't propose again

Our deliberate differences from OpenOSC. Port around them: an upstream change to one of these is dropped, or ported
only in the parts that leave the decision standing.

| Date | Decision | Reason |
|---|---|---|
| 2026-11-30 | Probe presets 1X, 10X, 100X, 1000X only (no 20:1, 200:1) | Owner's choice; openosc-compare.md |
| 2026-11-30 | The generator's output starts off; no restore-last | Safety: nothing driven at power-on |
| 2026-12-03 | Meter trend: Down/Up show and hide it, Left/Right set its span; no CH1/CH2 trend, no key hint line | Owner's layout |
| 2026-12-05 | Meter keys F1-F4: V, Res/Cap, A, mV or mA; current only from a deliberate key, never on F3 directly | Safety rule; OpenOSC's groups otherwise |
| 2026-12-05 | Meter reading in seven-segment digits only, unit in Plex; no digit-font setting | Owner: readable big view, no switch |
| 2026-12-05 | Meter cards show static group values (`DC/AC/Hz`); only the top bar names the function | Owner: cards that change with the top bar read twice |
| 2026-12-05 | Min/Avg/Max at the reading's full digits, the sample count N when it fits | Owner |
| 2026-12-05 | dBm is a setting (Off, 50 Ω, 600 Ω) shown in the meter's state row, not a line under the digits | The big view has no room under the digits |
| 2026-12-05 | Text fonts: Adobe's Helvetica bitmaps (X11) at 12 and 14 px only, every stroke 1 px; one font per item, no bold; upstream font changes not taken | Owner: no mixed fonts or stem widths, fewer sizes |
| 2026-12-05 | Units follow numbers without a space on screen (`10s`, `2.00div`, `13.0dBm`); SCPI replies keep theirs | One style on screen; replies stay OpenOSC's |
| 2026-12-05 | Scope cards show for 4 s after an F-key or arrow; otherwise one quiet line under the grid, so the grid stays whole | Owner: the bottom half division was lost |
| 2026-12-05 | F1 card shows the timebase only (V/div is in the top bar), without stock's `.0`; F3 in the menu's sweep words; F4 `Menu` | Owner: no value shown twice, no jargon (`Y-T`) |
| 2026-12-05 | **Toasts only for what the screen doesn't show** (a limit, a refusal, a result, a hint); none for a value that visibly changes. OpenOSC's adjustment pop-ups (#395, #418) are not adopted | Owner: a toast repeating a value on screen is noise |
| 2026-12-05 | An on-scope FFT is to be tried (`docs/todo.md`); until it exists FFT items (THD, `WAV:SPEC?`) are deferred, then taken with it | The panel has one; the scope's for use away from a computer |
| 2026-12-06 | Meter voltage warning defaults are OpenOSC's: 60 V DC, 30 V AC (48 V DC dropped); the panel follows the scope's own settings | Owner: one threshold for scope and panel, as upstream |
| 2026-12-06 | The bridge need not be strictly transparent: it may add what only it knows to a host's line (the BLE level for `SYST:WIRE:RSSI?`), but never answers a command itself | Owner: we own the firmware at both ends |
| 2026-12-07 | OpenOSC's diode tones are taken as Settings > Meter > Diode beep (On/Off, off by default; `SYST:DMM:CONT DIODEBEEP`) on the scope's own one-pitch beeper | Owner: PR #4's call |
| 2026-12-07 | The panel's reference waveforms are the scope's own R1-R4 (`:REFerence<n>`), not upstream's browser-only slots; Load CSV not taken | Owner, PR #5: one set on scope and panel, kept over power-off |
| 2026-12-10 | Decoders: field buses on the scope (RS-232/485, then LIN, CAN, CAN FD); the drone protocols (MAVLink, SBUS, CRSF, DShot) and payload-heavy views (DMX beyond a look) only in the panel, from the raw record | Owner, PR #6: the hot flash has ~16 KB left, and the panel needs no flash |

## The web panel (Fyfar/openosc-panel)

`panel/` is a fork of Fyfar's OpenOSC Panel (MIT), imported at `05c0214` (v0.31.0); what FreeHDS changed is in
[panel.md](../panel.md). Upstream file `X` is our `panel/X`. Reviewed by the `upstream-pr` job's `panel` run.

- **Port**: bug fixes in shared code (`dsp.ts`, decoders, measurements, the views), UI and design changes that keep
  the panel looking like upstream's, features that need only commands FreeHDS has (`docs/scpi.md`, `SYST:CAP?`).
- **Never**: OpenOSC-only hardware (Wi-Fi, the ZT70x's firmware update, its calibration), and anything that undoes a
  FreeHDS change listed in panel.md (one session for all modes, the BLE transport, `SYST:LOADer` blocked, the
  `check-openhds` fake).
- **Ask the owner**: a feature that needs a command FreeHDS lacks (say which, and the firmware work), or a change to how
  the panel connects. The firmware side follows the rules above.
- **Check**: `npm run check` and `npm run build` in `panel/` pass. Leave `version` in `panel/package.json` (upstream's at the import, 0.31.0) alone: the owner
  decides what it means once upstream's changes come in.

## How a port must look

- One font per item, Helvetica 12 or 14 (`font_small`, `font_medium`); units without a space; nothing shown twice on one screen.
- Render the `ui_preview` PNGs and look at every screen the change touches; say so in the report. A build that only
  compiles them isn't a look.
- Settings records only grow (AGENTS.md); a new row gets an SCPI command; a menu row's card title fits its card
  (`test_menu_jump`).
- `tools/release_check.sh` passes; `loader_a.bin`/`loader_b.bin` stay byte-identical unless the change is meant for the
  loader.
- CHANGELOG under "Unreleased", the user guide and `docs/scpi.md` updated, the OpenOSC commit named in the message.
