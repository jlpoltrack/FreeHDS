# Agent guide: Hardware-OpenScopemeter

Open-source firmware for the Owon HDS25S handheld oscilloscope (GD32F303VET6 MCU, Anlogic EG4X20 FPGA), modelled
on [OpenOSC](https://github.com/bve/OpenOSC) but independent of it. It replaces Owon's application at
`0x0800C800` with our stage 0 there, the main image right after it at `0x0800D000` and the resident loader in two slots
A' and B' below the commit page (layout V2, `src/layout.h`, `docs/loader-and-updates.md`; a unit still in the first layout V1
is moved over by the migration image, `docs/install-recovery.md` section 7); Owon's bootloader and the unit's calibration stay untouched. Users:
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
  settings pages since V2); the migration image (`MIGRATE_FROM_V1`) in addition the stage 0 page, only between
  `flash_arm_stage0` calls inside `stage0_update.c`. Writes to the SPI0 data flash are decided only in `dataflash_policy.c` (the
  superblock sector `0x700000`, the settings ring `0x701000`-`0x710FFF`, the one test sector `0x711000` of
  `:DEBug:DFLASH:ETEST` and the 21 screenshot slots `0x712000`-`0x7E3FFF` of `shots.c`; no chip or block erase exists) and the
  loaders have no SPI code at all (`tests/test_dataflash.c` walks every sector). Never stage 0
  (`0x0800C800`-`0x0800CFFF`) except in that window, never the slot that boots, never a slot from the loader. The loader must never rewrite
  itself, so a failed update always leaves it in charge; an update never touches the settings. The commit record
  and a slot header are erased first and programmed last. `tests/test_flash_policy.c` walks every page.
- **Stage 0 is rewritten once, by the migration image on the owner's command, otherwise only over SWD; loader slots are
  written only by the main image (`loader_update.c`) or SWD** (scope: `src/stage0/`, `slots.c`, `src/migrate/stage0_update.c`,
  `layout.h`'s STAGE0_*/SLOT_* values; owner, 2026-11-30). It is the one part that can't be fixed without a probe, so it
  stays tiny (1.3 KB of its 2 KB page, then the version tag at `+0x7F0`), has no USB and no flash writes, and changes only
  with a layout change. The rewrite (`docs/install-recovery.md` section 7) runs only on `:SYSTem:MIGRate:STAGE0 <blob CRC>`
  with the page a known old build, both V2 slots valid, the settings verified in the data flash, the cell at 3900 mV or more
  and a quiet moment, all checked again just before the window; erase, body, reset vector, the stack word last (low half,
  then high half), read-back, three tries, then the old page back. Any later change to stage 0 needs `mcuflash.py write-stage0`. Its slot judgement lives in `slots.c`, shared with the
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
- **`src/layout.h` is the single source of the flash layout** (scope: every address; V2 since C2, the frozen first layout is
  `src/layout_v1.h` as `V1_*`): the linker scripts (`ld/*.ld.in`, preprocessed with it) and `tools/oslayout.py` (`mkinstall.py`,
  `mkslots.py`, `mkstage0.py`) read both; Tools-Bench `oscupdate.py` and `tools/re/mcuflash.py` repeat some constants (V2 and
  `V1_*`), and `tools/check_layout.py` (ctest `layout`) fails when they differ. Change the layout there, then those two
  files, then run the checks; a layout change needs the migration (or a new `install.bin` over SWD).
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
- **A screenshot (Save key, `:DEBug:SCReen?`) is read back from the FPGA into the record buffer, and holds the screen meanwhile** (scope: `main.c`'s draw
  and command gates, `shots.c`, `scrpng.c`, `debug_scpi.c`; 2026-11-30): while `shots_busy()` or `scrpng_active()` nothing is drawn (the FPGA's picture
  must not change, no LCD frame during the read-back), no USB or USART0 command is taken, and the record buffer is the job's (3,200 bytes); the power box and
  power-off abort the save (`shots_abort`). The next slot's erase is done ahead and polled (`df_busy()`), never waited out, and the settings writes wait for it.
  The picture is a PNG written by our own encoder (`png_enc.c`, fixed Huffman, no library): the slot's 10 sectors hold its worst case (40,431 bytes of stored
  rows, asserted by `PNG_FILE_MAX`); change the encoder only with `test_png_enc` (zlib reads its files) and keep that bound.
