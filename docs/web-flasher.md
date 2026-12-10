# Flashing from the browser: plan and status

The web panel (`panel/`, [panel.md](panel.md)) gains the two ways FreeHDS gets onto a scope, so no Python is needed:

1. **Update over USB** through our resident loader, as `tools/oscupdate.py` does ([loader-and-updates.md](loader-and-updates.md)).
2. **First install with a probe** (CMSIS-DAP over WebUSB), as `tools/re/mcuflash.py` does, with a full backup first and the
   way back to stock from it (built; backup and install tried on hardware, restore not yet: section 3).

Decided (owner, 2026-12-07):

- **No Owon `.upp` path.** Owon's bootloader erases stock before our code runs, so a probe-free install could never go
  back; the first install stays with a probe ([install-recovery.md](install-recovery.md) section 2).
- **Inside the panel, private** (tailnet only, as the panel); public delivery is decided later.
- **USB only in the browser.** Bluetooth updates stay with `oscupdate.py --ble`.
- **The loader gets WinUSB descriptors** (Microsoft OS 2.0, as `usb_comp.c`), so Chrome on Windows reaches it without Zadig.

Both use WebUSB: Chrome and Edge on a desktop. The panel's SCPI link (`src/link.ts`) still blocks every firmware command:
the flasher is a separate path with its own USB connection (`src/fw/`), and the panel's link is closed while it runs.

## 1. Update over USB (built 2026-12-07)

The loader exposes only a vendor-class interface (bulk `0x81`/`0x01`, `src/usb.c`), not the main image's serial port, so
Web Serial can't follow the scope into it; WebUSB talks to the vendor interface of both (1209:0002, interface class
`0xFF`). The same path finds a scope already in the loader (a cut-short update, F1 held at power-on), which the panel's
serial link can't open.

- `src/fw/update.ts`: `oscupdate.py`'s USB sequence over an injected pipe: `*IDN?`, `:SYSTem:LOADer`, reopen,
  `:LOADer:LAYout?` and the image checks (`check_image`), `:LOADer:BEGin`, `:LOADer:DATA` lines of 112 bytes with an
  error check every 64, `:LOADer:END?`, `:LOADer:RUN`, then waits for the main image's `*IDN?`.
