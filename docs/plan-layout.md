# Layout project: settings to the SPI data flash, loaders to the top, main image after stage 0

**Historical: done on the owner's unit 2026-11-30.** The migration image, its stage 0 rewrite and the settings import
described here were removed afterwards; the code is at tag `layout-v1-migration`. Current layout:
`loader-and-updates.md`.

Planning document for Hardware-OpenScopemeter (owner decisions of 2026-11-30). Nothing in any repo or on the scope was
changed or touched while writing it (no USB, BLE or SWD; the stock dumps in `out/firmware/` were read as files).

Baseline: the repo advanced while this was written, from `a2adc23` to HEAD `63bce4a` (flash-zone link order, float
conversion, `FLASH_ZERO_WAIT_END = 0x08040000` in `layout.h`, `docs/internals.md` "Flash speed"). This plan is against
HEAD. The main image is now about 174 KB (text 173,828 B, the two loaders as 28.9 KB + 1 KB patch included), not the
215-223 KB of older builds; `build/app.bin` on disk (222,872 B) is stale.

**Owner's decisions (2026-11-30):** the owner handed the project over ("You can do the layout stuff all yourself"), so
the recommended answers to section 8 stand: the stage 0 rewrite runs only on an explicit command, on USB or with the
cell at 3900 mV or more; Owon's gap stays untouched; a 64 KB settings ring; stock's FAT contents stay until FatFs;
C1 ships alone first; the migration code is deleted after use, keeping a tag; stage 0' gains only the version tag;
the brief "loader only" state is accepted. FatFs (question 11) is a later project.

Terms: **V1** = the layout on the unit today. **V2** = the new layout. **M** = the *migration image*: the V2 firmware linked
at the V1 main-image address, the only bridge between the two. **N** = the normal V2 main image. **A', B'** = the V2 loader
slots; stage 0' = the rewritten stage 0.

**C1 status (2026-11-30): built and host-tested, not yet run on the scope.** Commit 1 of section 6 as planned, with these
differences and findings (what was learned while building it):