- **The data flash runs at 30 MHz (PCLK2/4)** (scope: `spi_hw.h`; owner, 2026-11-30): the datasheet allows 80 MHz for read and 104 MHz for the
  rest; the PCB traces at 30 MHz are not checked. `-DDATAFLASH_SCK_DIV=8` is the way back to 15 MHz.
- **Never draw into the frame while `lcd_flush_busy()`** (scope: `scope_ui.c`, `meter_ui.c`, `gen_ui.c`, `power_ui.c`, anything
  that writes the frame or `gfx_*`; 2026-11-30): the DMA channel reads it for about 3.3 ms after `lcd_flush_begin()`. A draw
  starts only when it is false (else the next pass), `lcd_flush()` and `lcd_flush_wait()` wait, and the main loop calls
  `lcd_poll()`. One buffer, because RAM has no room for two. `-DLCD_DMA=OFF` is the way back to the CPU loop.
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
  command (`:DMM:CONFigure:CURRent`, `:DMM:RANGE mA|A|200mA|10A`; owner, 2026-11-29), and the screen shows it.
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
  unreliable. Screen mode on stock: `:MODe OSC|DMM|AG`.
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
  starts at `0x0800D000`, so all of it is fast (184 KB, 24 KB to spare) and the link asserts `_image_end <= FLASH_ZERO_WAIT_END`;
  the hot/cold order stays as headroom (`_hot_end`, asserted in the main image; the migration image, linked at `0x08025000`,
  asserts only its benchmark's fast kernel). A file whose code runs rarely goes in `COLD_FILES`, a UI file's constants in
  `UI_FILES`. The loaders in A' and B' run from the slow flash: `:DEBug:BENCH?` (migration image) and `oscupdate.py --rehearse`
  measure it. `tools/flash_zones.py build/app.map` shows what is beyond. Not measured on the scope yet.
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
- **OpenOSC's desktop commands (zoyi_gui's) keep OpenOSC's names and reply forms, and win where a header equals an Owon-form one**
  (scope: `zoyi_scpi.c`, registered before the rest; owner, 2026-11-30, the firmware moves to OpenOSC's set): no aliases, no
  per-interface dialects. What was beaten: `TRIG:STAT?` (`TD|WAIT|AUTO|STOP`, was `AUTo|TRIG|STOP`), `TRIG:SWE?` (`AUTO|NORM|SING`),
  `TRIG:EDGE:SOUR` (`CHAN1`; the `SINGle` form stays Owon's `CH1`), `TRIG:EDGE:LEV?` (volts, was stock's text). A failed or
  unsupported query answers `NAN` with its error, as OpenOSC does; check the app's own parser (`core/framepump.cpp`) before changing a reply.

## Learnings

Record lessons here with scope and reason; delete those whose reason no longer holds.

- **Linker `.` inside an output section counts from the section's start** (scope: `ld/*.ld.in`; 2026-11-30): `. = MAX(., 0x08040100)`
  moved the location counter 134 MB (the value is read as an offset). A section that must lie beyond an address is an
  output section of its own with the address as its start (`.slowbench MAX(., FLASH_ZERO_WAIT_END + 0x100) : {...}`).
  `objcopy -O binary` fills gaps between sections with 0, so stage 0 is converted with `--gap-fill 0xFF`.
- **`tools/oslayout.py` reads `#define`s with `[ \t]+`, never `\s+`** (scope: its regex; 2026-11-30): a bare `#define GUARD` followed
  by a line swallowed the next `#define` as its value, and `V1_STAGE0_BASE` vanished.
- **All 60 commits since stage 0 existed build the same 1,280-byte stage 0** (scope: `tools/stage0_history.sh`, `tools/stage0_old/`;
  2026-11-30), sha256 `6aa7100d4638...` with arm-none-eabi-gcc 15.3.1, equal to the owner's `build/stage0.bin`. A unit installed
  with a different compiler may differ: the migration image refuses an unknown page (`stage0=unknown`), and the page has to
  be read over SWD and added to `tools/stage0_old/`.
- **The stage 0 window's SWD cases are countable** (scope: `tests/test_stage0_update.c`; 2026-11-30): in the commit half-word
  (0xFFFF to 0x2000) 15 of the 32,768 torn patterns pass Owon's check without being the final word, and in the first erase
  step 255 of 524,288 patterns of the old stack word do (the rest are a clean refusal); every cut from the end of the
  erase to the stack word's low half is a clean refusal (the word is still erased). The documented window (about 76 ms
  typical for the real 646 half-words, 0.94 s worst) is the whole of it.

