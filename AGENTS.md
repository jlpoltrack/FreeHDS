# Agent guide: Hardware-OpenHDS

Open-source firmware for the Owon HDS25S handheld oscilloscope, meter and generator (GD32F303VET6 MCU, Anlogic EG4X20 FPGA),
modelled on [OpenOSC](https://github.com/bve/OpenOSC) but independent of it. Our stage 0 sits at `0x0800C800`, the main image
at `0x0800D000`, the resident loader in slots A' and B' (layout V2, `src/layout.h`); Owon's bootloader and the unit's
calibration stay untouched. Users: `README.md`, `docs/user-guide.md`. Build, tests, tools, source layout and debugging:
[docs/development.md](docs/development.md). The stock firmware analysis, hardware notes and SWD tools are here too
(`docs/re/`, `docs/hardware/`, `tools/re/`); Tools-Bench `hds25s/` keeps the host tools (`hds.py`, `oscm.py`,
`oscupdate.py`, ...), the BLE bridge and the power results. Change Tools-Bench `hds25s/tools/hds25s.py` together with the
firmware.

## Rules

Flash and storage (no Owon firmware file exists to recover from; no plan to go back to stock, though `mcuflash.py restore-app` stays for it):

- **Never write MCU flash `0x08000000`-`0x0800C7FF` (Owon's bootloader) or `0x0807D000`-`0x0807FFFF` (upgrade flag,
  identity, calibration: the only copy)**, and never the data flash below `0x700000` (stock's FAT; stock reformats it if
  mounting fails) or the FPGA's SPI1 flash (owner, 2026-11-29/30). Everything of ours fits `0x0800C800`-`0x0807CFFF` and the
  data flash's `0x700000`-`0x7FFFFF` (superblock, 64 KB settings ring, one test sector, the screenshot slots from `0x712000`,
  the reference waveforms' 32 KB from `0x7E4000`; the last 80 KB stay erased for later).
- **Our flash writes go through `flash.c` and `flash_policy.c`; data-flash writes are decided only in `dataflash_policy.c`**
  (no chip or block erase exists; the loaders have no SPI code). The loader writes only the main image's pages and the commit
  page; the main image only the one loader slot being written, between `flash_arm_slot` calls. Never stage 0, never the slot
  that booted, never a slot from the loader: a failed update always leaves the loader in charge, and an update never touches
  the settings. Commit records and slot headers are erased first and programmed last. `test_flash_policy` and
  `test_dataflash` walk every page and sector.
- **Write the GD32 flash only with `tools/re/mcuflash.py` (SWD) or Tools-Bench `oscupdate.py` (USB or BLE, through the loader).**
  mcuflash keeps PA1 high, resets only the core and refuses any page outside `0x0800C800`-`0x0807CFFF`; `write-app` takes only
  a complete V2 `install.bin`, `write-stage0` rewrites only stage 0, `restore-app` writes a full 512 KB dump; halting stock and
  erasing under it hung the algorithm and powered the scope off (2026-11-29). Never erase the loader slots or stage 0 by
  hand. Never build or publish an Owon `.upp`: Owon's bootloader erases stock first, so no backup is possible.
- **The first install needs a probe; every later one goes over USB or BLE** (owner): plan updates and recovery without SWD,
  which is kept for the first install, backups, a layout change and deep debugging.
- **Stage 0 is written only over SWD; loader slots only by the main image (`loader_update.c`) or SWD.** Stage 0 can't be fixed
  without a probe, so it stays tiny (no USB, no flash writes, a version tag at `+0x7F0`) and changes only with a layout
  change. Its slot judgement is `slots.c`, shared with the writer: change it only with `test_slots`. Bump `LOADER_VERSION`
  with any change to the loader's code (an equal version is never rewritten); loader-shared files are listed in
  `docs/development.md`, and a change meant to leave the loader alone must keep `loader_a.bin`/`loader_b.bin` byte-identical.
  The loader keeps `usb.c`; the main image's composite device is `usb_comp.c` (a fix to clock, attach or control-endpoint code
  goes into both). App-only behaviour in a shared file goes under `#ifdef FLASH_FOR_APP`.