- *Names.* `:DEBug:DFLASH?` (as planned) replies `key=value` pairs and also carries the CRC-32 of the newest record in the
  ring and in the frozen internal pages (the way to see that the trims came across); `:DEBug:SETTings?` and `:DEBug:BENCH?`
  (H1-H3) are not built (C1 only: owner's brief). Registers `SPI0` and `RCU_APB2_SPI0` are in `gd32f303.h`; the layout of
  the data flash is `src/dflash_layout.h`, not `layout.h` (the linker scripts and `oslayout.py` read that one).
- *SPI clock:* PCLK2/8 first, the SWD tools' proven setting (`tools/re/spi_xfer.S` `0x354`): 15 MHz if the bootloader leaves PCLK2 at
  120 MHz (logged at boot). The read command is allowed 80 MHz and the others 104 MHz (GD25Q64E AC characteristics, section 8.6), so the
  owner moved it to /4 = 30 MHz on 2026-11-30 (`src/spi_hw.h`, `-DDATAFLASH_SCK_DIV=8` is the way back); the logged and `:DEBug:DFLASH?` `sck` is the real rate.
- *No block-protect gate:* the plan said to check the protection bits. The driver reads both status registers (shown in the log and
  `:DEBug:DFLASH?`) but decides by evidence: the superblock is read back, and a chip that ignores the program is `read only`
  and left alone. `WRSR` is never sent. Reason: decoding the BP/CMP tables could be wrong either way, a read-back cannot.
- *Asynchronous erases:* `slog_try_write` never waits for a sector erase. The erase of the next unit starts right after the write
  that leaves less room than the largest record (144 bytes), is polled by `settings_poll` (so its time is measured), and a save
  that still finds it running answers `SLOG_BUSY`. Programs (at most 4 ms a page) and the ring scan (about 5 ms of SPI) are waited
  for with the watchdog fed and interrupts running. Power-off and Restore defaults use the blocking call.
- *Ring numbers.* A new record is numbered past every header the scan saw, torn ones too (section 5.3 said "best + 1"). With "best
  + 1", a cut during the first record of a unit, a second cut in the next boot and a third boot gave the new record the same number as
  the torn header of an older unit; the scan reads only the two units with the highest first sequence and then missed the new
  record. Found by the double-cut import test; `ring_torn_numbers` holds it.
- *The superblock is written before the import,* in the same first boot; a torn one (damage inside its 64 bytes, ring blank) is
  erased and written again, which is the only time C1 erases the superblock sector. Anything else in the region (`DF_NOT_OURS`) or a
  chip that does not hold a program (`DF_READ_ONLY`) means the internal pages stay in use and the chip is not written.
- *Hot zone:* all new code is in cold files (`ld/app.ld.in`: `settings_import`, `dataflash`, `dataflash_policy`, `spi_hw`,
  `dflash_report`); only the `:DEBug:DFLASH?` handler (about 40 bytes) is hot.
- *Fallback and its limit:* if the chip is unusable at a boot the internal pages take the saves again as before C1; a later boot
  with the chip back reads the ring, which then has the older record (the two logs are not reconciled).
- *Tests:* `fake_dataflash.h` (bit-exact page and sector rules, busy time, power cut at any byte or 256-byte chunk with torn bytes, or
  scattered bytes), `test_dataflash.c`, `test_dataflash_store.c`, `test_settings_import.c` (`full` variants), `test_settings_log.c`
  (ring part); a probe's `selftest` was the only prior hardware evidence (H5 under the stock clock tree). Hardware checks: `todo.md` item 17.

**C2 status (2026-11-30): built and host-tested, nothing run on the scope.** Commits 2 and 3 of section 6 (layout V2 with loader V7, the
migration image M and the stage 0 rewrite), one branch (`c2`, one commit each). The operator's runbook, the single SWD-only window and the recovery
command are in `install-recovery.md` section 7; this is what differs from the plan, and what the hardware has to settle.

- *Names and shapes as built.* `layout.h` is V2 (`APP_BASE` `0x0800D000`, `APP_MAX` `0x57800`, A' `0x08064800`, B' `0x08070800`,
  commit page `0x0807C800`); the frozen V1 names are `layout_v1.h` (`V1_*`), selected by `-DLAYOUT_V1` for the host tests only
  (`slots_v1.c` is `slots.c` compiled under V1: the migration image and `boot_sim.h` judge the old layout with the very code
  the old stage 0 ran). `MIGRATE_FROM_V1` links the firmware at `V1_APP_BASE` (`APP_LINK_BASE`). `:LOADer:LAYout?` replies
  `0800D000,358400,2,<0|1 in a rehearsal>`; the rehearsal is mailbox `LOAT` set by M's `:SYSTem:MIGRate:REHearse`. M's commands:
  `:SYSTem:MIGRate?` (key=value pairs), `:SYSTem:MIGRate:REHearse`, `:SYSTem:MIGRate:STAGE0 <crc>`; `:DEBug:BENCH?` (M only). Tools-Bench:
  `oscm.py bench|migrate|dflash|dflash-etest`, `oscupdate.py --rehearse` and the layout check. `:DEBug:MIGRate:CUT` is not built: a simulated cut inside
  the stage 0 window would really leave the page dead; the slot writes keep `:DEBug:LOADer:CUT`, and the retry and restore
  paths are tested on the host with injected errors only. Measuring slow flash is done with **M**, not a V1 build: M's second
  copy of the kernel lies beyond `0x08040000` by the linker (`.slowbench`), and the numbers need no flash writes.
- *Sizes.* N 184,108 B, ends `0x08039F2C`, 24,788 B inside the zero-wait flash (the link asserts `_image_end`); M 193,844 B at `0x08025000`, ends `0x08054534`,
  66 KB below A' (limit 254 KB); loader V7 29,500 B (28,860 + 640 for the rehearsal and `LAYout?`); stage 0' 2,040 B (code 1.3 KB, tag at `+0x7F0`). `install.bin` is 458,768 B as before.
- *Hashes of this build* (`tools/build_hashes.sh`, arm-none-eabi-gcc 15.3.1, SHA-256): `stage0.bin` `480b85ceda8c7449425a4e25e767ab7e71e1617558731bdb8e3765b850ad591d` (page CRC-32 `F662F8CA`, the CRC `oscm.py migrate stage0` takes), `loader_a.bin` `eb8738b5b66f15c511a4245b1d70e33ed3891c2f2e557180616adb940d7957df`, `loader_b.bin` `1af90074cdfda6275a31ebf9e432078e1016157e7bc5c823391dfda7abb50974`, `app.bin` `1978cbe3dea7b0e83ae8e9795405b217bf520a28e179dcce2eb4eae419cf2274`, `migrate.bin` `e8b469d046e2d24abb137bf97963806f6cfead31af233b4408126d8289739b43`, `install.bin` `7528a296d1dc5cbbdbd10eb7a5a24ed467942948259ea5f7691b0f20448c2288`; the old stage 0 (`tools/stage0_old/6aa7100d4638.bin`) `6aa7100d46385790f934d96b7e43e846a6d422822f09d02d08e089e4c5e08ce1`. `tools/release_check.sh` (ARM build warning-free, every host test with clang and GCC-16, `scope_boot_check.py`: 0 differences) passed on it.
- *The classification table has one entry.* `tools/stage0_history.sh` built `stage0.bin` at all 60 commits since stage 0 existed: one distinct image
  (1,280 B, `6aa7100d4638...`, equal to the owner's `build/stage0.bin`). M accepts a page only if it equals a file in `tools/stage0_old/`.
- *The settings after the move.* The V2 firmware has no internal fallback (`settings_pick_store(spi, NULL)`: `STORE_NONE` keeps nothing without the chip); only M
  reads the old pages (`SETTINGS_IMPORT_V1`, read-only: the flash policy has no range there). M writes A' and B' only when the store is the ring
  (`settings_store_import_done`: ring, just imported, or no record anywhere), and the host test checks that the ring holds the record before the first write into the slot area.
- *The gate is the cell, not USB* (owner's recommendation, section 8 question 2): 3900 mV or more, USB or not; the status shows `cell_mv` and `usb`.
- *Plain commit order, no hardening.* The stack word is written low half, then high half (H9, the single-bit commit, is a guess and is not used). The torn cases are
  counted exactly in `test_stage0_update.c`: 15 of 32,768 patterns of the commit half-word, and 255 of 524,288 of the first erase step, pass Owon's check without
  being the right word (junk runs: SWD); every other cut inside the window is a clean refusal by the bootloader.
- *`:DEBug:DFLASH:ETEST`* (owner, 2026-11-30): the polled erase soak of the spare sector `0x711000` (`dataflash_policy.c` allows exactly that sector beside the superblock and
  the ring; the screenshot slots came later), so the real erase can be tested in seconds (`oscm.py dflash-etest`); not part of the migration.
- *Tests* (all in `ctest`; `migration_flow` and `stage0_update` are labelled `full`): `test_stage0_update` (classification, every refusal, order, retries, restore, a cut at all 613
  steps of its fake page (the real one has 646 half-words, 648 steps), SWD order), `test_migrate` (gates, status, commands, rehearsal, M's writes only in A', B' and the stage 0 page), `test_migration_flow` (46,590 cases: a cut at each of 200
  data flash steps with two tear models, each of 3,032 slot-write steps and each of 613 window steps, a reboot through `boot_sim.h` and the resume; the record byte-identical in the
  ring throughout; the unit never dead outside the window; the end state accepts N), `test_layout` (static assertions of section 6's relations), `test_update` (`LAYout?`, the rehearsal),
  `test_flash_policy` (V2), `test_mkinstall.py`, `test_mcuflash.py` (V1 images refused, `write-stage0`'s order), `test_mkstage0.py`; Tools-Bench `test_oscupdate.py`, `test_oscm.py`.

**C2 hardware assumptions** (standing rule; *measured* = seen on this unit, *datasheet*, *static* = from the code or dumps, *guess*): each with the check that settles it before step 5 of the runbook.

| Assumption | Status | Check before the irreversible step |
|---|---|---|
| Reads beyond `0x08040000` cost 56-4176 hclks (H1) | datasheet, unmeasured | `oscm.py bench` (step 2) |
| The V7 loader runs from A' in the slow flash: screen, USB, 4 KB windows fast enough (H2, H16) | guess | step 4: `oscm.py migrate rehearse`, then `oscupdate.py --rehearse app.bin` and its time against 4.2 s |
| Stage 0's scan of A' and B' at every boot is short (H3) | guess | `scan_us` in `oscm.py migrate` after the slots exist (step 3), against `old_scan_us` |
| The unit's stage 0 is the 1,280-byte build (H14) | static: 60 commits give one image, equal to the owner's build dir | `stage0=known-old` in step 3 (M compares the whole 2 KB page) |
| An old V6 loader takes M as a main image (H15) | static: linked at `0x08025000`, 193,844 B, vectors valid | `oscupdate.py` checks it; the loader's `END?` checks CRC and vectors |
| The cell stays at 3900 mV or more through the 76 ms window, a flash stall with no radio or backlight change (H13) | guess for the sag; the gate is on the reading before | `cell_mv` in step 3 and 5; M logs it at the window (`oscm.py log`) |
| Owon's bootloader jumps iff `(first word & 0x2FFE0000) == 0x20000000`, without a CRC, and idles otherwise (H10) | static; measured for the erased page | only matters for a cut; no check possible, the SWD recovery covers it |
| Erase 45 ms typ / 800 ms max, half-word program 47.5 us typ / 215 us max, the CPU stalls meanwhile (H8) | datasheet; slot writes measured (0.4 s) | M's slot writes in step 3 (log lines); the rewrite reports `rewrite_us` |
| The FMC accepts each half-word of the page once, in any order, on an erased page | datasheet; used the same way by `mcuflash.py selftest` and slot writes | none needed |
| Interrupts off for 76 ms (up to 0.94 s) and the watchdog fed (about 12.8 s minimum) do no harm | static | none needed |
| `handoff_jump(STAGE0_BASE, LOAD)` into the new stage 0 works as into the old one | measured for V1 | step 4 does the same jump into A' |
| GD25Q64E erase and program as in the datasheet (H4); partial page programs (H6) | datasheet | `oscm.py dflash-etest` (`erase_us` about 45000, loop ok) and `dflash` (C1 checks) |

---------------------------------------------------------------------------------------------------------------------

## 1. Summary of the plan and of what I recommend

1. **Three firmware generations, deployed in this order, each over a normal update**
   - **C1** (V1 layout, deployable alone): settings move to the SPI0 data flash; the old internal pages stay as a frozen
     copy and are imported once. Proves the SPI driver, timing and the trims' round trip with nothing else changed.
   - **M** (V1 link address, V2 code): imports the settings if C1 was skipped, writes the V2 loader slots into free flash at the
     top, and on the owner's explicit command rewrites stage 0. Then it jumps into the new loader.
   - **N** (V2): installed by the new loader with the normal `oscupdate.py`. From here the unit is V2; no SWD was needed.
2. **The one irreversible window is the stage 0 rewrite** (about 75 ms typical, 1 s at the datasheet's worst), made short and
   survivable: everything else is written and checked first, the rewrite is owner-triggered (not automatic), the page is
   committed by its last half-word (even one bit), it is read back, a failed write retries and then restores the old
   stage 0, and a power cut inside it needs SWD (one new command, `mcuflash.py write-stage0`, rewrites only that page).
3. **Until that window, everything is reversible** (power cuts at any earlier step leave the old layout working), and the
   window can be rehearsed first: M can jump into the new loader in A' (read-only dry run) while stage 0 still points at V1;
   a power cycle returns to the old layout.
4. **Keep stage 0 simple:** no slot-address table. Give it a version tag, nothing else, unless the slot check proves slow
   in the slow flash (section 4.5). **Do not use Owon's unused 16-18 KB** for this project (section 4.6 says what it would buy
   and why it is not worth it now).
5. **FAT later, not now.** This project formats nothing: the 7 MB FAT area is left as it is (stock's old files, the first 1.4 MB
   of it), only the raw region at the end is claimed. FatFs (BSD-style licence, GPL-compatible) is a separate later project
   with a RAM problem to solve first (section 5.6).
6. **Before anything, measure the slow flash on the scope** (section 9, checks H1-H3): the datasheet allows 56 to 4176 hclks
   per read in the data area. The loaders will run from there. This is the riskiest assumption of the whole plan.

---------------------------------------------------------------------------------------------------------------------

## 2. The new memory map

### 2.1 Internal flash (GD32F303VE, 512 KB, 2 KB pages)

| Range | Size | V1 (today) | V2 (new) | Reason |
|---|---|---|---|---|
| `0x08000000`-`0x0800C7FF` | 50 KB | Owon bootloader (code to `0x08008003`, `0x08008004`-`0x0800C7FF` erased) | same, untouched | owner's rule; section 4.6 on the 16 KB gap |
| `0x0800C800`-`0x0800CFFF` | 2 KB | stage 0 (1,280 B of code) | **stage 0'** (same size class, plus a version tag at `+0x7F0`) | where Owon's bootloader jumps |
| `0x0800D000`-`0x080647FF` | 350 KB (`APP_MAX` = `0x57800` = 358,400 B) | loader slots A, B, then main image from `0x08025000` (346 KB) | **main image N** from `0x0800D000` | right after stage 0, in the zero-wait area as far as it goes |
| `0x08064800`-`0x080707FF` | 48 KB | main image (free tail) | **loader slot A'** (image pages, header page `0x08070000`) | slow area; loader runs only to update |
| `0x08070800`-`0x0807C7FF` | 48 KB | main image tail + the 2 settings pages (`0x0807B800`-`0x0807C7FF`) | **loader slot B'** (header page `0x0807C000`) | takes the freed settings pages |
| `0x0807C800`-`0x0807CFFF` | 2 KB | commit record | commit record, **same address** | keeps loader, stage 0 and `slots_app_ok` code unchanged |
| `0x0807D000`-`0x0807FFFF` | 12 KB | Owon per-unit pages | untouched forever | owner's rule |

- Slot size stays `0xC000` (48 KB, header page last), so `SLOT_HEADER_OFF`, the slot judgement, `mkslots.py` and every
  slot test keep their meaning; only the two base addresses change. The loader is 28.9 KB of the 46 KB image area.
- Derivation in `layout.h` (new): `COMMIT_PAGE` fixed; `SLOT_B_BASE = COMMIT_PAGE - SLOT_SIZE`; `SLOT_A_BASE = SLOT_B_BASE -
  SLOT_SIZE`; `APP_BASE = STAGE0_BASE + STAGE0_SIZE`; `APP_MAX = SLOT_A_BASE - APP_BASE`. `SETTINGS_BASE`/`SETTINGS_PAGES` go.
  A frozen copy of the old constants goes to `layout_v1.h` (`#ifdef LAYOUT_V1` in `layout.h` selects it, for tests and the
  migration image only).
- Zero-wait budget: the first 256 KB (`0x08000000`-`0x0803FFFF`, `FLASH_ZERO_WAIT_END`) is the code area. From `0x0800D000`
  that is **204 KB** (`0x33000` = 208,896 B). The image is 173,828 B, so it ends at `0x08037704` and **all of it is fast, with
  35 KB to spare** (today only its first 108 KB is, and 63 KB sit in the slow area). The hot/cold ordering in
  `ld/app.ld.in` stays useful as headroom (it keeps the 35 KB for growth); change its assert from `_hot_end` to the whole
  `_image_end <= FLASH_ZERO_WAIT_END` once the image is at `0x0800D000`, and keep the cold-last order for growth.
- Slot images, the commit record and the calibration record at `0x0807D800` (read at boot, stays) are the only things read
  from the slow area in normal running. Slots are read by stage 0 at every boot (section 4.5).
- The M link must stay below A': M is linked at `0x08025000` and `ld` asserts `_image_end <= SLOT_A_BASE` (limit 254 KB,
  `0x3F800`; M is 174 KB).

### 2.2 SPI0 data flash (GigaDevice 64 Mbit, JEDEC `C8 40 17`, 8 MB, 4 KB sectors; CS PA4, SCK PA5, MISO PA6, MOSI PA7)

| Range | Size | Contents | Reason |
|---|---|---|---|
| `0x000000`-`0x6FFFFF` | 7 MB | **FAT area**, reserved for FatFs (section 5.6). In this project it is **not touched**: stock's old volume stays in it (non-blank only in `0x000000`-`0x16EFFF`, 305 sectors, per the 2026-11-29 backup) | no use for it yet; leaving it keeps a second copy of stock's files and avoids an 80 s to 12 min erase |
| `0x700000`-`0x700FFF` | 4 KB | **superblock** "OSDF": magic, version, region table, FAT state (0 = not ours/stock's, 1 = blank, 2 = formatted), CRC | tools and later firmware can tell this chip is laid out by us; written once, never erased again |
| `0x701000`-`0x710FFF` | 64 KB | **settings ring**: 16 sectors, append-only records in the existing CRC'd format | see 5.3 |
| `0x711000`-`0x711FFF` | 4 KB | the test sector of `:DEBug:DFLASH:ETEST` | erased again after every run |
| `0x712000`-`0x7E3FFF` | 840 KB | **screenshot slots** (2026-11-30): 21 of 10 sectors, `src/shots.c` | the Save key; 20 readable, the 21st is the one erased ahead |
| `0x7E4000`-`0x7FFFFF` | 112 KB | **reserved raw**; stays erased | whatever comes |

All of `0x700000`-`0x7FFFFF` is blank in the backup (checked: no non-blank 4 KB sector at or above `0x16F000`), and the SWD
selftest proved a program and erase of sector `0x7FF000` on this chip (2026-11-29), so the chip accepts writes in our
region (no block-protect bits cover it). The FPGA's SPI1 flash is never addressed by any firmware: there is no SPI1 code
at all, and the SWD tool stays read-only on it.

Alternative for the owner: the whole 1 MB as the ring (256 sectors). Costs nothing but a longer boot scan (about 3 ms to
read 256 first headers) and buys wear leveling nobody needs: a 30-record sector erases once per 30 saves, so the 64 KB ring
lasts about 1,600 days even if a setting changed every 3 s all day, and decades in real use.

---------------------------------------------------------------------------------------------------------------------

## 3. The migration, step by step

### 3.1 Why a bridge image (M) is unavoidable

- The old loader (V6, in the old slots) writes only `0x08025000`-`0x0807B7FF` (`flash_policy_loader`). It cannot write N at
  `0x0800D000`, which is on top of the old slots, nor the new slots.
- The old main image writes only the settings pages and the one armed slot (`flash_policy_app`), at the V1 slot addresses.
- N (174 KB) at `0x0800D000` overlaps the running main image at `0x08025000`, so N cannot be written by the image it replaces.
- M and N together do not fit in one image (V1 `APP_MAX` is 346 KB, but M must stay under A' at 254 KB; N is 174 KB).

So: M is delivered by the **old loader** as a plain V1 update (it is "a main image linked at `0x08025000`"), does everything
that can be done while the old layout still works, flips stage 0, and hands over to the **new loader**, which installs N as a
plain V2 update. M is the same source as N with `-DMIGRATE_FROM_V1`: it links at `V1_APP_BASE`, compiles the migration module,
and carries the V2 loader blobs and the stage 0' blob. The V2 code (new `slots.c` constants, `loader_mgr.c`) is what writes
A' and B': an empty slot area is exactly the existing "neither slot boots" case (`lu_plan` returns `LU_NEEDED`, A then B),
already tested with power cuts. M never touches the old slots.

### 3.2 Sequence on the unit as it is today (stage 0 V1, loaders V6 in A and B, main image at `0x08025000`, settings at `0x0807B800` holding the trims and the MCU temperature offset)

Owner-visible commands, all Tools-Bench `hds25s/tools/` (`oscm.py migrate ...` is new, section 6):

    oscupdate.py c1.bin                 # step 1  (optional but recommended): settings to SPI, V1 layout
    oscm.py bench                       # step 2  slow-flash numbers (H1-H3)
    oscupdate.py migrate.bin            # step 3  M, through the old loader
    oscm.py migrate                     # step 4  status: import, slots, scan time, stage 0 class, ready or why not
    oscm.py migrate rehearse            # step 5  (optional) new loader A' dry run; power cycle returns to V1
    oscm.py migrate stage0 <crc>        # step 6  the rewrite (the CRC is the blob's, from step 4: no accidents)
    oscupdate.py app.bin                # step 7  N, through the new loader (layout asked from the loader)

| # | What happens | Power cut during it | Recovery |
|---|---|---|---|
| 0 | Backups exist and match their hashes (`docs/hardware/README.md`); the settings record is saved (`:DEBug:SETTings?` raw dump in C1, or an SWD read of `0x0807B800`-`0x0807C7FF`) | n/a | n/a |
| 1 | **C1** through the old loader: `BEGin` erases the commit page, image written to `0x08025000`, commit last. On first boot `settings_init` finds an empty ring and imports the newest valid record **verbatim** (same bytes, same CRC: all blocks, the trims, the MCU offset, the unit tag), reads it back from SPI and compares; only then does it run from the ring. The old pages are not erased and stay as a frozen copy | During the update: loader stays, rerun (as every update today). During the import: the SPI record is torn, its CRC fails, the next boot imports again; old pages untouched | none needed |
| 2 | Measure (H1-H3) | none | none |
| 3 | **M** through the old loader, same as step 1. M boots: import as in step 1 if the ring is empty (so C1 may be skipped), then the normal firmware runs with settings in the ring | as step 1 | none needed. If the SPI chip is absent or not `C8 40 17`, M refuses the migration (nothing written), reads the old pages read-only and runs; the old image can be reinstalled by a V1 `oscupdate` (hold F1 at power-on to reach the loader) |
| 3a | About 5 s later, at a quiet moment and with the cell at 3750 mV or USB (the existing `loader_mgr` rules), M writes **A' then B'** into `0x08064800`-`0x0807C7FF`. **Gate: not before the import is verified in SPI**, because B' overwrites old settings page 2 (`0x0807C000`, its header page erase is the first operation) and the tail of page 1 | During the write: the V1 world does not look at those addresses at all (old stage 0 judges only the old slots, the old main image ends below A', the commit page is not written), so the unit boots exactly as before; the next boot's M rewrites the slot (same "cut write" tests as `test_loader_update.c`) | none needed |
| 4 | `oscm.py migrate` reports: import OK, slots `A'=7 B'=7`, slot scan time (CRC of both slots from the slow flash, in ms), the page at `0x0800C800` (CRC and class: *known old V1 build*, *new*, *newer*, or *unknown*), cell and USB, the blob's CRC to type in, and "ready" or the reasons | none | none |
| 5 | **Rehearsal (optional):** `migrate rehearse` jumps (`handoff_jump`) to A' with mailbox `LOAT` (a new value: stay in the loader, dry run). The new loader runs from the slow flash, USB and screen up; `oscupdate.py --status` shows `loader V7 slot A layout 2`; `oscupdate.py --rehearse app.bin` sends N through the real line protocol while the loader **writes no flash** (erase and program skipped, CRC and counts still checked), timing the slow-flash loader end to end (compare 4.2 s over USB). A power cycle goes through the V1 stage 0 back to M | Nothing written, so nothing to cut. If A' hangs: power cycle | none needed |
| 6 | **Stage 0 rewrite** (4.2-4.4). Owner command with the blob's CRC. Preconditions, window, read-back, retry, restore; then M jumps to stage 0' with mailbox `LOAD` and lands in A' ("no committed image": the commit record is M's, whose CRC no longer matches `0x0800D000...`) | **Before the erase: harmless. Inside the window: SWD** (`mcuflash.py write-stage0`, one page, nothing else lost). After the commit half-word: boots stage 0', no window left | see 4.4 |
| 7 | **N** through the new loader: `BEGin` erases the commit page, writes N over the old slots and M, commit last. The old loaders and M are overwritten page by page; nothing depends on them any more | Loader stays; rerun (any link, USB or BLE). The unit stays in A' (blinking light) until N is in | none needed |
| 8 | N boots, settings from the ring (trims applied through the usual path; the unit-tag check still guards them), `loader_mgr` finds A' and B' current | as any boot | none |

The stale old settings page 1 (`0x0807B800`-`0x0807BFFF`) now sits in B' beyond its 28.9 KB image, where nothing reads it. It is
harmless (the slot CRC covers only the image length) and is cleared whenever a longer loader is written there.

**Keeping the trims:** they are bytes of the record (`ilv` block, 48-111, with the unit tag; MCU offset in the `tc` block, 112-119).
The import copies the whole newest record unchanged (any length, any future block: no struct knowledge, so no loss from
a newer record than this build knows), checks it by reading it back, and leaves the source intact until B' overwrites it,
which M refuses to do before the verified import. Trims also exist in Tools-Bench `results/interleave.md` and can be re-found
by Self calibration (about 52 s), so the worst failure here costs minutes, not the unit.

**Invariants M enforces (and `test_migrate.c` checks):**
1. No write to the new slot area before the SPI copy of the settings has been read back and compared.
2. No stage 0 write before: both A' and B' valid by the V2 judgement, import verified, the page classed *known old*, the
   blob's own CRC correct, power gate passed, owner command with the right CRC.
3. M never writes any page of the old slots, the old main image, the commit page, Owon's pages, or the SPI FAT area.
4. M writes `0x0800C800`-`0x0800CFFF` only through `stage0_update.c`, only from *known old V1* to *stage 0' with a higher
   version*, once.

**What if N is never installed:** the unit stays in the new loader (blinking light, screen says why), which is a complete,
supported state for USB and BLE updates. The old M is no longer bootable (stage 0' does not know V1), which is why step 7
follows step 6 in the same session.

### 3.3 Settings written between C1/M and the flip

After the import every save goes to the ring only. If the migration is abandoned before step 6 and a V1 image from before C1 is
reinstalled, it reads the frozen old pages (the settings as of the import). Acceptable; documented in the commit message of C1.

---------------------------------------------------------------------------------------------------------------------

## 4. Stage 0

### 4.1 What stage 0' is

`src/stage0/stage0.c` is unchanged except for the version tag. All addresses come from the new `layout.h` through `slots.c`.
It keeps: power hold first, watchdog feed, slot scan, pick (higher version, A on a tie), F2 rollback, fallback to the main
image if committed, blink-and-wait with the power key. No USB, no flash writes. New: `struct stage0_tag { magic "OSS0",
version }` in a `.stage0_tag` section the linker script (`ld/stage0.ld.in`) pins at page offset `0x7F0` (an assert keeps code
below it), version **2**. The installed stage 0 has no tag and counts as version 1.

### 4.2 The rewrite, one function (`src/migrate/stage0_update.c`, hardware-free over an ops struct like `lu_flash`)

**Classification** of the page at `0x0800C800` (2 KB read, CRC-32):
- *new*: equals the blob, or carries a tag version greater or equal to the blob's: do nothing ("newer-version only").
- *known old*: untagged, and its CRC is in a table compiled into M (every stage 0 build ever put in an `install.bin`; only
  three commits touched stage 0 sources, `69b8328`, `6bc5ed9`, `fb456dd`, so the table has one to three entries, recomputed with
  `tools/build_hashes.sh` on each; the owner's unit is checked by `oscm.py migrate` before the command is given).
- anything else: refused ("unknown stage 0: SWD").

**Preconditions** (all checked immediately before the window, not only at the start of the session):
1. Owner command carrying the blob's CRC-32 (not a boot-time automatism).
2. Blob integrity: CRC of the compiled-in blob equals its build-time CRC; vectors valid (`slots_vectors_ok`: SP in RAM, reset
   odd and inside the page); tag magic and version 2 present; size ≤ page.
3. A' and B' both valid under the V2 judgement over the real flash, and `slots_boot_target` with V2 constants chooses one
   (the same C code stage 0' runs, host-tested).
4. Import verified (ring newest record equals the old page's newest record).
5. Power: cell reading ≥ **3900 mV** (above the 3750 mV loader-write gate; the reading is inflated by about 0.1 V while charging,
   so this is at least 3.8 V real) **and** not mid-USB-transfer. USB power is optional: the cell alone carries one second
   for hours, and USB adds a cable that can be pulled. (The owner's wording was "USB power or battery above a threshold";
   I recommend "battery above a threshold, USB or not".) Power key not down; no auto-off pending; settings flushed; screen shows
   "Layout update: do not power off" one frame before the window (the CPU stalls in the erase).
6. Quiet: no USB reply streaming, no line in the last second, no self calibration, generator state irrelevant.

**The window** (interrupts off, watchdog fed before the erase and before the programming; the code runs from the main image
at `0x08025000`, not from the stage 0 page; an erase stalls instruction fetch for its duration because there is one flash bank):
1. Erase page `0x0800C800`. From here the page reads `0xFFFFFFFF` at offset 0, which Owon's bootloader refuses
   (`(word & 0x2FFE0000) != 0x20000000`, static analysis; on the unit, an erased app range switched the scope off even on USB,
   measured 2026-11-29): the failure is clean, never "run garbage".
2. Program every non-`FF` half-word from offset `+8` upward (code, tag): the vector words are still erased, so the page is
   still invalid while the body is written.
3. Program the reset vector (`+4`, two half-words).
4. Program the SP word last: low half first (`0xFFF0` keeps the word invalid), then the high half. **Commit point = the last
   half-word.** Optional hardening (needs H9 on the scope): write the high half first as `0x2020` (invalid: bit 21 set), and make
   the commit a *single-bit* clear to `0x2000`, so a cut inside it leaves one marginal bit, not a pattern of several.
5. Read the whole page back and compare with the blob (and re-run `slots_vectors_ok`, the tag check and the CRC).
6. On any FMC error or mismatch **inside the window**: repeat 1-5 up to three times; if still bad, write the **old stage 0**
   (its blob is embedded too, the one the classification matched) the same way, so the old layout, which is still intact, is
   back; if that fails as well, stop with an error on screen, interrupts off, watchdog fed, power hold on: SWD.
7. Interrupts on. Log "stage0: rewritten, version 2, N us" and the page CRC. Jump to stage 0' (`handoff_jump(STAGE0_BASE,
   MAILBOX_LOADER)`): the new loader screen is the first thing the owner sees.

Window length: erase 45 ms typical, 800 ms max (datasheet table 4-21); programming about 640 half-words at 47.5 µs typical,
215 µs max: **about 75 ms typical, 0.95 s at the datasheet's worst**, against the watchdog's 12.8 s minimum. For comparison
Owon's own installer holds a 10 s unfed erase.

### 4.3 What a power cut inside the window does

| Moment | Page state | Owon bootloader | Result |
|---|---|---|---|
| Erase running | partly erased: arbitrary bits, might even pass the SP test | may jump into junk, or idle with PA1 low | **SWD** |
| Erased, body being written | `0xFFFFFFFF` at offset 0 | refuses to jump, idles, board switches off when the key is released | **SWD** (`hold-power` first, as in `docs/hardware/README.md`) |
| Vectors written, SP low only | `0xFFFFFFF0` | refuses | SWD |
| During the commit half-word | one marginal bit (hardened) or several (plain) | likely refuses; plain order: could jump with a bad SP and lock up until the watchdog | SWD |
| After the commit | stage 0' complete and verified | jumps | boots the new loader |

SWD recovery is **`tools/re/mcuflash.py write-stage0 build/stage0_page.bin`** (new): erases and programs only `0x0800C800`, same
order, verifies; refuses anything but a stage 0 page of the current layout. No other flash changes, the settings are in SPI and
survive, and N or the loaders need no rewrite if they were already in place.

### 4.4 Why this is as short as it can be

Everything slow and uncertain (SPI import, loader slots, rehearsal, classification, preconditions) happens before the erase;
the window itself is erase + 640 half-word programs + one compare. No code runs from the page being rewritten. No retries
before the verification point beyond what the flash itself needs. Overprogramming the old page in place (clearing bits, no
erase) would have no window at all but is impossible here: slot and app addresses must grow, and flash programming can only clear
bits (and there are over ten constant sites in the old code, `objdump` of `build/stage0.elf`).

### 4.5 Does stage 0' gain anything else? Recommendation

| Idea | Verdict |
|---|---|
| Version tag | **Yes** (needed for "newer-version only") |
| Slot addresses read from a small table | **No.** The table needs a safely updatable home (two pages, sequence number, CRC: a small subsystem; a corrupt table must fall back to compile-time defaults, so the failure modes double) and it only helps address changes, not logic changes. V2 gives margin instead: slot size 48 KB for a 29 KB loader, 350 KB for a 174 KB main image, so no address should need to move again |
| Check the CRC of only the slot that will start, and read the flash by words | **Only if H2 says it matters.** `slots_scan` CRCs both slots byte by byte at every boot; from the slow area that is 2 x 28.9 KB of byte reads at a datasheet cost of 56 to 4176 hclks each (3 ms to over 2 s worst case). M reports the measured scan time (step 4) *before* the flip, and the idea needs `slots.c` and `test_slots.c` property tests (fast pick equals full-scan pick under every damage). It must be decided before the stage 0' blob is final, i.e. before M is built: so measure first (step 2 and `oscm.py bench`) |
| Skip the F2 rollback check cost | part of the above (check the other slot only when F2 is held) |
| Anything touching USB, SPI or flash writes | No (the point of stage 0) |

### 4.6 Owon's unused gap (`0x08008004`-`0x0800C7FF`, 18,428 B; whole pages from `0x08008800`: 16 KB)

Verified in the dump: bytes `0x08008004`-`0x0800C7FF` are all `FF`; the bootloader's last used byte is `0x08008003`
(`0x08008000` page cannot be erased: it holds those four bytes). It is in the code area (zero wait).

What it could buy, and the verdict:
- **Zero-wait capacity for the main image:** not usable. The image is one contiguous blob written at `APP_BASE`; a second segment
  below stage 0 would need a two-segment commit record, a loader that writes outside its range and a second CRC. And it is not
  needed: the image already fits the 204 KB fast area with 35 KB spare.
- **A table or a copy of stage 0:** Owon's bootloader jumps to `0x0800C800` only, so no redundant stage 0 can exist there.
- **Option B, the only real use: make stage 0 itself updatable.** Reduce the page at `0x0800C800` to a frozen ~200-byte
  trampoline (power hold, pick a valid copy of "stage 0.5" by version and CRC, jump) and keep two copies of the real stage 0
  logic (8 KB each) in the gap, written by the main image like loader slots, A/B, header last. Then no stage 0 logic or address
  ever needs SWD again. Cost: the owner's rule broken for 16 KB of erased pages, a second slot mechanism with its own tests
  (`slots.c` generalised, a third image type in `mkinstall.py`, `mcuflash.py`, `flash_policy`), the frozen trampoline
  (smaller than today's stage 0, but the same class of risk: written once, in the same window, so *this* rewrite is the one
  chance to do it), and the 16 KB stays after a restore to stock (harmless: stock's installer erases only `0x0800C800`-`0x0807CFFF`).
- **Verdict:** not now. The cheap, boring V2 margins make a third rewrite unlikely, Option B roughly doubles the stage 0 work and
  test surface for an unlikely future need, and the owner's "Owon's region" rule is cheap to keep. If the owner expects more
  stage 0 logic changes (rollback policy, boot checks), Option B is the moment to do it, because the window exists anyway.

---------------------------------------------------------------------------------------------------------------------

## 5. The data flash

### 5.1 Driver (`src/dataflash.c/.h`, `src/spi_hw.c`)

- Hardware layer `spi_hw.c`: SPI0 master, mode 0, MSB first, software NSS, polled byte transfers (as the proven
  `tools/re/spi_xfer.S`: `0x354` = master, mode 0, PCLK/8), PA4 push-pull output (CS, idle high), PA5 and PA7 alternate push-pull,
  PA6 input; `RCU_APB2EN` SPI0 and GPIOA bits; registers added to `gd32f303.h` from the User Manual (names and addresses are
  facts). Nothing else uses PA4-PA7 (checked: `GPIOA` appears only for pins 0, 1, 2, 3, 9, 10). Interrupt-free; used from the
  main loop only (no locking). Watchdog fed in every wait.
- `dataflash.c` (hardware-free over a tiny bus ops struct: `select`, `xfer`): JEDEC probe (`9F`, requires `C8 40 17`, else the
  whole feature reports "no data flash" and nothing is written), `read` (`03`), `program` (`06` + `02`, split at 256-byte page
  boundaries, poll `05` WIP), `erase_sector` (`06` + `20`, **non-blocking start + `busy()`** so the main loop never waits
  45-400 ms), status read. **There is no chip erase and no block erase in the code.**
- `dataflash_policy.c` decides what a firmware may write, like `flash_policy.c`: N and M may write the superblock and the ring
  only (the FAT area only after FatFs exists); the loaders have **no SPI code at all** (smaller loader, no new failure mode
  where it must not fail). `tests/test_dataflash_policy.c` walks every sector.

### 5.2 Why the loader does not touch SPI

The loader must stay what stage 0 can always rely on. Settings and trims are the main image's business and the update protocol
never needs them (and "an update never touches the settings" stays true).

### 5.3 The settings ring (`settings_log.c` generalised)

- Same record (`magic, seq, version, len, payload, CRC-32`), same blocks, same merge rules, **same VERSION**: nothing in
  `struct settings` changes, so the AGENTS rule about records is untouched.
- The log is generalised from "two pages" to "N units": `struct slog_flash` gets a `read(addr, buf, n)` op (the internal
  flash's is a `memcpy`), a unit count and a unit size (2 x 2 KB internal for the legacy import and the V1 tests; 16 x 4 KB for
  SPI). Records are appended at 4-byte alignment; a record that crosses a 256-byte SPI page boundary is programmed as two
  operations (a cut between them leaves a torn record, which the CRC rejects and the scan skips by its header's length, as today).
- Boot scan: read the first 12 bytes of each unit, take the two newest by sequence number, scan those fully (about 1 ms of SPI at
  15 MHz). Write: append to the newest unit; when it is full or damaged, the next unit (erased first if not blank, **started and
  polled, not waited for**), then the full unit is left alone (no erase of the previous one: the ring itself is the wear leveling).
  A "damaged" unit is erased before any write, as now. A save is one 136-byte program, about 0.5 ms (tPP typical, H4).
- The settings rule "write only in quiet moments because an erase stalls the CPU up to 800 ms" no longer has its reason once the
  ring runs (no CPU stall): leave `settings_poll`'s conditions as they are in this project (diff minimisation), and note in the
  rule that they can be relaxed; `settings_flush()` at power-off becomes about 1 ms instead of up to 800 ms.

### 5.4 The legacy import (C1 and M only, `src/settings_import.c`)

`settings_init`: ring has a valid record -> use it. Else the old two internal pages (`V1_SETTINGS_BASE`) have a valid record ->
copy its bytes with `slog_write` into the ring (same version, same length, new sequence), read the ring back, compare byte for byte;
only on equality use it. Else defaults. Idempotent, safe to cut at any point. N does not compile it
(`SETTINGS_IMPORT_V1`), so N has no knowledge of V1 left once the owner's unit is migrated.

### 5.5 The superblock

Written once by C1/M after: JEDEC OK and the 4 KB sector at `0x700000` and the ring blank. If the raw region is not blank
(another firmware, a chip swap) the feature reports "region not empty" and writes nothing. The superblock is how tools
(`spiflash.py`) and a later FatFs project recognise the layout and its FAT state.

### 5.6 FatFs: later, with these answers ready

- **Needed now?** No. The ring needs no file system and nothing else uses files yet. Formatting is a no-op in this project (section 2.2).
- **Licence:** ChaN's FatFs (R0.15 line) is under its own BSD-style licence: keep the copyright notice and the conditions in
  redistributed *source*, no conditions for binaries. It is GPL-3.0-compatible (the FSF lists the BSD family as compatible; this
  one is no stricter). From memory: **verify the text of the fetched `LICENSE.txt` and of `ff.h`** and record the SHA-256 and
  source URL. Handled like CMSIS (the one existing third-party code): fetched by CMake into `third_party/`, pinned by hash, never
  committed, so AGENTS' "CMSIS is the only third-party code" rule gets a second line. It is ChaN's code, not Owon's `diskio.c`.
- **Size** (estimates, to be measured): about 6-8 KB of flash with `FF_FS_READONLY=0`, `FF_USE_LFN=0`, `FF_USE_MKFS=1`,
  `FF_FS_MINIMIZE=1`; about +4-5 KB for long file names with the CP437 tables. RAM is the real cost: one sector window per
  volume (`FATFS.win[]`), and with `FF_FS_TINY=1` file data share it.
- **Configuration:** read/write, 8.3 names first (auto-numbered `SHOT0001.BMP`, `WAVE0001.CSV` need no LFN; LFN can be added
  later), one volume, no RTOS locking, no exFAT, no relative paths, no string functions.
- **Sector size on this flash:** the chip erases 4 KB, so the natural choice is `FF_MIN_SS = FF_MAX_SS = 4096` with cluster = sector
  (`diskio_write` = erase + program of one whole sector; no read-modify-write because FatFs writes whole sectors). That window is
  4 KB of RAM against about 5.9 KB of headroom above the stack reservation, so the window has to **borrow the record buffer**
  (8,000 B, `deepread.h` ownership) when it is idle, or the project finds RAM elsewhere. 512-byte sectors on 4 KB erase blocks
  would need a flash translation layer: no.
- **Power cuts:** an erase of a FAT or directory sector torn by a power cut loses that sector. Settings are not in the FAT, so the
  consequence is "the files may be lost, the volume is reformatted at the next mount failure" (what stock does). Say so to the
  owner before FAT arrives.
- **Raw-only first:** exactly what this plan does.

---------------------------------------------------------------------------------------------------------------------

## 6. What changes where: ordered work breakdown (4 commits, a 5th later)

Each commit builds warning-free, passes `ctest` (clang and GCC), and leaves the repo deployable as stated.

### Commit 1: settings in the SPI data flash (V1 layout; deployable on its own: this is firmware "C1") -- DONE 2026-11-30, see the status at the top

Files: `src/gd32f303.h` (SPI0 registers, RCU bit), `src/spi_hw.c`, `src/dataflash.c/.h`, `src/dataflash_policy.c/.h`,
`src/settings_log.c/.h` (units, `read` op), `src/settings.c` (backend, `SETTINGS_IMPORT_V1`), `src/settings_import.c`, debug
commands (`:DEBug:SETTings?` raw record, `:DEBug:DFLASH?` JEDEC, status, superblock, last write time; `:DEBug:BENCH?` flash
read and execute timing for H1-H3: CRC over 8 KB of RAM run once from a function in the fast zone and once from an identical
copy beyond `0x08040000`, and CRC over flash in each zone), `CMakeLists.txt`, `tests/CMakeLists.txt`.
Host tests (all new unless noted):
- `fake_dataflash.h`: a NOR chip with the real semantics (program ANDs bits, erase sets `FF`, 256-byte page wrap, `WEL`, `WIP`,
  JEDEC, absent chip reading `00`/`FF`), a step counter for **power cuts at every step with torn half-programmed pages and
  half-erased sectors** (the model of `test_loader_update.c`, at byte granularity).
- `test_dataflash.c`: every op, page-boundary splitting, WIP polling, probe refusals (wrong ID, absent chip, region not blank),
  the policy (nothing outside superblock and ring is ever written, no chip erase exists), the watchdog is fed.
- `test_settings_log.c` (extended): 16 units, a record across a page boundary, cut at every step of every kind of write (append,
  unit change, erase), the newest-two-units scan equals the full scan, records of every length and the block merge unchanged.
- `test_settings_import.c`: old pages valid, torn, blank, 48/112/120-byte and longer records, both pages valid (higher sequence
  wins), a cut at every step of the import (ring state never worse than "no valid record", old pages never modified), byte-for-byte
  equality of the imported record including the trims and the tc block, idempotence, `scope_ilv_foreign` still applies after.
- `test_dataflash_policy.c`: every sector against each image kind.
Hardware: H3-H6, H11 (section 9); `oscm.py bench`, `oscm.py settings`.

### Commit 2: layout V2, stage 0' tag, loader V7, tools (not deployable alone: needs the migration) -- DONE 2026-11-30, see the C2 status at the top

Files: `src/layout.h` (V2, `FLASH_ZERO_WAIT_END` kept, derivation above), `src/layout_v1.h` (frozen old constants), `ld/app.ld.in`
(link at `APP_LINK_BASE`, whole-image zero-wait assert, M's under-A' assert), `ld/stage0.ld.in` (tag section at `+0x7F0`),
`src/stage0/stage0.c` (tag), `src/flash_policy.c` (loader: `[APP_BASE, SLOT_A_BASE)` + commit; app: armed slot only; settings
gone), `src/loader/update.c` and `loader.c` (`:LOADer:LAYout?` -> `<app base hex>,<app max>,2`; mailbox `LOAT` and a dry-run mode
that skips erase and program but keeps every CRC and count; `LOADER_VERSION_DEFAULT` 7), `src/loader_mgr.c` (unchanged logic),
`tools/oslayout.py`, `mkinstall.py`, `mkslots.py`, `check_layout.py` (V1 constants checked against `layout_v1.h`),
`tools/re/mcuflash.py` (V2 constants; `check_install` for V2 and a refusal for V1 images; new `write-stage0`; `selftest`'s default
page moves off `0x0807C000`, which is now slot B's header page), Tools-Bench `hds25s/tools/oscupdate.py` (asks `:LOADer:LAYout?`;
an old loader's error means V1, whose constants stay in the file; `--rehearse`), Tools-Bench AGENTS.md rule text.
Host tests:
- `test_flash_policy.c` rewritten for the V2 ranges (every page against each image; stage 0 and Owon's pages never writable by the
  loader or the app).
- `test_slots.c`, `test_loader_update.c`, `test_loader_mgr.c`, `test_install_image.c`, `test_mkinstall.py`, `test_mcuflash.py`: they
  take their addresses from `layout.h`, so they re-run on V2 unchanged in form; add V1 images refused by `check_install` and the
  V2 `install.bin` structure (stage 0', N, FF padding of about 184 KB up to A', A', B', commit; the same 458,768 bytes).
- `test_layout.c`: `_Static_assert`s of the relationships the migration relies on: V1 main image region and V2 slot area disjoint
  below the 254 KB limit; V2 main image overlaps exactly the V1 slots and V1 main; the commit page is shared; the old settings pages
  lie inside B'; `APP_BASE` = stage 0 end; the image fits the fast area (checked on the real map by `tools/flash_zones.py`).
- `test_update.c`: `LAYout?`, the dry run (flash never touched, counts and CRC as real), `LOAT` mailbox.
- `boot_sim.h` (shared with commit 3): decides what the unit does from a flash image the way Owon's bootloader and stage 0 do (SP check on
  the page; for a tag-less known-old page the V1 judgement from `slots.c` compiled twice, once with `-DLAYOUT_V1` and renamed
  symbols; for a V2 page the V2 judgement), used to assert "boots a loader or main image, or is dead".

### Commit 3: the migration image M and the stage 0 rewrite (deployable; the only way to V2) -- DONE 2026-11-30, see the C2 status at the top

Files: `src/migrate/stage0_update.c/.h` (classify, preconditions, the window, retry and restore), `src/migrate/migrate.c/.h` (state
machine, gating of `loader_mgr`, SCPI `:SYSTem:MIGRate?`, `:SYSTem:MIGRate:REHearse`, `:SYSTem:MIGRate:STAGE0 <crc>`, `:DEBug:MIGRate:CUT <n>` like
`:DEBug:LOADer:CUT`), `tools/mkstage0.py` (blob C file: page image, CRC, version, the known-old CRC table, the old blob),
`CMakeLists.txt` (option `MIGRATE_FROM_V1`, target `migrate`, `build/migrate.bin`), `src/flash_policy.c` (`flash_policy_migrate`:
the stage 0 page, reachable only from `stage0_update.c`), `src/handoff.c` use, Tools-Bench `oscm.py migrate`.
Host tests:
- `test_stage0_update.c`: classification of every kind of page (blank, new, newer, each known-old build, one-bit-different, unknown);
  every refusal (low cell, USB-only low cell, key down, a slot invalid, import not verified, blob CRC wrong, wrong confirm CRC,
  version not newer); **a power cut at every flash operation and every half-word step with torn half-words and half-erased page**:
  after the cut the page is either the old stage 0 untouched (cut before the erase), or invalid at offset 0 (boot_sim: dead), or
  complete (boot_sim: reaches a V2 loader); never "valid SP but incomplete" (plain order) or at most one marginal bit (hardened order);
  retry and restore with injected FMC errors; **no write outside the page** (policy walk, a violation counter as in
  `test_loader_update.c`); the SWD recovery (`write-stage0`'s order) from every dead state gives a bootable page.
- `test_migrate.c`: the ordering invariants of 3.2, idempotence on restart after each step, M refuses without the data flash,
  M never writes an old slot, the old main image, Owon's pages or the FAT area (counted), the rehearsal flag does not change flash.
- `test_migration_flow.c`: start from a V1 flash image built by `tests/make_v1_flash.py` (V1 `install.bin` structure, a settings
  record with trims in the old pages, stage 0 V1 build), run C1/M's import, the A'/B' writes and the rewrite on the fake chips with a
  **cut at every operation of the whole sequence**, "reboot" through `boot_sim`, resume, and assert: the settings record (trims, MCU
  offset, tag) reads back byte-identical from the ring at every point after the import; the unit is never dead outside the window;
  the end state boots A' and accepts N.
- Link check (not a host test): `migrate.elf` fits below A'; `tools/size_report.py`.

### Commit 4: docs, rules, Tools-Bench follow-ups

- `AGENTS.md` rules changed (list in 6.1), `docs/loader-and-updates.md` (flash layout table, stage 0 text), `docs/internals.md`
  ("Settings storage": SPI ring, import; "Flash speed": the new fast-zone budget), `docs/install-recovery.md` (new section 7:
  V2 as built, the migration as done on the owner's unit, SWD recovery of stage 0), `docs/development.md` (layout, file table,
  tools), `docs/hardware/README.md` (data flash map, regions, what stock's FAT leaves), `docs/todo.md` (hardware checks H1-H12),
  `docs/user-guide.md` (settings storage sentence), `tools/re/spiflash.py` (region-aware `selftest` sector on the reserved
  area, `dump` unchanged), Tools-Bench `hds25s/` (README for `oscupdate.py --rehearse` and `oscm.py migrate`, `AGENTS.md`
  hds25s section that names the layout). After the owner's unit is migrated: **delete the migration module** (commit 3's `src/migrate/`,
  `layout_v1.h`, the import) in a cleanup commit, keeping it reachable by a git tag (`layout-v1-migration`): AGENTS says to delete
  what no longer has a reason, and no other unit needs it (any other unit starts with a probe-written `install.bin`).

### Commit 5 (separate project, later): FatFs, `diskio` on the data flash, formatting, file commands (screenshots, waveforms, logs)

### 6.1 AGENTS.md rules touched

| Rule | Change |
|---|---|
| "Never write `0x08000000`-`0x0800C7FF`..." | Unchanged (Option B would amend it). The range line reads "stage 0, the loader slots and the main image fit `0x0800C800`-`0x0807CFFF`" and stays true |
| "Flash writes ... decided only in `flash_policy.c`" | Loader: `0x0800D000`-`0x080647FF` and the commit page; main image: the one armed slot only (no settings pages); M additionally the stage 0 page through `stage0_update.c` only. Add: SPI writes decided only in `dataflash_policy.c`, never by a loader |
| "Stage 0 is never updated ..." | "Stage 0 is rewritten once, by the migration image's `stage0_update.c`, owner-triggered, with the safeguards of `docs/install-recovery.md` section 7; any other change needs SWD (`mcuflash.py write-stage0`)" |
| "Settings records change only with a new VERSION or by appending a block" | Unchanged; storage text says "SPI ring" |
| "Write settings flash only from `settings_poll`'s quiet moments ..." | Reason text updated: SPI writes do not stall the CPU; the conditions stay until someone relaxes them |
| "Never erase MCU flash `0x0807D000`-`0x0807FFFF` or drive `1:`" | Split: the per-unit pages stay never; "drive 1:" becomes "the SPI0 data flash is written only in the superblock and the ring until FatFs exists; the FPGA's SPI1 flash never; stock reformats `1:` if it mounts and fails, so this unit never goes back to stock (owner, 2026-11-30)" |
| "`src/layout.h` is the single source" | V1 constants live in `layout_v1.h`; `oscupdate.py` keeps V1 constants only for old loaders, `check_layout.py` compares them with `layout_v1.h` |
| "The first install ... requires a probe" | Unchanged; add: an SWD install no longer resets the settings (they are in SPI) |
| Flash-zone rule (HEAD) | "main image starts at 0x08025000, only 108 KB fast" -> the whole image is fast from `0x0800D000`; the loader runs from the slow zone (see H2) |
| Tools-Bench hds25s rule "Over BLE, oscupdate.py ..." | Unchanged (no flash write over BLE while the loader erases) |

---------------------------------------------------------------------------------------------------------------------

## 7. Risks

| # | Risk | Likelihood x cost | Mitigation |
|---|---|---|---|
| R1 | Power loss or reset inside the stage 0 window | very low x SWD | owner-triggered, battery gate, 75 ms window, vectors last, retry and restore, `write-stage0` |
| R2 | The loaders run slowly from the slow area (56-4176 hclks per read): updates take much longer, USB interrupts slow | unknown x medium | H1/H2 measured **before** the flip; dry-run rehearsal; fallback: copy the hot loops (CRC, base64, program loop) of the loader to RAM, or revisit the placement |
| R3 | Boot gets slower: stage 0 CRCs both slots from the slow area every boot | unknown x low | M reports the scan time before the flip; word-wise CRC and checking only the starting slot (4.5) decided from the number |
| R4 | The first SPI0 driver in our firmware misbehaves (clock, pins, timing) | low x low (C1 isolates it; the loader has no SPI) | C1 alone first; the proven command set; JEDEC gate |
| R5 | The classification table does not contain the stage 0 on the unit | low x blocks the flip | `oscm.py migrate` shows the page CRC beforehand; add the build to the table (rebuild M) |
| R6 | M is larger than the V1 free area (254 KB) | none today (174 KB) x link error | link assert |
| R7 | N never installed after the flip | owner error x annoying | the unit sits in the new loader; reinstall over USB or BLE, nothing lost |
| R8 | A partial program leaves a marginal bit that boots sometimes | very low x SWD | hardened commit (H9), read-back, the page is checked again at every M start |
| R9 | The data flash has block-protect bits set in its status register by stock | low x settings not saved | the top sector accepted program and erase on 2026-11-29; `:DEBug:DFLASH?` shows the status register; the first write is read back and the feature reports "read only" |
| R10 | Partial page programs per page beyond the chip's limit | settled: the GD25Q64E datasheet (7.13, Page Program) says fewer than 256 bytes program "without having any effects on the other bytes of the same page" and states no limit | records are programmed once each, at most 7 per 256-byte page |
| R11 | Another oscupdate/loader pairing mistake (old tool, new loader, or the reverse) | medium x message | `:LOADer:LAYout?`, refusal text naming the layout |
| R12 | A unit restored to stock reformats `1:` over our raw region | owner decided: never | documented |

---------------------------------------------------------------------------------------------------------------------

## 8. Open questions for the owner

1. **Stage 0 rewrite triggered by an explicit command with the blob's CRC, not automatic?** (Recommended; it also lets you read the
   slot scan time, the stage 0 class and the cell first.)
2. **Battery gate for the rewrite:** cell reading at least 3900 mV, USB optional? Or require USB as well as 3900 mV?
3. **Owon's gap (section 4.6):** keep it untouched (recommended), or take Option B (updatable stage 0) while the window is open anyway?
4. **Raw region split:** 64 KB ring + 956 KB reserved (recommended), or the whole 1 MB as the ring?
5. **Leave stock's FAT contents in the 7 MB area until FatFs lands** (recommended: nothing destroyed, nothing to erase), or erase it now
   (a long chip-side erase, the only destructive step in the whole plan)?
6. ~~GD25Q64 datasheet~~: provided. The part is marked `25Q64ESIG` = GD25Q64E; `vendor/GD25Q64E_Datasheet.pdf` (timings in
   `docs/vendor-docs.md`).
7. **C1 as a separate first deployment** (recommended: SPI risk and layout risk never move together), or fold the import into M only?
8. **Keep the migration code in the tree after your unit is migrated,** or delete it and keep a tag (recommended)?
9. **Stage 0' extras:** only the version tag (recommended), or also the faster slot check if the numbers (section 4.5) justify it?
10. **Accept the interim "loader only" state** between steps 6 and 7 (a minute or two, recoverable over USB or BLE)?
11. **FatFs later:** accept 4 KB sectors with a borrowed RAM window and files that may be lost on a power cut during a write?

---------------------------------------------------------------------------------------------------------------------

## 9. Hardware assumptions (the standing rule) and the checks to run on the scope

Status: **measured** = seen on this unit; **datasheet** = from the manual or datasheet in `vendor/` (page cited); **static** =
from the firmware analysis, not observed; **guess** = nothing yet.

| ID | Assumption | Status | Check on the scope (owner present; USB; `oscm.py`) |
|---|---|---|---|
| H1 | The first 256 KB (`0x08000000`-`0x0803FFFF`) are read at CPU speed; beyond, "a long delay": 1 hclk vs 56-4176 hclks per read | **datasheet**: User Manual 2.2 ("no waiting time within first 256K bytes ... a long delay when CPU fetches the instructions out of the range"), datasheet Table 4-21; **not measured** (todo.md item 12) | `:DEBug:BENCH?` (C1): the same kernel from the fast zone and from a copy beyond `0x08040000`, in DWT cycles; and CRC over flash in each zone, byte and word reads. Also read `FMC_WS`/`FMC_WSEN` (`0x40022000`, `0x400220FC`): the bootloader might leave wait states on |
| H2 | The loader (USB, base64, CRC, flash loop) is fast enough from the slow zone | **guess** | `oscupdate.py --rehearse app.bin` against A' (step 5): throughput versus the 4.2 s from fast flash; plus `*IDN?` latency and a screenshot-sized reply |
| H3 | Stage 0's slot scan from the slow zone is short enough (both slots, byte CRC, every boot) | **guess**; bounds from H1: 3 ms to 2 s | `:SYSTem:MIGRate?` scan time after A'/B' exist (M measures the real `slots_scan` over them with DWT) |
| H4 | GD25Q64E timing: page program 0.5 ms typ, 4 ms max; 4 KB sector erase 45 ms typ, 800 ms max (worst temperature grade); chip erase unused. Poll the busy bit, never fixed delays; a save that erases a sector may take 0.8 s, in the background | **datasheet** (GD25Q64E AC characteristics) | `:DEBug:DFLASH?` logs the last program and erase times; compare with the 2026-11-29 SWD selftest |
| H5 | SPI0 from our clock tree at PCLK2/8 (and /4) gives a clean read, program and erase | **measured** under the stock clock tree via SWD (JEDEC `C8 40 17`, program, erase, verify, 2026-11-29); **not** with our clock configuration | C1 on the unit: JEDEC, write/read-back of the superblock, 10,000 reads compared |
| H6 | Partial page programming (several records per 256-byte page) is allowed | **datasheet** (GD25Q64E 7.13: other bytes of the page unaffected) | C1 writes at most 7 records per page; read back; datasheet (question 6) |
| H7 | A power cut in a sector erase or page program leaves a block that fails its CRC or reads blank, never a valid-looking wrong record | **datasheet**-generic; CRC covers it | host model with tearing (commit 1); on hardware: cut USB and cell tap during `:DEBug:DFLASH:CUT`-style repeated saves, then check the record (needs a spare unit or the owner's acceptance) |
| H8 | Internal flash: erase 45 ms typ, 800 ms max per page; half-word program 47.5 µs typ, 215 µs max; CPU stalls in the erase | **datasheet** Table 4-21; **measured** slot B write 0.4 s and the settings write times in the log | The M log prints the rewrite's window time in µs (DWT) |
| H9 | Re-programming a non-erased half-word to clear more bits (the single-bit commit) is accepted by the FMC (`FMC_WSEN.BPEN`, "program each bit") | **guess** (the register is documented, behaviour unseen) | `mcuflash.py selftest`-style on a blank page (SWD, once), or skip the hardening |
| H10 | Owon's bootloader jumps only when the SP word passes `(w & 0x2FFE0000) == 0x20000000`, never checks a CRC, and idles with PA1 low otherwise | **static** (`install-recovery.md` section 1); **measured** for the erased case (2026-11-29: scope switched off even on USB) | none beyond what exists. The junk-with-valid-SP case is unobserved on purpose |
| H11 | PA4-PA7 are free in our firmware and the data flash is on SPI0 only | **static** (grep of `GPIOA`; firmware analysis pin table), **measured** (SWD tools read the chip on those pins) | C1 reads `9F` |
| H12 | Nothing else sits on the gap `0x08008004`-`0x0800C7FF` | **measured** (dump: all `FF`, last bootloader byte `0x08008003`) | not needed (we do not use it) |
| H13 | The cell reading is within about 0.1 V of the true cell voltage and holds 3.9 V under the 75 ms window | **measured** for the +0.1 V while charging (`docs/hardware/README.md`); the load step is a **guess** | M logs `battery_mv` before and after the window |
| H14 | The unit's stage 0 is one of the known builds | **static** (git history: three commits) | `oscm.py migrate` prints the page CRC; or an SWD read of `0x0800C800`-`0x0800CFFF` |
| H15 | An old loader (V6) accepts M as a normal main image | **static** (M is linked at `0x08025000`, passes `update_image_ok`) | step 3 |
| H16 | USB and the screen come up from a loader running in the slow zone (A' rehearsal) | **guess** | step 5 |

Where the datasheet figures are quoted (`Read time at data flash area 56 .. 4176 hclks`, page 69 of the datasheet text in
`out/vendor-text/GD32F303-DS.txt`, the manual's sentence at 2.2) they are the owner's and `docs/internals.md`'s already-recorded
reading; the plan relies on them only as a reason to measure.

---------------------------------------------------------------------------------------------------------------------

## 10. Alternatives considered and set aside

- **Keep slot A at `0x0800D000`, move only slot B and the main image** (no stage 0 rewrite at all): the loader would stay fast and
  nothing irreversible happens, but 46 KB of the fast zone is taken by a 29 KB loader, and the main image would start at
  `0x08019000` and end at about `0x08044000`, spilling past the fast zone again. The owner's decision 3 is not reachable this way.
- **A forwarding shim in the old slot A** (a tiny valid "loader" at `0x0800D000` that jumps to the real one at the top; stage 0
  unchanged): the slot header page lives at `0x08018800`, inside the region the main image must occupy. Not workable with the main
  image right after stage 0.
- **One fat image carrying both layouts:** 348 KB of image against a 346 KB V1 limit, and it could not overwrite itself.
- **Patching the old stage 0 by overprogramming** (no erase, no window): see 4.4, impossible (addresses must grow).
- **Staging N in the data flash** and copying it from RAM code: needs a new image-receiving protocol in the main image and a RAM copy
  routine; the two-step update with the new loader reuses the proven path instead.
- **Settings in a FAT file:** cuts safety (a torn FAT sector loses the settings); the raw ring has per-record CRCs.