- **At 100 ns/div and faster the screen readout is 300 values, not 300 pairs** (scope: `scope_read_screen`,
  `screenfreq.c`, anything splitting the reply; 2026-11-30): `20` = 300 gives one value per column and the other
  300 reads repeat them. The display itself was right all along (a 40 MHz sine: 48 periods at 100 ns/div, 4.8 at
  10 ns), so the "twice the labelled time" came from splitting the reply into (max, min) pairs. Check a timebase
  claim on a `shot` before changing registers. The counter's periods and span are in interpolated samples there and
  flicker between two values; `scope_measure` adds the screen's own period.
- **Our generator is locked to the ADC clock, so it can't give a finer edge by folding** (scope: bandwidth and rise
  time tests on the loopback; 2026-11-30): every edge of every record had the same phase against the sample grid
  (lock 0.99-1.00). A rise time needs an unrelated source or a model fit (`bwcheck.py edges`). The generator's
  fastest edge is `gen_uart`'s hard step (square: 1800-entry, about 126 ns; pulse: 2.5 DAC clocks). Its sine is
  flat within 0.5 dB to 10 MHz and has spurs worse than -37 dB above 25 MHz (DDS table at 3-6 points a cycle):
  `GEN_FREQ_MAX_HZ` stays 10 MHz; results in Tools-Bench `hds25s/results/bandwidth.md`.
- **A frequency from one timebase can be an alias** (scope: `autoset.c`; 2026-11-30): 1 ms/div (500 kS/s) read
  40 MHz as 416 Hz and every check at that rate agreed. Auto Setup surveys at 100 ns and 2 us/div first, where a
  period shows twice on the screen.

- **The 250 MS/s interleave image is the gain difference stock leaves, and `5A` trims it** (scope: `ilv.c`, `scope.c`
  `fe_trim`, `fe_interleave`; 2026-11-30): stock corrects the second ADC half once per unit (`B3` one record pair,
  position only, whole counts; `5A` one record word; `D0` the factory menu's "clock phase"), not per range, and leaves 1.2-1.5 %
  of gain on 10-500 mV (image -42..-44 dB). `ilv_cal` adds per-range `db3` and `d5a` on top (0.14 % a step, linear), zero =
  stock's registers (`scope_boot_check.py` 0 differences); this unit's `d5a` brought the image to -62..-70 dB
  (Tools-Bench `results/interleave.md`, `ilvcheck.py`). The loopback's generator is locked to the ADC clock and its DAC
  image at 125 MHz - f looks exactly like a gain error, so gain is judged at 0.2 MHz, never by the 10 MHz line alone.
- **A record's odd samples are not always the same converter** (scope: any analysis of the 250 MS/s deep record;
  2026-11-30): the record starts at the trigger sample, which is either half's; the same signal gave +1.45 % and -1.45 %
  gain difference in different records. Never average odd-minus-even over records without aligning them
  (`ilvcheck.py` drops the first sample of those on the other converter). Register trims need no parity. A software
  correction of the record (offset and gain of one half) was built and dropped: a quarter-count offset rounds away on 8-bit
  samples, and it needed a per-record guess of the parity (`docs/internals.md`, "Not done").
- **Self calibration measures the image as |I|^2/|T|^2 of a tone that is one period of the record** (scope: `selfcal.c`;
  2026-11-30, built on a model, not yet on the scope): 31.25 kHz at 250 MS/s is 1/8000 of the rate, so the 8000-sample deep
  record holds one period and the tone, the image bin, the mean and the offset line are exactly orthogonal; the ratio does not
  depend on which half starts the record, and a low tone keeps the generator's DAC image (the same bin, 0.025 % of the tone)
  below one `5A` step. Its zero trims live in the four bytes per range that `struct ilv_trim` had reserved, so the settings
  record kept its 112 bytes and its `VERSION`; an older record reads zero trims (`tests/test_ilv.c`).
- **A deep read restarts the acquisition, so the next record is not fresh** (scope: `selfcal.c`, any code that reads records
  back to back; hardware test 2026-11-30): a second read right after the first, or after a range or DAC change, returned a
  half-refilled record (12 counts peak-peak on a quiet 10 mV input). Self calibration waits 0.4 s (10 ms/div) between records
  and judges each alone. Gen Out is not 0 V when off (-8.7 counts at 10 mV/div into CH1): a zero step must have it
  unconnected, a terminator or a probe tip on its ground clip.
