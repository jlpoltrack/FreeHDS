# Development

Building, testing, tools and the source layout. Rules (what may be written where, what must stay identical) are in
[AGENTS.md](../AGENTS.md).

## Build

Needs CMake 3.25+ and `arm-none-eabi-gcc` (Homebrew cask `gcc-arm-embedded`). CMake downloads ARM's CMSIS 5.9.0 Core
headers into `third_party/` (each file checked against its SHA-256). The microcontroller's registers are defined in
`src/gd32f303.h`, written from GigaDevice's GD32F30x User Manual; no GigaDevice library code is used.

    cmake -S . -B build
    cmake --build build        # build/app.bin (main image, layout V2), stage0.bin, loader_a.bin, loader_b.bin, install.bin
    cmake -S . -B build -DLOADER_VERSION=7 && cmake --build build   # a loader version other than layout.h's default (hardware tests)
    cmake -S . -B build-meter -DBOOT_MODE=MODE_METER && cmake --build build-meter   # boots into the meter

Three features are on by default and can be compiled out: `-DMETER_FREQ=OFF` (U15 command `05`, frequency on AC V),
`-DBATTERY_PB0=OFF` (PB0 as the charger input, charging bolt and offset; both checked on the scope on 2026-11-30)

Optimisation: stage 0 and both loaders are `-O3` (CMake appends its own `-O3 -DNDEBUG` after the toolchain's flags, so
the toolchain's old `-Os` never applied); the main image is `-Os` with `-O3` kept for what hardware times (`O3_FILES` in
`CMakeLists.txt`: startup, board, keys, FPGA bus, LCD, USB and USART0 interrupts, flash, CRC, handoff spin, battery's
waits, generator tables, deep read, decoders, `gfx.c`) and, through `HOT` (`src/hot.h`), scope.c's poll, measure and
readout functions. A new loop that waits on hardware by counting belongs in an `-O3` file or gets `HOT`.

Flash zones (docs/internals.md "Flash speed"): only the first 256 KB of flash is read without a delay. Since layout V2 all code and constants of the main image (from `0x0800D000`) are below `FLASH_ZERO_WAIT_END` (`0x08040000`) and the link asserts `_fast_end`; only the loader copy (`loader_blobs.c`, 32 KB, read only to rewrite a slot) and `.data`'s initial values, linked last, may run past it (owner, 2026-11-30); `ld/app.ld.in` still orders hot code and constants before the cold files (`COLD_FILES`) as headroom. A new file is hot by default; a new UI file's constants join `UI_FILES`. `tools/flash_zones.py build/app.map` shows what is beyond; the link fails if the hot part no longer fits. The app is built with `-fno-merge-constants` for this (strings stay per file: +1.0 KB, text 177,212 B after the feature items of 2026-11-30, 173,828 B after the float conversion of the screens, `docs/internals.md` "Floating point").

Sizes (release, `text`, 2026-11-30): the main image 261,292 B at `-O3` throughout; 200,580 B with `-Os`; 173,136 B with
slot B's loader as a patch (`loader_blobs.c`: 28,860 B of loader A and 1,032 B of patch, was 57,720 B). Tried and left: `-flto` (app 0.6 KB
bigger with the `-O3` files, loaders 2.6 KB bigger; the `status` pin needed work too), `-fno-jump-tables`, `-fno-schedule-insns2`,
`-fmerge-all-constants`, `-fno-tree-loop-distribute-patterns` (each under 0.4 KB). `tools/size_report.py build/app.map`
lists the top symbols and the size per object file (`--diff` between two maps); `tools/stack_depth.py build/app.elf`
the deepest direct call chain (1,392 B, was 1,320 B at `-O3`; the 2 KB reservation holds).

Our code builds with `-Wall -Wextra -Werror`. `tools/build_hashes.sh` does a clean build and prints the SHA-256 of
each image: run it on a `git archive HEAD` copy and on the working tree after a refactor, and the hashes must match.

## Tests

    cmake -S tests -B build-host && cmake --build build-host && ctest --test-dir build-host   # host tests, no ARM