- **`src/layout.h` is the single source of the flash layout**: the linker scripts and `tools/oslayout.py` read it; Tools-Bench
  `oscupdate.py` and `tools/re/mcuflash.py` repeat constants, and `tools/check_layout.py` (ctest `layout`) fails when they
  differ. A layout change needs a migration image (the last one: tag `layout-v1-migration`) or an install over SWD.
- **Settings records only grow**: existing bytes keep their place and meaning; a new field takes spare bytes whose zero means
  the default, or a new block of `settings_blocks[]` with its own check, applied through its module's setter. A block that
  fails its check takes its defaults alone; a bad core (first 48 bytes) refuses the record. Anything else needs a new
  `SETTINGS_VERSION`. Keep a downgrade in mind: older builds check the core and the blocks they know (0.6 refused a core field
  holding new bits, 2026-12-01).
- **Settings are written only from `settings_poll`'s quiet moments or at power-off**; the data-flash erase is started ahead
  and polled, never waited out in the main loop (power-off and Restore defaults wait, bounded).
- **Dumps, vendor PDFs, Owon code and the FPGA bitstream stay out of git.** The original dumps (MCU flash, option bytes, both
  SPI flashes) are in Tools-Bench `hds25s/out/firmware/`: never delete or move them; tools here read copies in `out/firmware/`
  whose SHA-256 matches `docs/hardware/README.md`. Record each vendor PDF's source in `docs/vendor-docs.md`.

Startup, hand-over and hardware:

- **Set the power hold (PA1) first and feed the watchdog from the start**: the bootloader starts FWDGT (about 19 s), and the
  board switches off when PA1 drops, even on USB power.
- **Pass between stage 0, loader and main image with `handoff_jump`, never a system reset**: a reset releases PA1 and *likely*
  powers the board off before Owon's bootloader drives it again.
- **`scope_init()` writes what stock's boot writes, in its order**: `tools/scope_boot_check.py` must report 0 differences.
- **Attenuator relays switch only in `scope.c` `fe_gain`/`relay_pulse`, as stock does**: a pulse only when `2A` changes
  (200 mV <-> 500 mV/div), never at boot, resume or unasked, never holding `AE`/`7F` past 400 ms (latching relays, checked
  2026-12-02: `docs/internals.md` "Vertical ranges"). `test_scope_vdiv` holds the sequence.
- **The meter: never select a current path unasked** (a shunt across the leads would short a voltage source; owner): boot,
  defaults and a stored current function give DC V; current needs a deliberate key or `CONF:CURR`/`CONF:MCUR`. **U15 gets only
  stock's bytes (`00`-`03`, `06`, `EE`, started as stock: `AA`=1, 500 ms, `EE`) plus `05`** (frequency, sent once per switch);
  never `CC` (it left U15 sending odd frames until a power-off); any other byte needs the owner and a gated build. Selector
  pins follow stock's wrappers' polarity, not their argument (`meter.c`).
- **Never send stock's factory commands** (`:SECurity`, `SERial`, `DOWNload:TXT`, `Selfcorrec`, `AUTocalibration`,
  `:INTernal`, `PRACTISE:*`): they rewrite per-unit or calibration data. Self calibration is ours (`:SYSTem:TRIM:*`): it moves
  only the position DAC and `5A`, gives every borrowed setting back on every exit (`selfcal_cancel`; `test_selfcal_hw`),
  stores nothing on failure and applies trims only with this unit's tag.
- **Keep `:DEBug:FPGA`'s write guard** (`debug_scpi.c` `write_allowed`): it refuses the relays, U15's power, the generator
  output and the panel driver; add a register there before driving it from a script.