- **Frequency counter reads are filtered by agreement** (scope: `scope_measure`, `ctrfilter.c`; 2026-11-30): the (periods,
  span) pair was far off in 12 of 30 reads at 30 MHz and 500 ns/div, so the largest group of reads within 3 % wins (3-5 reads of
  the last second at the same settings). It can't fix a pair that is wrong in most reads; test with `freqrep.py`.
- **A settings read must not need the record's exact length** (scope: `settings.c`, `settings_log.c`; owner, 2026-11-30):
  `slog_read` wanted the exact size, so a build that knew 112 bytes dropped a 120-byte record (the stored interleave
  trims with it) after a flash of another branch. Now `slog_read_any` + `slog_merge` take what the record holds (48, 112,
  120, or longer from a newer build), block by block. `ilv` (record 48 to 112) and `tc` (112 to 120) are blocks; a branch
  that adds length adds a block, one that uses reserved bytes adds none (self-calibration's unit tag in `ilv`). `SLOG_MAX`
  is 128: a record past it needs the log's format widened first.
- **An open thermocouple can't be detected, and U15 converts twice a second** (scope: `tcmeter.c`; owner's demo, 2026-11-30):
  an open input reads about 0.1 mV (a temperature near the junction's), OL is over range, and the 30 frames a second
  repeat each conversion; so the normal view averages two conversions once a second and never says "open".
- **Thermocouple mode sends U15 nothing new** (scope: `meter.c` `METER_TEMP`, `tcmeter.c`; owner, 2026-11-30): it is DC mV
  (stock's one 200 mV range, no range key) with the frames turned into degC in the MCU; keep it that way (the U15 rule
  above) and refuse range requests there. The MCU sensor is ADC0 channel 16, the third inserted rank after ch15 and ch13
  (`battery.c`): keep IDATA0 the battery's.
- **Don't lower `SF_MIN_COLS_PAIRS` below 8** (scope: `screenfreq.h`; 2026-11-30): a crossing count under about 4
  columns aliases (a 40 MHz sine at 200 ns/div, 3.1 columns, reads 4-5 columns), and the screen's period overrides the
  counter when they differ, so the wrong value would win. 30 MHz at 200 ns/div (4.2 columns) stays with the counter.

- **CMake adds `-O3` after the toolchain's flags, so a "release `-Os`" in the toolchain file never applied** (scope:
  `cmake/arm-none-eabi.cmake`, `CMakeLists.txt`; 2026-11-30): stage 0 and the loaders still build at `-O3` (their hashes
  are the installed binaries), the main image at `-Os` since the trimming pass (261,292 to 173,136 B with the loader
  patch). Files and functions timed by hardware stay `-O3` (`O3_FILES`, `HOT`): see `docs/development.md` "Build". Check an
  optimisation change with `tools/regtrace.py old.elf new.elf` (scope and ui scenarios), `tools/stack_depth.py` and the
  logged `ui: draw` / `status.loops` on the scope.
- **The main image holds slot B's loader only as a patch on slot A's** (scope: `loader_blobs.c`, `loader_update.c`,
  `tools/mkslots.py`): the links differ in about 400 address bytes. Keep `mkslots.py`'s check that the patch rebuilds B;
  `tests/test_loader_update.c` and `test_loader_mgr.c` compare the written slot with B's image byte for byte.
- **Host tests must build warning-free with GCC as well as Apple clang** (scope: `tests/`): CI builds them with
  GCC on Linux, which flags sign comparisons and possible `snprintf` truncation that clang accepts (first CI run,
  2026-11-30). Check before pushing: `cmake -S tests -B <dir> -DCMAKE_C_COMPILER=/opt/homebrew/bin/gcc-16`, build.
- **CI stays minimal; the full checks run locally before a release** (owner, 2026-11-30): CI only builds the host
  tests and runs those not labelled `full`. Label a new test `full` (in `tests/CMakeLists.txt`) when it is slow or
  needs the dump or Tools-Bench, and run `tools/release_check.sh` before tagging a release.

- **newlib-nano's `memset` and `memcpy` are byte loops** (scope: the main image; 2026-11-30): 4 instructions a byte made `gfx_clear` and
  the grid fill about 4 ms of the 6.6 ms first redraw (and why `-O3` on the widgets changed nothing). `fastmem.c` overrides
  `memset` (main image only; built with `-ffreestanding -fno-tree-loop-distribute-patterns`, or GCC turns the loops back into
  a call to itself). `memcpy` is still the byte loop. Find such costs with `tools/drawprof.py` before guessing.