- `src/fw/webusb.ts`: the pipe: open, claim the vendor interface (never set the configuration again: it would reset the
  host's drivers on the other interfaces), one read loop into a line buffer.
- `src/views/FwUpdate.tsx`: pick `app.bin`, show size, CRC-32 and SHA-256, run, progress, log. From the connect screen
  and the header menu; it disconnects the panel first.
- Checks: `npm run check:fwupdate` runs the sequence against a fake loader (the image arrives intact; refusals; a failed
  END). `tools/check_layout.py` compares `src/fw/update.ts`'s layout constants with `layout.h`.
- `npm run hw:fwupdate -- ../build/app.bin` runs the same code on the scope, node-usb's WebUSB standing in for the
  browser's. On the owner's unit (2026-12-07, loader V17): 258 KB in 10.3 s, the same as `oscupdate.py`; the loader's
  flash writes set the pace, not the USB round trips (16 lines a transfer changed nothing).
- In Chrome on macOS (owner, 2026-12-07): it claims the vendor interface while the OS holds the drive and the serial
  port. The first update asks once for WebUSB access (its permission is apart from Web Serial's); later ones reuse it.
  Done shows for 2 s, then the panel reconnects by itself when it was connected over USB before.
- The dialog keeps its state in its own store: closing the panel's link swaps the connected view for the connect
  screen, and a state inside the component was lost with it (no progress shown, 2026-12-07).
- Linux needs a udev rule giving the user 1209:0002; Windows needs the loader descriptors (below).

## 2. Loader WinUSB descriptors (to do)

`src/usb.c`: device descriptor `bcdUSB` 0x0201, a BOS with the Microsoft OS 2.0 platform capability, and the MS OS 2.0
descriptor set for the one interface, copied from `usb_comp.c`. Bump `LOADER_VERSION`; the main image installs the new
loader into the other slot by itself. Test on Windows before release.

## 3. First install with a probe (built and tried 2026-12-07)

Connect screen > First install with a debug probe (SWD). For a CMSIS-DAP v2 probe (vendor-class bulk interface named
"CMSIS-DAP"; the Raspberry Pi debugprobe, 2E8A:000C, is offered first). It does what `tools/re/mcuflash.py` does with
OpenOCD, in TypeScript, with no OpenOCD and no code on the target: the debugger drives the FMC registers itself. J-Link
and ST-Link are not supported. mLRS-Web-Flasher (ST-Link only) was read for structure; none of its code is used.

- `src/swd/dap.ts`: CMSIS-DAP v2 commands over an injected transport (`DAP_Info`, `Connect`, `SWJ_Clock`,
  `SWJ_Sequence`, `SWD_Configure`, `TransferConfigure`, `Transfer`, `TransferBlock`, `WriteABORT`, `Disconnect`), up to
  the probe's packet count in flight. `DAP_ResetTarget` and `DAP_SWJ_Pins` are refused before they reach the probe:
  nRESET switches the scope off.
- `src/swd/adi.ts`: line reset and JTAG-to-SWD, DPIDR, debug power-up, AP 0 (CSW, TAR, DRW), batched memory access,
  block reads that never cross a 1 KB TAR boundary; the core's halt, register access, VECTRESET (never SYSRESETREQ).
- `src/swd/gd32.ts`: the target (device ID `0x414`, 512 KB, unit ID `0x1FFFF7E8`), backup, `check_install` (and
  `check_stage0`, `_slot_ok`, `_is_v1_install`, `_vectors_ok`, same messages; checked against `mcuflash.py` on
  `build/install.bin` and seven damaged copies), `restore-app`, and one `guard()` every erase and program address
  passes: whole halfwords or pages inside `0x0800C800`-`0x0807CFFF`. Layout constants repeated from `layout.h`
  (`tools/check_layout.py` compares them). SWD at 2 MHz (`SWD_HZ`; `mcuflash.py` stays at 500 kHz): on the owner's unit 1-8 MHz all read cleanly once the probe's ground was a real GND pin (2026-12-07).
- `src/swd/webusb.ts`: the probe chooser (2E8A:000C, or any vendor-class device, checked for a "CMSIS-DAP" interface
  after opening) and the bulk transport. `src/views/SwdInstall.tsx`: the dialog, state in its own store.

The steps, as `mcuflash.py`:

1. Wiring (the picture `src/assets/swd-wiring.jpg`, folded away once connected); Connect shows probe, DPIDR, unit ID and what the app range holds
   (stage 0's tag: FreeHDS, or likely stock). Nothing is halted.
2. Backup: the whole 512 KB read twice and compared, the firmware left running; saves `hds25s-<unit ID>-flash.bin` and
   `.json` (unit ID, SHA-256, CRC-32, date, the 16 param bytes at `0x0807D000`, the record's model and version at
   `0x0807D83C`/`0x0807D814`). Install and Restore stay disabled until a backup of the connected unit was saved in this
   session; the write path reads the unit ID again and refuses another.
3. Install `install.bin` (refused unless `check_install` passes): halt, `DBGMCU_CTL` `|= 0x100` (watchdog held), PA1
   high, core-only reset into a halt at the reset vector (`VC_CORERESET`, VECTRESET; the PC must be the bootloader's
   entry), PA1 high again, PRIMASK set; unlock, erase the 225 pages (watchdog fed every 16), program halfword by
   halfword with a BUSY poll after each (erased halfwords skipped; fed every 32 KB; STAT0's error bits read per packet),
   lock, read back the whole app range and compare. Only then: `VC_CORERESET` cleared, VECTRESET, halt released.
   A failure locks the FMC and leaves the core halted with PA1 high: rerun (the bootloader is untouched).
4. Restore stock: a 512 KB dump (other sizes refused) whose bootloader equals the unit's; Check shows whether the app
   range already holds it; a confirm box; then the same session as 3 with the dump's app range.

Differences from `mcuflash.py`: it verifies before the reset, not after (`mcuflash.py` resets first and compares the
dump afterwards); it releases the halt after VECTRESET, where OpenOCD resumes first (ARMv7-M defines VECTRESET only while
halted); restore's check reads without halting; the backup reads twice. The debug logic stays enabled after the run, as
OpenOCD leaves it.

Checks: `npm run check:swd` runs all of it against a fake probe and a fake GD32 (DP/AP, the FMC's lock, erase, program
and PGERR, the debug registers, PA1, the watchdog) that throws on a write outside the app range, an erase before the
session is complete, SYSRESETREQ, nRESET or a mass erase: backup equals the flash; install changes only the app range,
in the session's order; a weak cell fails the verify and nothing runs; an erase that did nothing fails on PGERR; the
refusals; restore. `npm run hw:swd -- info` and `-- backup <out.bin>` run the read-only part on a real probe (node-usb).

To test on hardware, in this order (the owner's unit, debugprobe wired as the picture):

1. `npm run hw:swd -- info`: DPIDR `0x2BA01477`, `DBGMCU_IDCODE` `0x21040414`, the unit ID of `docs/hardware`. Packet
   size and count of the debugprobe are printed; nothing is halted.
2. `npm run hw:swd -- backup out.bin`: its SHA-256 must equal the dump's in `docs/hardware/README.md` if the unit runs
   stock, else compare it with an OpenOCD `dump_image` taken right after. Note the time (OpenOCD: 15 s per read).
3. In Chrome: the chooser, Connect, Backup (two downloads; Chrome may ask to allow several).
4. Install `build/install.bin` on the scope already on FreeHDS (it rewrites the same app range): watch the log's PC
   line (the core-only reset), the time (estimated under a minute at 2 MHz), and that the scope starts FreeHDS.
5. If the owner wants the round trip: Restore from the stock dump (`out/firmware/gd32f303-flash-a.bin`), check stock
   starts, then Install again. `mcuflash.py` stays the fallback for every step.

Results (owner's unit, RP2040-Zero debugprobe, CMSIS-DAP 2.0.0, 64-byte packets x 6, 2026-12-07):

- Steps 1-4 passed. Node's backup equalled OpenOCD's `dump_image` (SHA-256 `b73defb4…`); Chrome's backup matched it;
  the core-only reset halted at the bootloader's entry `0x08000144`; 225 pages erased, 458,768 bytes written and
  verified, and the scope started FreeHDS. Restore (step 5) not yet tried.
- Every long read first broke with garbled SWD acknowledgements (ack 5, 6, NO_ACK; OpenOCD's "JUNK") at any clock and
  with the core halted: the probe's ground was GP10, an I/O pin driven low. On a real GND pin, backups passed at 1, 2,
  4 and 8 MHz; the panel uses 2 MHz (`SWD_HZ`). The wiring step says to use the probe's GND pin.

## 4. Images from the GitHub release (to do; owner, 2026-12-07)

Picking a `.bin` by hand is clumsy: both flashers should offer the latest release's image (`app.bin` for the USB update,
`install.bin` for the first install), with the file picker kept for builds of our own. The repo is private, so the
browser can't fetch release assets (no token; asset downloads send no CORS headers either). Plan: the yoga server's
hourly panel rebuild (Notes-YogaServer `tools/freehds-panel/`) copies the latest release's `app.bin`, `install.bin` and
a manifest (tag, sizes, the SHA-256 from the release notes) into `dist/firmware/`, and the panel offers "FreeHDS vX.Y.Z
(latest release)", checking the SHA-256 before writing. The offline cache keeps the last copy. Revisit if the repo goes
public (then the GitHub API's release list, the assets still through the server).
