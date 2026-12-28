# Locked scopes: ways to install FreeHDS (study, 2026-12-28)

Stock V3.3.3 to V5.7.1 read-protects the MCU ([models.md](models.md#stock-firmware-that-read-protects-the-mcu)), so a probe can neither back up nor install. A study only: the owner's rule
against building or publishing an Owon `.upp` stands, and nothing here was tried on a scope. The emulator scripts are in `out/uppstudy-2026-12-28/` on the owner's Linux machine, not in git.

## Way 1: FreeHDS as an `.upp`, through Owon's bootloader

Run in Unicorn with the V7.1.1 unit's own bootloader and 0.26.0's `install.bin` in a package kept in memory. It installs; stage 0 and a loader slot start; the bootloader and the record's
calibration are unchanged. The version must have the unit's major number and not be older, or end in `z`; the model string must match; an OS section alone is accepted.

| Power lost during | Typical | Next power-on | Way back on a locked MCU |
|---|---|---|---|
| Package checks | reading time | Stock starts | Arm the update again |
| OS erase, 225 pages, watchdog not fed | 10.1 s | Bootloader idles, no power hold | **none** |
| Programming, until loader slot A is complete | 5.1 s | Stage 0 halts | **none** |
| The rest of the image | 0.4 s | Loader starts | Update over USB |
| The record's erase and first page | 0.25 s | FreeHDS starts without calibration | a copy, if one was saved |

- The times are the datasheet's typical ones without file reading. An Owon update runs the same erase.
- **The erase is always the whole app area** (225 pages, also for a 2 KB package: `small.py`), so an installer of our own can't shorten it. Written first, it would cut the 5.1 s to about
  0.6 s, at the price of new code that rewrites stage 0. `install.bin` as it is needs no new code on the scope.
- The protection stays on, and doesn't hinder FreeHDS: code in the main flash keeps full access above the first 4 KB (User Manual Rev3.5, 2.3.11).
- Our FPGA design would not install: V3.3.3's FPGA image has CRC `877BCA32`, not `GWI_STOCK_CRC`. FreeHDS has never run on that image.
- Back to stock: stock's package installs again in the emulator, but arming it means writing `0x0807D008` and stock's FAT volume, which AGENTS.md forbids.

### Plan for way 1 (owner, 2026-12-28: proceed; not built yet)

1. **The package is `install.bin` in an OS section alone**, one file for each model string (another model's is refused with stock intact). A version ending in `z` is taken over V3.3.3, V5.7.1
   and V7.1.1 (`ver.py`). It must be the unit's own version plus `z`: any other text replaces the version in the unit's record.
2. **The scope it is for:** an HDS272S on V3.3.3, board HDS200-MAIN-V2.0 (2021-03-24), locked, **no dump of it**. The V7.1.1 dump is another scope's (board V2.1), so it is no way back for this one,
   and Owon's V7.1.1 package, made for that one's serial range, isn't asked for here. FreeHDS would run on V3.3.3's FPGA image (CRC `877BCA32`), which it never has. Our gateware can't go on this display.
3. **`SYSTEM/TABLE.BIN` comes first, before anything is built for it.** It holds the unit's record: `+0x1E7` (file offset `0x39F` in V3.3.3) = `55` says our older-board display setup applies
   (V3.3.3 tests the same byte for the backlight, `0802E0DA`, and the panel, `08039EB8`), and it is the only copy of the calibration outside the MCU. For the install itself: battery full, USB cable in.
4. A tool builds the file and checks it by taking it apart again; each release candidate goes through the emulated bootloader, power cuts included.
5. **The way back to Owon's firmware before anyone installs:** a locked scope without a dump has no other. It means arming Owon's bootloader from FreeHDS with the user's own Owon package, so an exception
   for `0x0807D008` and stock's FAT volume.
6. Later: the record read from `TABLE.BIN` when the one in flash is damaged (reading stock's volume is allowed), which closes the 0.25 s window.

## Way 2: unlock, with a bootloader of our own (owner's idea)

1. The user copies `SYSTEM/TABLE.BIN` off stock's USB drive: it holds the calibration record. Checksum, model and serial are checked before anything else.
2. A probe takes the protection off, which erases the whole main flash.
3. The probe writes our bootloader at `0x08000000`, the record from step 1 at `0x0807D800`, a fresh param page, and FreeHDS.

After step 2 the MCU is an open one: a probe can repeat step 3 after any failure, so no window is fatal. Owon's bootloader is lost for good, and with it the way back by Owon's packages unless ours can install them.

Open before any of it:

- `TABLE.BIN` against the record in flash, on a unit that can still be read (the owner's HDS242S has a full backup).
- Power while the flash is empty: nothing holds PA1, so the probe must, or the power key be held.
- The unit's FPGA image, as in way 1.
- AGENTS.md: writing `0x08000000`-`0x0800C7FF` and `0x0807D000`-`0x0807FFFF` is forbidden; it would need an exception for an MCU just erased.
- What our bootloader does: the least is power hold, watchdog and the jump to stage 0. Installing Owon's published packages, for the way back to stock, is a second step.