- **Loader-shared UI code changes only under `GFX_FAST`/`LCD_DMA` ifdefs, or the loaders need a `LOADER_VERSION` bump** (scope:
  `ui/gfx.c`, `lcd.c`, `fonts.c`, `widgets.c`; 2026-11-30): the loaders compile these files, and any change in their bytes is a
  loader change. The speedups of 2026-11-30 are ifdef'd (main image and host tests define them), and the loader hashes were
  checked equal before and after.
- **RAM is tight: check `arm-none-eabi-size` before adding buffers** (scope: all statics). The frame takes
  38.4 KB and the deep read's 8000-byte record most of the rest. Worst stack case by call graph: 1,060 B in main
  (a decode query) plus 352 B for SysTick and one peripheral IRQ (equal priorities, `IRQ_PRIO`: they no longer
  nest; 608 B if they did), so `ld/app.ld` asserts 2 KB stays free (2026-11-30; since C1 the settings paths through the data flash,
  the boot copy and a save, are about 1.1 KB by the frame list (`tools/stack_depth.py` does not follow function pointers),
  still below 2 KB with the 352 B of interrupts; keep them in frames of their own and read records in pieces). The `ram-savings` work (2026-11-30) took static RAM from 61,576
  to 55,496 B, about 7.8 KB above the reservation, with no change on screen or over SCPI: the record buffer
  also holds every long USB reply (screen header and data included), the meter's trend and the second decode
  channel's bits (ownership in `deepread.h`); screens keep a hash of the last drawn view, not a copy; SCPI
  tables are `static const`; lines parse in place in `usb.c`'s `rx_buf`. Left, each with a visible cost: log
  ring 2 to 1 KB (the key layer and Auto Setup took 116 B: 55,612 B, about 7.7 KB above the reservation), `DECODE_MAX` below 200, the write trace (1 KB) out of normal builds, one view shared by the
  three screens (~0.4 KB, needs every cross-mode caller checked), drawing in bands instead of the 38.4 KB frame.

- **SCPI over USART0 cost 1,792 B of static RAM** (scope: `uart_scpi.c`, 2026-11-30): the line ring 1,028 B (as the
  loader's), a 512-byte reply buffer (USB's size, so the same replies fit in place) and a 256-byte TX ring; headroom
  above the stack reservation is about 5.9 KB. The ring and the shared `line_rx.c` came from the loader without
  changing its binary (checked: `loader_a.bin` hash identical), so no `LOADER_VERSION` bump. A screenshot over BLE
  (a PNG since 2026-11-30, 2-10 KB) takes under a second and holds USB and screen redraws off meanwhile.
- **Horizontal position: stock's float steps decide the last count** (scope: `timebase.c` `timebase_trigger`,
  `timebase_pan`; 2026-11-30): `f0` is the nominal samples per column (rate x time per column: 2.5 at 500 ns with two
  channels, where `1E` is 3), `f4` its f32 inverse; products go through `volatile` floats so the Cortex-M4's fused
  multiply-add cannot change them; the stopped window start is computed in double and rounded to f32 once (all
  f32 gave 998 where stock gives 999). `tests/hpos_cases.h` is emulated stock, not the scope: regenerate it with
  `tools/gen_hpos_cases.py` only after changing its case lists. 4K isn't modelled (stock halves the rate there).