- **Keep the main image below `0x08040000`** (the zero-wait flash; the link asserts it). Rarely run files go in `COLD_FILES`.
- **Use float; double only where `docs/internals.md` "Floating point" lists it** (single-precision FPU; `-Wdouble-promotion`).

Links and shared resources:

- **USART0 (the BLE bridge) runs at the fixed `UART_LINK_BAUD` (`uart_baud.h`), received by DMA at the highest priority**
  (same constant as Tools-Bench `hds25s/firmware/ble_bridge/main/link_baud.h`; change both, scope first). It carries only
  replies, never unsolicited output (the bridge sleeps between commands); init it early (the bridge deep-sleeps after 1 s of
  PA9 low). XON/XOFF never appear in data: the receive path takes them out and XOFF stops our transmitter (`test_flow_link`
  checks both sides; `docs/scpi.md`). A sticky USART error flag is one event (clear STAT0 then DATA, before reading the DMA count).
- **Every SCPI command works over USART0 as over USB**; binary replies go out as `B64 <base64>` lines. Nothing goes out from
  an interrupt or outside a reply.
- **Nothing is in flight on USART0 while the loader writes flash** (no flow control toward our receiver; an erase stalls the
  CPU): the loader takes `:LOADer:PUT` windows and writes only in `update.c` `sync()` and `END?`.
- **Gates on shared resources live in `res.c`** (record buffer, held screen, data flash); callers ask `res_*()`. The USB
  links, USART0 and the drive share one 512-byte reply buffer, one holder at a time. Never draw into the frame while
  `lcd_flush_busy()` (DMA reads it about 3.3 ms). A screenshot holds the screen and the command links while it reads the
  FPGA back, and the next slot's erase is polled.
- **The USB drive writes nothing and never shows a mounted host a changed directory** (`usb_files.h`).

Commands, UI and code:

- **OpenOSC's command set is the only SCPI dialect** (owner): its names and reply forms, never two commands for one thing,
  our own names only where OpenOSC has none (`docs/scpi.md`). Check zoyi_gui's parser before changing a reply.
- **Every setting has an SCPI command** (owner, 2026-12-01): a new menu row gets one (`menu_scpi.c` for menu-only ones); keys
  over `:SYSTem:KEY` only as a stopgap.
- **`src/ui/` stays hardware-free**; menus change settings only through `ui_menu_ops_t` callbacks. Pixel value 0 is the
  FPGA layer, never a UI colour. `src/ui/fonts.c` is generated by `tools/ui_fonts.py`. Check UI changes in the
  `ui_preview` PNGs before committing.
- **No GigaDevice library code** (its licence forbids open-source combination): registers go into `src/gd32f303.h`
  from the User Manual. **GPL-3.0**: copied OpenOSC files keep their notices and source commit; CMSIS Core (Apache-2.0)
  is fetched into `third_party/`, never committed.
- **Our code builds warning-free** (`-Wall -Wextra -Werror`, clang and gcc-16 for the host tests); run
  `tools/release_check.sh` before every commit.
- **Versions and tags only at a release** (owner, 2026-12-01): changes collect under "Unreleased" in `CHANGELOG.md`; a
  release bumps `VERSION` (`main.c`), tags `v<version>` and makes a GitHub release with `app.bin` and `install.bin` built
  from the tag, their SHA-256 in the notes. Other tags only mark archives (`pre-squash-*`, `layout-v1-migration`).
- **Refactors keep images identical** (`tools/build_hashes.sh` on a `git archive HEAD` copy and the tree); a change that
  must alter code but not hardware behaviour passes `tools/regtrace.py old.elf new.elf`.
- **`status` is pinned at `0x20000004`** by `ld/app.ld` (the link fails if it moves); `inject_key` stays at status + `0x3C`.

## Learnings

Lessons with scope and reason are in [docs/learnings.md](docs/learnings.md): read the entries whose scope covers the code
you change. Record new ones there, and delete those whose reason no longer holds.