The host tests are their own CMake project for the host compiler; the `tests/` row of the layout table below lists
what each covers. They must also build warning-free with GCC, as CI does on Linux:
`cmake -S tests -B <dir> -DCMAKE_C_COMPILER=/opt/homebrew/bin/gcc-16`. Some tests skip without the stock flash dump in
`out/firmware/` (`test_cal`, the trigger-delay part of `test_timebase`, the `scope_vdiv_*` ones), and the `layout` test skips without
Tools-Bench beside this repo.

CI is minimal on purpose (owner, 2026-11-30): it builds every host test with GCC on Linux and runs those not labelled
`full` (`ctest -LE full`). The `full` ones (slow, or needing the dump or Tools-Bench) run locally before a release:
`tools/release_check.sh [work_dir]` (default `build/release-check`, kept, so reruns are incremental; about 1 min from scratch) does the ARM build (warning-free), every host test with clang and GCC-16 side by side, and
`scope_boot_check.py`.

## Tools

| Tool | Does |
|---|---|
| `tools/build_hashes.sh` | Clean build, SHA-256 of each image |
| `tools/scope_boot_check.py` | Host run of `scope_init()` against stock's boot log (needs `out/firmware/swd-boot.log`); must report 0 differences |
| `tools/selfcal_check.py` | Hardware check of Self calibration over SCPI (Tools-Bench venv): deep-record means per range before and after, runs a step and prints the trims; `selftest` needs no scope |
| `tools/openosc_scpi_check.py` | Hardware check of OpenOSC's newer SCPI (Tools-Bench venv, `--ble` for the bridge): `SYST:CAP?`, `SYST:SET`, `<menu>:CONT`, `ANAL:ACT`, `SYST:CAL`, the retired names and the Mode key's tap and hold; puts back what it changes, starts no calibration |
| `tools/regtrace.py` | Emulates an image and lists or compares its peripheral and FPGA writes: `uv run --no-project --with unicorn --with pyelftools tools/regtrace.py old.elf build/app.elf`. Scenarios: boot, drivers, `scope` (scope.c's setters, polls and readouts on plain-memory FPGA registers with a running clock: writes, return values, result buffers) and `ui` (the three screens through `modes_draw` and keys: frame CRCs, FPGA and LCD writes). Use it for compiler-flag changes, where `build_hashes.sh` cannot match. `--fpga-only` compares just the FPGA writes (the whole LCD stream included) and the notes (frame CRCs): for a change that adds peripheral writes, as the DMA flush did; the emulator completes the DMA channel at the first read of a DMA register |
| `tools/flash_zones.py`, `tools/zoneprof.py` | What of `build/app.map` sits beyond the zero-wait flash (`0x08040000`), by object and section; and how many code bytes and data words regtrace's scope and ui scenarios read there (`uv run --no-project --with unicorn --with pyelftools tools/zoneprof.py old.elf new.elf`) |
| `tools/drawprof.py` | Instructions per function in each frame regtrace's `ui` scenario draws, summed per screen (`--calls f,g` also counts entries): where a draw spends its time, before it is measured on the scope |
| `tools/double_sites.py` | Soft-float double call sites per object file and function (docs/internals.md "Floating point") |
| `tools/size_report.py`, `tools/stack_depth.py` | Flash use by symbol and by object file from `build/app.map` (`--diff` two maps); the deepest direct call chain of an ELF |
| `tools/loc_report.py` | Lines of source per area (scope, meter, generator, shared parts), tests, tools and docs |
| `tools/dead_code.py` | Our functions that no image links (from the maps of a release-check build); a host test may still use one |
| `tools/check_layout.py` | The linker scripts, `tools/re/mcuflash.py` and `tools/oscupdate.py` against `layout.h`, and the link rate against `bridge/main/link_baud.h` (ctest `layout`) |
| `tools/mkinstall.py`, `mkslots.py`, `oslayout.py` | `build/install.bin`, the loader blobs the main image carries, and the layout reader they share (`layout.h`) |
| `tools/doc_cut.py` | Replaces one section of a Markdown file with another file's text |
| `tools/gen_cal_cases.py`, `gen_hpos_cases.py`, `gen_vdiv_cases.py` | Write `tests/cal_cases.h`, `tests/hpos_cases.h` and `tests/vdiv_cases.h` from the stock emulator (the second takes ten minutes, the third eight) |
| `tools/gen_key_svg.py` | Writes `docs/keys-*.svg`, the key diagrams of `user-guide.md` (standard library only; the key data is one table per screen in the script, taken from the key code). `tools/gen_key_svg.py` regenerates them, `--check` fails when a committed SVG differs (ctest `keys_svg`, label `full`); change the table with the key code, then rerun it and commit the SVGs |
| `tools/ui_fonts.py` | Writes `src/ui/fonts.c`: `tools/ui_fonts.py <folder with 6x10.bdf and 7x13B.bdf>` |
| `tools/re/` | Stock-firmware analysis, the emulator and the SWD tools (see the layout table) |

## UI previews

The host build renders mock screens to PNG (needs zlib), with a made-up FPGA layer under pixel value 0. Look at them
before committing a UI change:

    build-host/ui_preview build-host/ui-preview 2     # after the host build above; the number is the scale

## Flashing and debugging

Day to day, over USB or BLE through the loader (no probe), with Tools-Bench's venv, scope on. From this repo:

    python tools/oscupdate.py build/app.bin                  # USB, about 4 s
    python tools/oscupdate.py --ble build/app.bin            # no cable, through the BLE bridge
    tools/idf.sh bridge build                                # the BLE bridge (ESP-IDF 6.1.1)
    python tools/c3update.py bridge/build/ble_bridge.bin     # the bridge's image over BLE; --version, --stats

and from Tools-Bench `hds25s/`:

    python tools/oscm.py status|log [-f]|shot|key 5|fpga 49 [value]     # debug commands (scpi.md)
    python tools/blelog.py                                              # the log over BLE, to out/blelog/

First install, a layout change (stage 0, slot sizes) and restore need the debugprobe on the MCU's SWD pads, from this
repo's root:

    tools/re/mcuflash.py write-app build/install.bin
    tools/re/mcuflash.py restore-app out/firmware/gd32f303-flash-a.bin --force      # back to stock
    tools/re/swdlog.py                                                              # the log over SWD with the case open, to out/swdlog/

Prefer USB to SWD (AGENTS.md). The status block (`main.c` `struct status`, pinned at `0x20000004`) can be read over
SWD or with `:DEBug:STATus?` ([internals.md](internals.md#status-block)).

### Fixed facts and tricks (moved from AGENTS.md, 2026-12-01)

- **Loader-shared sources** (the loaders link them too; `CMakeLists.txt`): `startup.c`, `board.c`, `hw.c`, `keys.c`, `usb.c`,
  `scpi.c`, `flash.c`, `flash_policy.c`, `crc32.c`, `handoff.c`, `lcd.c`, `lcd_stream.c`, `fpga.c`, `line_rx.c`, `uart_baud.c`,
  `uart_rx.c`, `uart_dma.c`, `ui/gfx.c`, `ui/fonts.c`, `ui/widgets.c`, `ui/loader_screen.c`. Sections the loaders don't call are
  dropped, so a change can still leave their images byte-identical: check the hashes.
- **USB interfaces:** the vendor SCPI interface is 0 (`0x81`/`0x01`, 64 bytes; Tools-Bench `hds25s.py` opens it), the drive 1,
  the CDC port 2 and 3; packet memory is 512 bytes shared with CAN (`usb_desc.h` asserts the plan).
- **Data flash at 30 MHz** (PCLK2/4, `spi_hw.h`): the PCB traces at that rate are unchecked; `-DDATAFLASH_SCK_DIV=8` gives 15 MHz.
- **Screenshot PNGs** come from our encoder (`png_enc.c`, fixed Huffman); a slot's 10 sectors hold its worst case
  (`PNG_FILE_MAX`, 40,431 bytes): change it only with `test_png_enc` and keep that bound.
- **The loader draws only between bytes:** a frame when the state or percentage changed, at most every 150 ms, with no UART
  byte for 10 ms, no queued line and no USB reply out.
- **Keys without the owner:** `:SYSTem:KEY <name>[,<ms>]` (`oscm.py key 5`), or over SWD a key number (ms << 8 above it) to
  `0x20000040`; `keyev.c` presses it for `ms` (default 100): a hold needs 1000 or more, an arrow's repeat 400.
- **Stock's keys over SWD:** `tools/re/meterlink.py --boot-tx S --press KEY` (5 = Mode) breaks after stock stores its key scan
  (`0x0802FB7E`) and overwrites `0x200000C8` for 12 scans. Stock's screen mode: `SYST:MODE SCOP|DMM|GEN`.
- **The screen over SWD:** `tools/re/fpgashot.py` reads the composed screen back through FPGA regs `0xA0`-`0xA5` (about 6 s).
  FPGA registers take 16-bit writes only (`mwh`). The GD32F303 is read over SWD at 500 kHz (2 MHz failed mid-dump).

### Debug log

`log_printf()` (`src/log.c`) keeps lines in a 2 KiB buffer and sends them on USART0 (the internal 3-pin header, 1.5 Mbaud
8N1) only when asked with `LOG?`, because the ESP32-C3 BLE bridge on that header sleeps between commands.
`python tools/blelog.py` (Tools-Bench `hds25s/`) polls it over BLE, prints each line with the time and saves it to
`out/blelog/`. Reply format: the buffered lines (`<uptime ms> <text>\r\n`), then `LOG END <bytes> <dropped lines>\r\n`.
The log records every meter function change, every byte sent to U15 and, once a second, the raw meter frame with its
decoded value.

## Source layout

| Path | Contents |
|---|---|
| `src/` | Firmware: `gd32f303.h` (our register definitions, IRQ numbers, CMSIS setup), `hw.c` (GPIO, USART and clock-query drivers), `res.c` (every gate on the record buffer, the held screen and the data flash), `fault.c` (the fault screen), `startup.c` (vector table, reset), `board.c` (power, watchdog, tick), `png_enc.c`, `scrpng.c`, `shots.c`, `shots_scpi.c` (screenshots as PNG: `internals.md` "Screenshots"), `refs.c` (reference waveforms R1-R4 in the data flash, hardware-free), `refs_app.c` (their scope side and `:REFerence`: `internals.md` "Reference waveforms"), `fpga.c`, `lcd.c` (the frame buffer, palette, panel setup and the flush: by DMA in the main image, by the CPU in the loader or after a DMA fault), `lcd_stream.c` (the DMA transfer as a state machine over a hardware interface, hardware-free), `fastmem.c` (word-wide `memset`, main image only: newlib-nano's is a byte loop), `ui_time.c` (the first draw of each screen timed and logged), `keys.c`, `log.c` (debug log ring, hardware-free), `uart_scpi.c` (SCPI over USART0 for BLE: line ring, replies, base64 for binary ones, `LOG?`; hardware-free), `uart_link.c` (USART0 pins, transmit DMA and its interrupt), `line_rx.c` (the line ring, shared with the loader's `update.c`), `battery.c` (PC5 on ADC0 as the bootloader sets it up, averaged, mV and percent;), `meter.c` (meter chip U15 on USART1, input-path lines), `meterfmt.c` (frame decoding, range labels, hold/relative/statistics, hardware-free), `meter_scpi.c` (OpenOSC's DMM commands), `meter_ui.c` (the meter screen on the UI toolkit, and keys), `scope_ui.c` (the scope screen, keys and menus on the UI toolkit), `selfcal_ui.c` (Self calibration's prompts and results in its message box), `scope_keys.c` (F1-F4 modes, what the arrows do in each, the cursor lines and the holds, hardware-free over `scope.c`), `keyev.c` (press, hold, repeat, release and injected presses from the polled key number, key names, hardware-free), `autoset.c` (Auto Setup state machine over `scope.c`'s measurements, hardware-free), `screenfreq.c` (the period of the screen's trace in columns, hardware-free), `ilv.c` (this unit's trims, the interleave trims of the 250 MS/s mode and the zero trims of Self calibration: which are valid, hardware-free), `selfcal.c` (Self calibration's state machine and record analysis over a small ops interface, hardware-free), `selfcal_hw.c` (those ops on `scope.c`, `deepread.c` and `gen.c`: set-up and restore), `selfcal_scpi.c` (OpenOSC's `SYST:CAL:*` and our `:SYSTem:TRIM:*`), `ctrfilter.c` (which counter read to believe, hardware-free), `scope.c` (FPGA scope setup, trigger, CH2, horizontal position), `scope_meas.c` (measurement reads, the counter history, the screen readout; `scope_priv.h` its view of scope.c), `cal.c` (stock's calibration formulas from the unit's record, hardware-free), `timebase.c` (stock's 35 timebases and their acquisition window, and the horizontal position's formulas: pre/post counts, limits, stopped pan; hardware-free), `gen.c` (generator), `usb.c` (USB device, own stack: the loaders'; the main image's is `usb_comp.c` with `usb_desc.c` descriptors, `msc.c` bulk-only storage and SCSI, `vfat.c` the synthesised FAT12 volume, `usb_files.c` its files and the medium-change rule, `usb_info.c` INFO.TXT, `scpi_chan.c` the line buffers of the two SCPI links, `textwin.c` windowed text, `zoyi_scpi.c` and `wav_calc.c` OpenOSC's desktop commands; all hardware-free except `usb_comp.c`), `scpi.c` (SCPI parser, hardware-free), `oscfmt.c` (stock's scope reply formats, hardware-free), `osc_scpi.c` (stock's scope commands on `scope.c`), `deepread.c` (stock's whole-record read), `decode_scpi.c` (our deep-memory and decode commands, results for the screen), `modes.c` (the three screens and the switch between them), `gen_ui.c` (generator screen and keys), `debug_scpi.c` (`:KEY`, `:SYSTem:KEY`, `:DEBug:*` over USB: `scpi.md` "Debug commands"), `settings.c` (settings kept over power-off: collect, check, apply, lazy write; `user-guide.md` "Settings kept over power-off"), `settings_record.c` (the record's struct, version and block table with the checks, hardware-free: `test_record.c` loads through it), `busy_wait.h` (a save's wait on a running erase), `settings_log.c` (their record log over two flash pages or a ring of units, hardware-free),  `dataflash.c` (the SPI0 data flash GD25Q64E: JEDEC gate, superblock, read, page program, sector erase with status polling, the ring as a log; hardware-free over a bus struct), `dataflash_policy.c` (what may be written there: the superblock and the ring), `dflash_layout.h` (its map), `spi_hw.c` (SPI0 and PA4-PA7), `dflash_report.c` (the text of `:DEBug:DFLASH?`), `powermgr.c` (brightness, dim, auto-off, low battery: `user-guide.md` "Power and battery"), `main.c` (boot, loop, status block) |
| `src/loader/`, `layout.h`, `flash.c`, `flash_policy.c`, `crc32.c`, `handoff.c` | The resident loader (`loader.c`, its own image linked once per slot, with `update.c`: the update commands and the USART0 line receiver, hardware-free, and its screen `ui/loader_screen.c`; sharing `startup.c`, `board.c`, `hw.c`, `keys.c`, `usb.c`, `scpi.c`, `lcd.c`, `fpga.c`, `ui/gfx.c`, `ui/widgets.c`; `log_stub.c` swallows `lcd.c`'s log lines); the shared flash/RAM layout (the single source: linker scripts and tools read it); FMC page erase and program, with a range per image decided in `flash_policy.c` (`FLASH_FOR_LOADER`: main image and commit pages; `FLASH_FOR_APP`: settings pages (fallback only) and the one armed loader slot); zlib's CRC-32 (host-tested); the jump between stage 0, loader and main image |
| `src/stage0/`, `slots.c`, `loader_update.c`, `loader_mgr.c`, `loader_blobs.h` | Stage 0 (`stage0.c`: power hold, slot choice, jump; changed only with a layout change, over SWD) with `slots.c` (slot validity and the boot choice, shared and hardware-free); the main image's loader updater (`loader_update.c`: the write order, hardware-free; `loader_mgr.c`: when it runs, the `:SYSTem:LOADer:UPDate`/`SLOTs?`/`:DEBug:LOADer:CUT` commands) and the loader it carries (`loader_blobs.c`, generated by `tools/mkslots.py`) |
| `src/ui/` | UI toolkit, hardware-free (`internals.md` "UI toolkit"): `gfx.c` (drawing, clipping, palette, dirty rows), `fonts.c` (generated), `widgets.c`, `menu.c` (menu engine), `menu_scope.c` (scope settings tables), `scope_screen.c` (the scope screen from a view struct), `meter_screen.c` (the meter's), `gen_screen.c` (generator screen) |
| `src/decode/` | Serial decoders, hardware-free: `decode.c` (thresholding, results, screen columns), `uart.c`, `i2c.c`, `spi.c` |
| `tests/` | Host unit tests, their own CMake project for the host compiler: `test_scpi.c` (also covers `oscfmt.c`), `test_cal.c` (`cal.c` against `tools/re/calformulas.py`: fixed cases plus `cal_cases.h`; skipped without the flash dump in `out/firmware/`); `test_mcuflash.py` (what `tools/re/mcuflash.py write-app` accepts, no probe); `test_meter.c` (`meterfmt.c`, and `meter_scpi.c` on a fake meter); `test_timebase.c` (`timebase.c` against stock's emulated sweep, the menu's list, `cal.c`'s trigger delay per timebase with the dump, and the horizontal position against `hpos_cases.h`: emulated stock writes, generated by `tools/gen_hpos_cases.py`); `test_scope_vdiv.c` (`scope.c`'s V/div ladder, attenuator relay pulse and trigger levels against `vdiv_cases.h`, stock emulated by `tools/gen_vdiv_cases.py`: all ordered range pairs, one and two channels; needs the flash dump; one process per scenario); `test_scope_hoff.c` (`scope.c`'s horizontal position on a fake FPGA: running, time kept over timebase changes, roll, stopped pan); `test_scope_keys.c` (`scope_keys.c` on the same fake: modes, arrows, repeat steps, cycling, cursor lines, holds, probe); `test_keyev.c` (`keyev.c`: timings, a missed scan, key changes, injection, names, muted and held releases); `test_autoset.c` (`autoset.c` on `scope.c` with a fake FPGA that reports a synthetic signal, aliasing and screen readout included: ranges, survey of fast signals, timebase ladder, no signal, cancel, bounds); `test_screenfreq.c` (`screenfreq.c`: the screen's period on synthetic sines); `test_ilv.c` (`ilv.c`'s limits, and the settings record's 112 bytes through `settings_log.c`, an old 48-byte record included), `test_selfcal.c` (`selfcal.c` on a model of the unit: zero and image steps, refusals, cancels, restore, the analysis), `test_selfcal_hw.c` (the same through the real `scope.c`, `deepread.c` and `gen.c` on a fake FPGA with this unit's record from the dump: every setting back after a run, refusal and cancel), `test_selfcal_scpi.c` (`SYST:CAL` and `:SYSTem:TRIM` through `scpi.c`), `test_scope_ilv.c` (`scope.c`'s `B3`, `B4`-`B7`, `5A`, `D0` on a fake FPGA), `test_ctrfilter.c` (`ctrfilter.c`); `test_gen_square.c` (`gen.c`'s square: stock's engine below 10 kHz, the pulse table from there up, both ways on a frequency change, on a fake FPGA); `test_scope_screen.c` (`scope.c`'s screen readout as pairs at 100 ns/div, the counter's rate and the screen frequency at 5-100 ns, the window start); `test_ui.c` (also the menus' jump rows, the progress bar and `gfx_prof`);  `test_fastmem.c` (`fastmem.c` against the host's `memset`: every alignment and length); `test_lcd_stream.c` (`lcd_stream.c` on a fake DMA channel: no tearing under the busy rule, error and hang fallbacks, first frame timed, tick wrap); `test_decode.c` (decoders on synthetic records from `synth.h`), `test_deepread.c` (on a fake FPGA, `fake_fpga.h`), `test_decode_scpi.c`; `test_settings_log.c` (`settings_log.c` on a fake flash, power cut at every step; records of any length merged block by block, a bad block, a bad core); `fake_dataflash.h` (a bit-exact GD25Q64E on the driver's bus: page wrap, bits only 1 to 0, WREN, busy time, torn programs and erases at any step, a note of every command and every stray write), `test_dataflash.c` (`dataflash.c`: the JEDEC gate, superblock creation and repair, read-only and busy chips, every sector against the policy), `test_dataflash_store.c` (the ring over the driver: page-crossing records, wrap-around and wear, erases ahead of need, the two-newest-units scan against a walk of all units, a cut at every step of every kind of save; `full`: more seeds and start states), `test_dflash_report.c` (`:DEBug:DFLASH?`'s text on the fake chip); `test_png_enc.c` and `test_png_enc.py` (`png_enc.c` writes flat, noise, worst-case, mixed and UI-like images and the UI preview's screens, zlib reads every file back: chunk CRCs, Adler-32, pixels; bounds on the size, 400 random images under the slot's limit), `test_shots.c` (`shots.c`, `scrpng.c` and `shots_scpi.c` on the fake chip and a fake read-back: a save in polled steps with the screen held, the stored PNG equal to the encoder's own, inexact pixels, a failed block, the ring of 21 slots keeping 20, a power cut at 637 points with both tear models, a reader pinning its slot, Clear, the SCPI replies; `full`); `test_refs.c` (`refs.c` on the fake chip: save, read back, clear, the spare erased ahead and never waited for, a reboot, a power cut at 129 points with both tear models, damaged sectors, a chip that won't erase); `test_scope_trig.c` (`scope.c`'s trigger coupling on a fake FPGA, `fake_scope_env.h`, against stock's emulated writes); `test_slots.c` (stage 0's slot choice: every kind of damage, every header bit), `test_loader_update.c` (`loader_update.c` with a power cut at every step, the flash ranges it may touch, the rollback boot of C9), `test_loader_mgr.c` (`loader_mgr.c`: delay, quiet, battery, the cut hook, the commands, the loader's mailbox word), `test_flash_policy.c` (every page against each image's range), `test_mkinstall.py` and `test_install_image.c` (`mkinstall.py`'s layout, read back by `slots.c`), `test_keys_svg.py` (`docs/keys-*.svg` against `gen_key_svg.py`), `test_update.c` (the loader's `update.c` on a fake flash: the DATA forms and base64 PUT windows, damaged, lost and repeated lines, the line receiver's ring, erase timing, the 30 s stall of C1), `test_usb_desc.c`, `test_vfat.c` + `test_vfat.py` (the volume read back as FAT12), `test_msc.c` (command blocks, data, residues, stalls, sense), `test_usb_files.c` (drive, files and shots end to end: medium change, recycled slot), `test_scpi_chan.c` (two links, one parser), `test_zoyi_scpi.c` (zoyi_gui's commands and blocks on a fake scope, `SYST:CAP?`); `test_menu_scpi.c` (`<menu>:CONT`, `ANAL:ACT` and our menu commands on a fake menu store); `test_uart_scpi.c` (`uart_scpi.c` on a fake UART: line ring, long and dropped lines, replies through a slowly drained TX ring, base64 of block and streamed replies, `LOG?` and interleaved lines, keys, the loader request); `ui_preview.c` renders mock screens to PNG (`build-host/ui-preview/`); `fake_mcu_flash.h` (the internal flash with power cuts and torn half-words), `test_layout.c` (static assertions of the layout relations); the bridge's `bridge/test/test_flow.c` and `test_idn.c` (ctest `bridge_flow`, `bridge_idn`: its XON/XOFF and FIFO against a model of the scope, the identities its update self-test accepts); `test_oscupdate.py`, `test_c3update.py` (the update tools offline: the loader's send windows, the lock; run with Tools-Bench's venv, skipped without it) |
| `ld/app.ld.in`, `ld/loader.ld.in`, `ld/stage0.ld.in` | Linker scripts, preprocessed with `layout.h` by CMake (no addresses of their own): the main image at `0x0800D000` (up to slot A' at `0x08064800`), the loader once per slot (`LOADER_SLOT`, 46 KB image, tag at `0x100`) and stage 0 (one page, its version tag at `+0x7F0`); all keep the top 16 bytes of RAM (mailbox) and the images with RAM assert a 2 KB stack reservation |
| `cmake/` | arm-none-eabi toolchain file |
| `third_party/` | ARM CMSIS 5.9.0 Core headers (`core_cm4.h` and the four it includes) and their licence, downloaded by CMake from ARM's repository, each file pinned by SHA-256 (git-ignored) |
| `tools/` | `oslayout.py` (reads `layout.h` for the tools), `mkinstall.py` (`build/install.bin`: stage 0, both loader slots with headers, main image, commit record), `mkslots.py` (the loader blobs the main image carries), `check_layout.py` (linker scripts, `tools/re/mcuflash.py` and `oscupdate.py` against `layout.h`, the link rate on both sides), `oscupdate.py` (the main image over USB or BLE through the loader), `c3update.py` (the bridge's image over BLE, `--version`, `--stats`), `idf.sh` (ESP-IDF builds: `tools/idf.sh bridge build`), `build_hashes.sh`, `scope_boot_check.py` (host run of `scope_init()` against stock's boot log), `regtrace.py` (emulates an image and lists or compares its peripheral and FPGA writes), `gen_cal_cases.py` (writes `tests/cal_cases.h` from `tools/re/calformulas.py`), `gen_hpos_cases.py` (writes `tests/hpos_cases.h` from `tools/re/fpgaemu.py`, ten minutes), `gen_vdiv_cases.py` (writes `tests/vdiv_cases.h`, eight minutes), `ui_fonts.py` (writes `src/ui/fonts.c`), `panel_cmd_probe.py` (the web panel's queries against the scope), `viewcheck.py` (`WAV:VIEW?` against the trigger and the record, on the loopback) |
| `panel/` | The web panel (TypeScript, React, Vite; MIT, Fyfar's OpenOSC Panel with our changes): [panel.md](panel.md) |
| `bridge/` | The BLE bridge's ESP32-C3 firmware (ESP-IDF 6.1.1, MIT): `main/main.c` (NUS service, UART task, flow control, power checks), `ota.c` (its BLE update service), `diag.c` (`STATS`), `flow.h`, `fifo.h`, `link_baud.h`, `idn.h` (shared with the host tests), `partitions.csv` (two app slots; changed only over USB), `test/` (host tests). Build `tools/idf.sh bridge build`; `docs/bridge-ota.md` |
| `tools/re/` | Reverse engineering and SWD (from Tools-Bench, 2026-11-30): stock-firmware analysis `fwdis.py`, `fwfuncs.py`, `fwscan.py`, `fwscpi.py`, `fpgaxref.py`; the stock-app emulator `fpgaemu.py` (with `fpgamodel.py`, `fpgasweep.py`, `fpgacaldep.py`); `calformulas.py` (stock's calibration formulas); over SWD (OpenOCD, debugprobe): `meterlink.py` (`Ocd`, the meter-chip log and key presses), `fpglog.py` (stock's FPGA writes), `fpgashot.py` (screen read-back), `lcdtest.py`, `gentest.py` (generator), `swdlog.py` (our log ring), `spiflash.py` (+ `spi_xfer.S`: SPI flash backups), `mcuflash.py` (the only MCU flash writer); `fpgalog.py` and `meterlink.py` import Tools-Bench `hds25s.py` only for stock's SCPI |
| `docs/` | `user-guide.md`, `scpi.md`, `loader-and-updates.md`, `internals.md`, `development.md` (this file), `learnings.md` (lessons with scope and reason, read with `AGENTS.md`); `install-recovery.md` (loader design, section 6 as built), `openosc-compare.md` (OpenOSC UI and commands, the backlog), `todo.md`, `reviews/`; `re/` records of the stock firmware (`firmware-analysis.md`, `fpga-registers.md`, `bringup-notes.md`, `horizontal-position.md`); historical plans and research (layout, open firmware, own FPGA design, meter chip candidates, HDS2102S notes, wishlist, muted rows, OpenOSC issues): tag `v0.9`; `hardware/` teardown, debug access, photos, backups' hashes |
| `out/` | Git-ignored: `out/firmware/` the stock dumps and emulator logs (copies; the originals are Tools-Bench `hds25s/out/firmware/`), `out/swdlog/`, `out/screens/` |