- **A tap acts on press; a hold or a repeat is a later event from `keyev.c`, and the hold takes back what its tap did**
  (scope: `keyev.c`, `main.c` `key_event`, `scope_keys.c` `sk_hold`, `scope_ui.c` `scope_ui_hold`; owner's OpenOSC key
  scheme, 2026-11-30). `keys.c` reports the key down at every 20 ms scan (so release is seen; it only looked as if it
  could not because `main.c` never used it), and the owner wanted no delay on taps. Hold is 1 s (OpenOSC's), arrows
  repeat after 0.4 s every 80 ms and have no hold. F1 (channel), F2 (channel), F3 (sweep), F4 (cursor line) and Play
  (Run/Stop) change something on their tap, so the hold restores it first. A release needs 30 ms of the key not being
  seen (a missed scan is not one); a press that only woke the dimmed screen is cancelled for hold and repeat. The old
  "same arrow within 0.4 s doubles the step" is replaced by the repeat count (`sk_step`). Untested on the scope (host
  tests only): check with `:SYSTem:KEY F1,1200`, `RIGHT,1000` and the real keys.
- **Auto Setup measures, so it waits and is bounded** (scope: `autoset.c`; owner, 2026-11-30): a round is a change,
  then the window's time twice over (0.3-2.5 s) before max, min and frequency are read, at most 8 rounds and 15 s;
  it never touches positions, coupling, edge or CH2 on/off, makes at most one attenuator change per channel and round
  and restores V/div, timebase and sweep when cancelled or without a signal. Its tests use a model of the measurement
  registers (periods and span from the timebase's window), which is only as good as that model: the FPGA's own
  counts at slow or fast timebases and in roll mode (100 ms/div and slower) are not checked on the scope.
- **The power key's hold ends in the dark, the other shutdowns lit** (scope: `main.c` `power_off`, `powermgr_blank`; owner, 2026-11-30,
  OpenOSC #245): backlight reg `0xAD` = 0 (stock's own value when its backlight timer runs out) once the hold box is full, then the
  settings write; auto off and the battery cut-out keep their "Powering off" / "Battery low" box as a warning. No shutdown is refused
  after that point, so nothing relights. Duty 0 being fully dark is from stock's code, not yet seen on the scope.
- **One progress bar in the firmware** (scope: `ui_progress_bar`, `ui_progress_box` in `src/ui/widgets.c`; owner,
  2026-11-30): the power-off box, Auto Setup and the loader's update box use it, so every progress indication,
  including any new one, must too, with the same look.
- **A new settings field may take spare bytes without a `VERSION` bump** only if older records read it as its
  default (scope: `struct settings`; the horizontal position took the last four, 0 = centre, as `trig_ac` did):
  the layout is byte-identical, so the rule above (a changed layout gives the defaults) is not touched.
- **`usb_clock_init()` leaves USBDPSC bit 2 (RCU_CFG0 bit 31) alone** (scope: `usb.c`), as GD's driver did and
  the library swap kept. Were the bootloader ever to set it, USBD would not get 48 MHz; it hasn't so far.
- **Keep `scpi.c` free of `strtod`/`strtol`/`printf`** (scope: `scpi.c`): newlib's `strtod` pulled in its stdio
  syscall stubs and their link warnings (2026-11-29). It parses and formats numbers itself; the host test checks
  both against the host's libc.
- **The trigger level is kept in microvolts, as stock keeps it** (scope: `scope.c`, `cal_trig*`, `oscfmt_level`,
  `scope_set_trigger_uv`; 2026-11-30): a count is 0.4 mV at 10 mV/div, so whole mV lost counts (3 mV asked at 10 mV/div
  is 7 counts and 2.80 mV, which 20 mV/div turns into 3 counts). Stock's level text has three significant digits
  (`0.00mV`, `2.80mV`, `20.0mV`, `480mV`, `1.40V`, `12.0V`), emulated; tests: `test_scpi.c`, `test_scope_vdiv.c levels`.
  Negative levels reply garbage in stock below 1 V (`4295V` for -5 mV): not copied.
- **The saved trigger level is a count, not mV** (scope: `settings_level.c`, `struct settings` `trig_mv`; 2026-11-30): the
  int16 of mV at the tip overflowed past 10 V and made the whole record invalid at the next boot. It now holds
  `0x4000 + 128 + counts` of the source's V/div (exact, whatever the probe); older records (|mV| <= 10000, below
  0x4000) still load. `tests/test_settings_level.c` round-trips every probe and range.
- **Keep float steps in `cal.c` as written, and build its host test with `-ffp-contract=off`** (scope: `cal.c`,
  `tests/CMakeLists.txt`, `scope_boot_check.py`): the values must be bit-exact with stock's single-precision
  steps, and a fused multiply-add (clang on arm64 contracts by default) changes the last bit (2026-11-29).
- **The FPGA colours its layer from the palette registers** (scope: `gfx_palette`, `lcd_palette`): the scope
  screen's screenshots showed the CH1 trace in `C2` and the grid in `C7` and `CD`, exact stock values. Keep those,
  and `C3` (likely the CH2 trace), at stock's values; `test_ui` checks them (2026-11-29). Palette and reasons:
  `docs/internals.md` "UI toolkit". Other registers may colour FPGA features not used yet (reference waveforms, XY).
- **`lcd_init()` sends the panel driver's setup at every boot** (scope: `lcd.c`, reg `0xFC`): stock's app sends
  48 register writes to the LCD panel's driver before its first frame (`080410A0`), the bootloader none, so a
  power-up into our images left the panel on its defaults. Seen then: lower contrast and a faint ghost of image
  2's digits that the FPGA read-back didn't show (owner, 2026-11-29; whether the setup cures both is to be
  confirmed by eye). A flash by probe resets only the core, so the panel keeps its earlier setup: power-cycle
  before judging the picture. Details: `docs/re/bringup-notes.md` section 6.
- **Copy stock's per-pass FPGA writes, and test after a power cycle** (scope: `scope_poll`, anything stock's
  loop rewrites; `out/firmware/emu-idle.log`). FPGA registers survive `mcuflash.py`'s core reset, so
  values stock left behind hide missing writes: without D6-D9 a sine read 3-7x its frequency only after a power
  cycle (2026-11-29). ADC0 setup hid the same way.
