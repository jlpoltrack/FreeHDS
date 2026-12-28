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
- A loader placed in the first chunks would cut the 5.1 s to about 0.6 s; the erase stays.
- The protection stays on, and doesn't hinder FreeHDS: code in the main flash keeps full access above the first 4 KB (User Manual Rev3.5, 2.3.11).
- Our FPGA design would not install: V3.3.3's FPGA image has CRC `877BCA32`, not `GWI_STOCK_CRC`. FreeHDS has never run on that image.
- Back to stock: stock's package installs again in the emulator, but arming it means writing `0x0807D008` and stock's FAT volume, which AGENTS.md forbids.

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
