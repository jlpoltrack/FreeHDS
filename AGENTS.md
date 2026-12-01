# Agent guide: Hardware-OpenScopemeter

Open-source firmware for the Owon HDS25S handheld oscilloscope (GD32F303VET6 MCU, Anlogic EG4X20 FPGA), modelled
on [OpenOSC](https://github.com/bve/OpenOSC) but independent of it. It replaces Owon's application at
`0x0800C800` with our stage 0 there, the main image right after it at `0x0800D000` and the resident loader in two slots
A' and B' below the commit page (layout V2, `src/layout.h`, `docs/loader-and-updates.md`; the first layout V1 and the
migration image that moved units off it were removed, tag `layout-v1-migration`); Owon's bootloader and the unit's calibration stay untouched. Users:
`README.md` and `docs/user-guide.md`. The stock firmware analysis, hardware notes, historical plan and the SWD tools are
here too (`docs/re/`, `docs/hardware/`, `docs/plan-open-firmware.md`, `tools/re/`), moved from Tools-Bench on
2026-11-30 (owner; relicensed GPL-3.0 by the move). Tools-Bench `hds25s/`
keeps what commands the scope over USB or BLE (`hds.py`, `oscm.py`, `oscupdate.py`, `blelog.py`, `loopcheck.py`,
`deepcheck.py`), the BLE bridge, the camera and the power results.

## Layout and build

The file inventory, build and test commands are in [docs/development.md](docs/development.md).

## Rules

- **Never write `0x08000000`-`0x0800C7FF` (Owon's bootloader) or `0x0807D000`-`0x0807FFFF` (upgrade flag and
  this unit's identity and calibration, the only copy)** (scope: linker script, any flash-write code). Stage 0,
  the loader slots and the main image must fit `0x0800C800`-`0x0807CFFF`. Reason: no Owon firmware file exists to
  recover from (owner, 2026-11-29).
- **Flash writes from our code go through `flash.c`, with the narrowest range per image, decided only in
  `flash_policy.c`** (scope: the loader, the main image, any future writer): the loader the main image's pages
  `0x0800D000`-`0x08064FFF` (below slot A') and the commit page `0x0807C800`-`0x0807CFFF`; the main image only, between
  `flash_arm_slot` calls, the one loader slot being written (A' `0x08064800`-`0x080707FF`, B' `0x08070800`-`0x0807C7FF`; no
  settings pages since V2). Writes to the SPI0 data flash are decided only in `dataflash_policy.c` (the
  superblock sector `0x700000`, the settings ring `0x701000`-`0x710FFF`, the one test sector `0x711000` of
  `:DEBug:DFLASH:ETEST` and the 21 screenshot slots `0x712000`-`0x7E3FFF` of `shots.c`; no chip or block erase exists) and the
  loaders have no SPI code at all (`tests/test_dataflash.c` walks every sector). Never stage 0
  (`0x0800C800`-`0x0800CFFF`), never the slot that boots, never a slot from the loader. The loader must never rewrite
  itself, so a failed update always leaves it in charge; an update never touches the settings. The commit record
  and a slot header are erased first and programmed last. `tests/test_flash_policy.c` walks every page.
- **Stage 0 is written only over SWD (`mcuflash.py write-stage0`); loader slots only by the main image (`loader_update.c`)
  or SWD** (scope: `src/stage0/`, `slots.c`, `layout.h`'s STAGE0_*/SLOT_* values; owner, 2026-11-30). It is the one part
  that can't be fixed without a probe, so it stays tiny (1.3 KB of its 2 KB page, then the version tag at `+0x7F0`), has no
  USB and no flash writes, and changes only with a layout change. Its slot judgement lives in `slots.c`, shared with the
  writer and host-tested; change it only with `tests/test_slots.c`. Bump `LOADER_VERSION` with every loader change
  (an equal version is never rewritten), and write a new slot only in the order header erase, image, read-back
  CRC, header last (`tests/test_loader_update.c` cuts power at every step).
- **Settings records change only with a new `VERSION`, or by appending a block** (scope: `struct settings` in
  `settings_record.h`): existing bytes keep their place and meaning; a new field goes at the end as a new entry of `settings_blocks[]` (`settings_record.c`)
  with a check of its own (zero or the module's default must be right for an older record that lacks it), and
  through its module's own setter in `apply()`. A record of any length loads the blocks it holds whole and the
  defaults for the rest, so older records and records of newer builds both load (`slog_merge`,
  `tests/test_settings_log.c`); a block that fails its check takes its defaults alone, the core (first 48 bytes) refuses
  the record. Anything else that changes a layout needs a new `VERSION`: an older record then gives the defaults.
- **Write settings only from `settings_poll`'s quiet moments or at power-off** (scope: `settings.c`): on the internal
  flash an erase stalls the whole CPU up to 800 ms (one flash bank, vectors in flash), so not while a key is down, a
  USB reply streams, commands arrive or the power box is up. Since C1 the settings go to the data flash (layout V2 has no internal copy: without the chip nothing is kept), where an
  erase stalls nothing and is started ahead of need and polled (`slog_try_write`, never a wait in the main loop), so
  these conditions could be relaxed; they stay until someone needs that (2026-11-30). Power-off and Restore defaults
  still wait (`slog_write`, bounded).
- **The loader draws only between bytes** (scope: `loader.c` `ui_poll`; owner, 2026-11-30): a frame only when the
  state or the percentage changed, at most every 150 ms, with no UART byte for 10 ms, no queued line and no USB reply
  out. The loader screen is hardware-free (`ui/loader_screen.c`); `lcd.c`'s log lines go to `log_stub.c`, since
  USART0 carries only the loader's replies.
- **Pass between stage 0, loader and main image with `handoff_jump`, never a system reset** (scope: `handoff.c`, any
  restart): a reset returns the GPIOs to inputs, PA1 included, and *likely* powers the board off before Owon's
  bootloader drives PA1 again (untested on purpose). `mcuflash.py` resets only the core for the same reason.
- **`src/layout.h` is the single source of the flash layout** (scope: every address; V2 since C2): the linker scripts
  (`ld/*.ld.in`, preprocessed with it) and `tools/oslayout.py` (`mkinstall.py`, `mkslots.py`) read it; Tools-Bench
  `oscupdate.py` and `tools/re/mcuflash.py` repeat some constants, and `tools/check_layout.py` (ctest `layout`) fails when
  they differ. Change the layout there, then those two files, then run the checks; a layout change needs a migration
  image (the last one is at tag `layout-v1-migration`) or a new `install.bin` over SWD.
- **Set the power hold (PA1) first and feed the watchdog from the start** (scope: startup and every blocking
  loop). The bootloader starts FWDGT (about 19 s) before jumping to us, and the board switches off when PA1 drops,
  even on USB power (`docs/hardware/README.md`, 2026-11-29).
- **Write the GD32 flash only with `tools/re/mcuflash.py`, or the loader through Tools-Bench `oscupdate.py`**
  (scope: any MCU flash write; development): mcuflash refuses pages outside the app range, keeps PA1 (power hold)
  high and resets only the core before running a flash algorithm. Halting the stock firmware and erasing under it
  hung the algorithm and the scope switched itself off, even on USB (2026-11-29; recovery in
  `docs/hardware/README.md`). It takes only a complete V2 `install.bin` (stage 0 with its version tag, the main image, loader slots A' and B',
  the commit record, all checked): it refuses a bare loader, a bare main image and a V1 image; `write-stage0` rewrites only
  the stage 0 page (2026-11-30). Never erase the loader slots or stage 0 by hand (`docs/install-recovery.md`
  section 6).
- **Never erase MCU flash `0x0807D000`-`0x0807FFFF`; never touch `0x000000`-`0x6FFFFF` of the data flash** (scope:
  any flashing or replacement firmware; owner, 2026-11-30): the per-unit record (serial, tables), upgrade flag and
  calibration files live in the MCU pages; stock's FAT volume `1:` fills the data flash's first 7 MB, and stock
  reformats it if mounting fails (so this unit never goes back to stock). Our raw region `0x700000`-`0x7FFFFF` of the
  data flash is ours: the superblock, the 64 KB settings ring, one test sector (erased again after every run), the
  screenshot slots (840 KB from `0x712000`), and the last 112 KB stay erased for later.
  The FPGA's SPI1 flash is never addressed by any firmware.
- **The first install of the open firmware requires a probe; later ones go over USB or BLE** (scope: install and
  recovery work; owner, 2026-11-29). Settings live in the data
  flash since C1, so a probe install no longer resets them (the internal pages it erases were only a frozen copy). Updates, the loader's own included, are in `docs/loader-and-updates.md`. This unit
  stays on OpenScopemeter (owner, 2026-11-30: never back to stock), so SWD is kept only for the first install, the
  flash backups and a stock restore; plan updates and recovery without it. Never build or publish an Owon-format
  `.upp` package: Owon's bootloader erases stock before our code runs, so no backup is possible
  (`docs/install-recovery.md`).
- **Vendor PDFs stay out of git** (scope: `vendor/`, git-ignored; moved from Tools-Bench `hds25s/` with
  `docs/vendor-docs.md`, owner, 2026-11-30): copyrighted; record where each came from in `docs/vendor-docs.md`.
- **Firmware dumps stay out of git, and the originals stay put** (scope: `out/firmware/`; owner, 2026-11-30): they
  are Owon's code and the only backup of this unit's stock firmware and calibration. The originals (and the SPI
  flash dumps) are in Tools-Bench `hds25s/out/firmware/`: never delete or move them. Tools here read copies in this
  repo's `out/firmware/` (`gd32f303-flash-a.bin`, `swd-boot.log`, `sweep-*.txt`, `emu-*`): copy a file in only after
  its SHA-256 matches `docs/hardware/README.md`. The GD32F303 is read over SWD at 500 kHz (2 MHz failed
  mid-dump, 2026-11-29).
- **GPL-3.0** (scope: the whole repo), to allow reuse of OpenOSC code. Copied OpenOSC files keep their notices and
  name the source commit at the top. ARM's CMSIS Core headers (Apache-2.0) are the only third-party code; they
  stay in `third_party/`, fetched, never committed. The UI fonts' bitmaps come from X11 misc-fixed (public
  domain), converted into `src/ui/fonts.c`.
- **`src/ui/` stays hardware-free** (scope: the UI toolkit): no register, FPGA or `lcd.c` calls; it draws into a
  frame handed to `gfx_init()` and reads keys only as `keys.h` numbers, so `test_ui` and `ui_preview` run on the
  host. Menus change settings only through `ui_menu_ops_t` callbacks by id.
- **Pixel value 0 is the FPGA layer, never a UI colour** (scope: UI drawing): fill bars and panels with `UI_BG`
  or `UI_PANEL`, and leave 0 only where the trace must show. Every non-zero value is opaque over the waveform.
- **`src/ui/fonts.c` is generated** (scope: fonts): change `tools/ui_fonts.py` and rerun it with the misc-fixed
  BDFs; the `UI_*` glyph macros in `fonts.h` follow its `EXTRAS` order.
- **Check UI changes in the preview** (scope: `src/ui/`, `tests/ui_preview.c`): build the host tests and look at
  `build-host/ui-preview/*.png` before committing; text that doesn't fit is cut at its box, not wrapped.
- **No GigaDevice library code** (scope: the whole repo, including headers and build files): nothing from GD's
  firmware, standard peripheral or USB libraries, not even its CMSIS copy or device header. Registers go into
  `src/gd32f303.h`, written from the User Manual (names, addresses, bits are facts; GD's header text is not).
  Reason: the library's `LICENSE` (GigaDevice SLA) forbids combining it with open-source terms in clause 4(5),
  so the owner had it replaced (2026-11-29).
- **Never copy Owon code or the FPGA bitstream into this repo** (scope: everything committed): the bitstream stays
  in each unit's own SPI flash.
- **A screenshot (Save key, `DISP:DATA? PNG`) is read back from the FPGA into the record buffer, and holds the screen meanwhile** (scope: `main.c`'s draw
  and command gates, `shots.c`, `scrpng.c`, `debug_scpi.c`; 2026-11-30): while `shots_busy()` or `scrpng_active()` nothing is drawn (the FPGA's picture
  must not change, no LCD frame during the read-back), no USB or USART0 command is taken, and the record buffer is the job's (3,200 bytes); the power box and
  power-off abort the save (`shots_abort`). The next slot's erase is done ahead and polled (`df_busy()`), never waited out, and the settings writes wait for it.
  The picture is a PNG written by our own encoder (`png_enc.c`, fixed Huffman, no library): the slot's 10 sectors hold its worst case (40,431 bytes of stored
  rows, asserted by `PNG_FILE_MAX`); change the encoder only with `test_png_enc` (zlib reads its files) and keep that bound.
- **The data flash runs at 30 MHz (PCLK2/4)** (scope: `spi_hw.h`; owner, 2026-11-30): the datasheet allows 80 MHz for read and 104 MHz for the
  rest; the PCB traces at 30 MHz are not checked. `-DDATAFLASH_SCK_DIV=8` is the way back to 15 MHz.
- **Gates on the shared resources live in `res.c`** (scope: the record buffer, the held screen, the data flash; review section 3,
  2026-11-30): a new user of one adds its flag to the gates there, and callers ask `res_*()`, never combine the busy flags
  themselves. Two exceptions stay USB-only by design: `decode_scpi.c` and `zoyi_scpi.c` check `usb_tx_busy()` (the reply they lend to).
- **Never draw into the frame while `lcd_flush_busy()`** (scope: `scope_ui.c`, `meter_ui.c`, `gen_ui.c`, `power_ui.c`, anything
  that writes the frame or `gfx_*`; 2026-11-30): the DMA channel reads it for about 3.3 ms after `lcd_flush_begin()`. A draw
  starts only when it is false (else the next pass), `lcd_flush()` and `lcd_flush_wait()` wait, and the main loop calls
  `lcd_poll()`. One buffer, because RAM has no room for two. The loader uses only `lcd_flush()` (by the CPU).
- **Our code builds warning-free** (`-Wall -Wextra -Werror`); the CMSIS headers are included as system headers.
- **Nothing is in flight on USART0 while the loader writes flash** (scope: the loader's UART link,
  `oscupdate.py --ble`): no flow control toward the scope's receiver (XOFF only stops its transmitter), and a flash erase stalls the CPU up to 800 ms, so bytes sent meanwhile
  are lost. Hence the windows: `:LOADer:PUT` lines (no reply, no flash write, each with its own CRC-32), then
  `PUT?`, which writes the complete pages and answers with the in-order count; the host sends the next window
  only after that reply (`DATA?` is the same one line at a time), and set commands are joined to a query in one
  line. Flash is written only in `update.c` `sync()` and `END?`. A loader change goes in through the main image (`loader_mgr.c`) or, for a layout change, the probe
  (`mcuflash.py write-app build/install.bin`).
- **USART0 runs at one fixed rate, `UART_LINK_BAUD` (460800), received by DMA** (scope: `uart_baud.h`, `uart_rx.c`, `uart_dma.c`,
  `uart_link.c`, `loader.c`; owner, 2026-11-30: development, no mixed generations): the same constant as Tools-Bench's
  `ble_bridge/main/link_baud.h` (`tools/check_layout.py` compares them; change both, then rebuild and update the scope before the
  bridge). Reception is DMA0 channel 4 into a 2 KB ring, polled in the main loop (`uart_link_poll()`, the loader's `uart_drain()`),
  at the highest DMA priority: keep it above the LCD flush (channel 0) and never add a per-byte receive interrupt. The loader's
  flash writes stall the poll (the host sends nothing then). 921600 only as a `-DUART_BAUD` experiment.
- **XON (0x11) and XOFF (0x13) from the bridge are never part of USART0 data, and the scope stops transmitting at XOFF** (scope:
  `uart_rx.c`, `uart_flow.c`, `uart_scpi.c`, `loader.c`; owner, 2026-11-30): the receive path takes both out of the stream before the
  line ring (loader included, which only drops them, since its replies are at most 130 bytes); never put either byte in a command or
  reply. A pause not refreshed by XOFF for 1 s ends by itself (counted; `:SYSTem:UART:BAUD?`), so keep the bridge repeating XOFF
  every 250 ms (`ble_bridge/main/flow.h`; `tests/test_flow_link.c` compares the two sides). The loader changes with it: V10.
- **A sticky USART error flag is one event** (scope: `uart_rx.c`, `uart_dma.c`; 2026-11-30): it clears only by STAT0 then DATA (manual
  p. 457) and DATA is the DMA's, so `uart_dma_poll` reads STAT0 before the DMA count and `uart_rx_poll` counts a flag seen again with no
  byte between as the same event. Reading STAT0 after the count, or counting per poll, gave 41,771 flags for 192 bytes.
- **USART0 sends only replies, never unsolicited output** (scope: `uart_scpi.c`, `loader.c`, anything else on PA9): the BLE
  bridge light-sleeps between commands and drops bytes that arrive then; it stays awake only from a write until
  its reply has been quiet 30 ms (Tools-Bench `hds25s/firmware/ble_bridge/main/main.c`). Init USART0 early:
  the bridge deep-sleeps after 1 s of PA9 low.
- **Every SCPI command works over USART0 as over USB; binary replies go out as base64** (scope: `uart_scpi.c`,
  new commands; owner, 2026-11-30: USB unplugged, BLE only): a command needs no USART0 code. Its reply goes through
  `scpi_execute()`; one with an `ext` part, `raw`, `more` or a control character is sent as `B64 <base64>\r\n`
  of the bytes USB would carry (the bridge cuts binary at a zero byte). Never send output of any kind from an
  interrupt or outside a reply, keep the TX ring fed from the main loop, and gate anything that reads the record
  buffer or draws a frame on `uart_scpi_busy()` (`docs/scpi.md` "Over BLE (USART0)").
- **Never select a current input path unasked** (scope: `meter.c` patterns `PAT_A`/`PAT_MA`, `main.c`): boot and
  every default stay in volts; current needs `meter_select(f, true)` from a deliberate key or an explicit SCPI
  command (`CONF:CURR`, `CONF:MCUR`; owner, 2026-11-29), and the screen shows it.
  The stored settings bring back the last function used, but a current one gives DC V (`meter_set_resume`,
  `settings.c` `apply`; owner, 2026-11-30).
  Reason: the current path puts a shunt across the leads, so a voltage source on them would be shorted (owner,
  2026-11-29).
- **Pins of the meter selector follow the stock wrappers' polarity, not their argument** (scope: `meter.c`
  patterns). Stock's set/clear wrappers for PB5, PB6, PB7 and PD6 drive the pin *low* on argument 1; PB8 and PD3
  drive it high (`08014314`, `08014354`). The levels in `meter.c` match the pins measured on stock.
- **Test keys without the owner through `status.inject_key`** (scope: `main.c`): over USB
  `:KEY <n>[,<ms>]` (Tools-Bench `oscm.py key 5`) or `:SYSTem:KEY <name>[,<ms>]`, or over SWD a key number 1-18
  (ms << 8 above it) to `0x20000040` (`mww 0x20000040 3`); main hands it to `keyev.c`, which presses it for `ms`
  (default 100) like the panel and clears the field, so a hold needs `ms` of 1000 or more and an arrow's repeat 400. Keep the field at status + `0x3C` (status is pinned at `0x20000004`); the
  owner asked for unattended key tests.
- **Prefer USB to SWD** (scope: development; owner, 2026-11-29): updates (`oscupdate.py`), status, log,
  screenshot, keys and FPGA registers all go over USB (`docs/loader-and-updates.md`, `docs/scpi.md` "Debug commands"; Tools-Bench `oscm.py`).
  SWD is for the first install, loader changes, stock and deep debugging.
- **Press stock's keys over SWD, don't ask the owner** (scope: stock firmware, debugprobe attached; owner,
  2026-11-29): `tools/re/meterlink.py --boot-tx S --press KEY` (5 = Mode). It breaks after stock stores its
  key-scan result (`0x0802FB7E`) and overwrites `0x200000C8` for 12 scans; a data watchpoint on the result was
  unreliable. Screen mode on stock: `SYST:MODE SCOP|DMM|GEN`.
- **See the screen over SWD** (scope: stock firmware, or ours without USB; debugprobe attached):
  `tools/re/fpgashot.py` reads the composed screen (MCU layer plus FPGA traces) back through FPGA regs
  `0xA0`-`0xA5` in about 6 s. FPGA registers take 16-bit writes only (`mwh`): a 32-bit `mww` becomes two writes to
  the same register.
- **Keep `:DEBug:FPGA`'s write guard** (scope: `debug_scpi.c` `write_allowed`): it refuses registers that drive
  the input relays, U15's power, the generator output and the panel driver. Add a register there before it is
  ever driven from a script.
- **Start U15 as stock's boot does, never with `0xCC`** (scope: `meter.c`): reg `0xAA` = 1, 500 ms, `0xEE`
  (`08019C08`). `0xCC` comes from stock's DMM-calibration path; sent by an early build, it left U15 sending
  odd frames (range 0, `EE` in the count) under stock too, until the scope was powered off (2026-11-29).
- **U15 gets only bytes stock sends, except `05`** (scope: `meter.c`; owner, 2026-11-30): stock sends `00`, `01`,
  `02`, `03`, `06`, `EE` (and `CC` for calibration, never by us). `05` (frequency on AC V, from dbscrN's HDS2102S
  notes, toggled cleanly on this unit 2026-11-30) goes out once per switch and is never retried (it toggles);
  `-DMETER_FREQ=OFF` compiles it out. Any other new byte needs the owner's approval and a gated build first.
- **`status` is pinned by `ld/app.ld`** (scope: linker script, `main.c`): `.bss` comes first in RAM, `status`
  4 bytes in, and an `ASSERT` fails the link if it moves. It sat at `0x20000004` only because `.data`
  held 4 bytes, until the first initialised statics moved it to `0x2000001C` (2026-11-29).
- **`scope_init()` writes what stock's boot writes, in its order** (scope: `scope.c`): run
  `tools/scope_boot_check.py` after any change; it must report 0 differences against `swd-boot.log`. Leaving
  out the generator table/DACs, LCD writes and `0xAA` is deliberate (the script's `SKIP`).
- **V/div is stock's ten ranges, 10 mV-10 V at the BNC, for CH1 and CH2; the attenuator relays are switched only by
  `scope.c` `fe_gain`/`relay_pulse`, as stock does** (scope: `scope.c`, `main.c`, `modes.c`; owner, 2026-11-30, lifting
  the earlier 500 mV limit). Stock brackets a change of `0x2A` (500 mV and up = 1) with `0xAE`/`0x7F`: both 1 after the
  trims, 100 ms, then `2A` and `58`, both 0 again 400 ms later (`scope_relay_poll`, called in every screen). Ours pulses
  only when `2A` changes (200 mV <-> 500 mV), so steps within 500 mV-10 V stay byte-identical to the build before the
  lower ranges (checked 2026-11-30 on the old and new `scope.c`, all pairs, both channels, positions, levels). The
  relay type is not known (*likely* latching coils); so: no pulse at boot, resume or unasked (Auto Setup: at most one
  per channel and round), `2A`/`AE`/`7F` stay refused by `:DEBug:FPGA`, never hold `AE`/`7F` past the 400 ms (the
  loader hand-over releases them). `tests/test_scope_vdiv.c` (stock's emulated steps,
  `tools/gen_vdiv_cases.py`) holds the order, the 100 ms and the 400 ms; a hardware check is in `docs/todo.md`.
- **Self calibration borrows the live settings and gives them back on every exit** (scope: `selfcal.c`, `selfcal_hw.c`, any
  procedure that changes ranges, CH2, timebase, positions or the generator; owner, 2026-11-30): a refusal, Back, `:SYSTem:TRIM:ABORt`,
  a screen change, power-off and the loader's request all end in `selfcal_cancel` (the trims as before, then `hw_end`: ranges,
  timebase, CH2, sweep, trigger source, positions, run state, the generator's every setting and its output off first), and a
  failed run stores nothing. The settings are not saved and auto-off waits while it runs (`main.c`), and the record buffer
  is used only when no reply is going out (`hw_ready`). Its SCPI names are `:SYSTem:TRIM:*`, never stock's factory commands'
  (`Selfcorrec`, `AUTocalibration`, `:INTernal`, ...), which it must never send; the zero step moves only the position DAC
  (`50`/`51`) and the image step only `5A`. The trims carry a tag of this unit (a hash of its calibration record, `scope_unit_tag`):
  trims with another unit's tag are never applied (`scope_ilv_foreign`). `tests/test_selfcal_hw.c` compares every setting before and after.
- **Only the first 256 KB of flash is read without a delay: keep the main image below `0x08040000`** (scope:
  `ld/app.ld.in`, new files; 2026-11-30): beyond it each read costs 56-4176 hclks (datasheet table 4-21). Since V2 the image
  starts at `0x0800D000`, so all its code and constants are fast and the link asserts `_fast_end <= FLASH_ZERO_WAIT_END`
  (the loader copy it carries may run past it: read only to rewrite a slot); the hot/cold order stays as headroom
  (`_hot_end`). A file whose code runs rarely goes in `COLD_FILES`, a UI file's constants in `UI_FILES`. The loaders in A'
  and B' run from the slow flash: measured with the migration image on 2026-11-30 (a word read about 19 cycles more, the V7
  loader took updates at 6.8 kB/s; `docs/todo.md` item 18). `tools/flash_zones.py build/app.map` shows what is beyond.
- **Use float; double only where `docs/internals.md` "Floating point" lists it** (scope: new code; 2026-11-30): the FPU is
  single precision, so a double is a libgcc call (about 3.5 KB of soft-float code, 628 call sites). Suffix literals (`1e-3f`),
  divide instead of multiplying by an inexact constant, cast every deliberate promotion (`-Wdouble-promotion` is on). Calibration
  (`cal.c`), the timebase's window, the generator's DDS, thermocouple maths, Self calibration's sums and the SCPI text stay
  double: results are compared with stock's or sit at 1e-7 of a signal. Check a conversion with the host tests, the
  `ui_preview` PNGs and `tools/regtrace.py`; count with `tools/double_sites.py`.
- **Refactors keep images identical**: run `tools/build_hashes.sh` on a `git archive HEAD` copy and on the working
  tree and `diff` the outputs. A change that must alter the code but not the hardware behaviour (a driver
  rewrite, a compiler update) passes `tools/regtrace.py old.elf new.elf` instead: equal "effective" writes
  for both scenarios. Commands: `docs/development.md`.

- **The main image's USB device is composite (`usb_comp.c`); the loaders keep `usb.c` unchanged** (scope: `usb.c`, `usb_comp.c`,
  `usb_desc.c`; owner, 2026-11-30): the vendor SCPI interface stays interface 0 with `0x81`/`0x01` of 64 bytes (Tools-Bench
  `hds25s.py` opens it), the drive is interface 1, the CDC serial port 2 and 3. The loaders' `loader_a.bin` and `loader_b.bin`
  hashes must not change (`LOADER_VERSION` stays); a fix to the clock, attach or control-endpoint code goes into both files. The packet
  memory is 512 bytes shared with CAN: `usb_desc.h` asserts the plan (496 used).
- **The USB links, USART0 and the drive's sector share one 512-byte reply buffer** (scope: `uart_scpi_reply_buf()`, `usb_comp.c`,
  `msc.c`; RAM headroom is 180 bytes): one holds it at a time (`usb_tx_busy()` covers a drive command; USART0 lines wait on it), a
  CDC reply nobody reads is dropped after 1 s. A new user of the buffer joins that rule; a new static buffer needs RAM found elsewhere.
- **The drive writes nothing and reports itself write protected** (scope: `msc.c`, `vfat.c`, `usb_files.c`; owner, 2026-11-30): every
  WRITE is DATA PROTECT, `CAL.BIN` is a read of `0x0807D000`-`0x0807FFFF`, shots are read through `shots_stream_*` and let go 200 ms
  after the last read, and the directory of a mount is a snapshot that changes only through the medium-change sequence
  (`usb_files.h`). Never serve a changed directory to a mounted host.
- **OpenOSC's command set is the only SCPI dialect** (scope: every `*_scpi.c`; owner, 2026-11-30): its names and reply forms,
  never two commands for one thing, our own names only where OpenOSC has none (decode settings, debug, self calibration,
  screenshots; `docs/scpi.md` lists them). The meter's table is registered first, as OpenOSC's DMM profile (`AUTO` is the meter's).
  A failed or unsupported query answers `NAN` with its error, as OpenOSC does; check zoyi_gui's parser (`core/framepump.cpp`,
  `core/mcpserver.cpp`) before changing a reply. Tools-Bench `hds25s.py` speaks the same set: change both together.

## Learnings

Lessons with scope and reason are in [docs/learnings.md](docs/learnings.md): read the entries whose scope covers the code you
change before changing it. Record new ones there, and delete those whose reason no longer holds.