- **Screen read-back: after `A0` = 1, wait for `A4` to drop before waiting for it to rise** (scope:
  `debug_scpi.c` `shot_read`). Polled at once, `A4` still showed the last load, and five of 40 blocks came back
  as the previous block's pixels; SWD (`fpgashot.py`) is too slow to see this. Also send no LCD frame during a
  shot (2026-11-30).
- **Check screen geometry and stock's read sequences against read-back data, not the code's intent** (scope:
  `scope_screen.h` centre and cursor columns, `deepread.c`, `scope_window`). On 2026-11-30 the screen centre was
  1 px off the FPGA's grid, the deep read's per-block discards dropped samples, and the window start missed
  by 7 columns; Tools-Bench `deepcheck.py` and screenshots over USB settled each in minutes. Menu ops also
  got id 0 for submenu rows, which `op_enabled` refused: give the toolkit's own checks the fake's real rules.
- **A read while running is another acquisition than the drawn one** (scope: `deepread.c`, `decode_scpi.c`, anything
  that matches a record to the screen): every read or stop restarts it, so a signal with several trigger edges lands
  on another edge than the display shows. Check alignment stopped, or with one trigger edge per repeat
  (`docs/internals.md` "Deep read and decode alignment", 2026-11-30).
- **Stock's measurement replies are its screen text converted back** (scope: `oscfmt_measure`): hence 4
  significant digits, a leading space on frequency and times, and times in picoseconds only in stock's us
  display range (0802E608 multiplies the shown number by 1e3/1e6/1e9 for ms/us/ns). Ours are picoseconds
  throughout, which is what Tools-Bench `hds25s.py` assumes (2026-11-29).

- **A settings ring numbers its records past every header it holds, torn ones included** (scope: `settings_log.c` rings,
  C1; found by the double-cut import test, 2026-11-30): the scan reads only the two units whose first record has the
  highest sequence, so a new record that ties with a torn one's number (the torn header survives a cut) can fall out
  of them and the unit boots with older settings. `tests/test_settings_log.c` `ring_torn_numbers` and the second cut in
  `test_settings_import.c full` hold it.
- **The data flash is probed by JEDEC `C8 40 17` and written only after a read-back of the superblock** (scope:
  `dataflash.c`): another ID, an empty bus, a region that is not blank or not ours, or a program that does not read
  back (block protect) leaves the internal pages in use and writes nothing; `:DEBug:DFLASH?` shows the state, the
  status registers, the write times and the CRC-32 of the newest record in the ring and in the frozen internal copy.
  No SPI timing is measured on the scope yet (`docs/todo.md`, C1 checks).
- **zoyi_gui decodes the screenshot with `QImage::fromData(data, "BMP")`, which rejects a PNG** (scope: `DISP:DATA?`; 2026-11-30,
  checked with PyQt 5.15: a PNG with a BMP hint gives a null image): the app needs a BMP, so `DISP:DATA?` is not built on `:DEBug:SCReen?`'s
  PNG. A 4-bit top-down BMP of the screen (38,518 bytes, rows streamed in blocks of 6) would do it.
- **`fsck_msdos -n` and `diskutil mount readOnly` on a raw image check a synthesised FAT** (scope: `vfat.c`; 2026-11-30): `hdiutil attach
  -imagekey diskimage-class=CRawDiskImage -nomount` on `build-host/vfat-out/full.img`, then those two; the scope is not needed.
