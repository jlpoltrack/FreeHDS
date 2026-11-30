# Agent guide: Hardware-OpenScopemeter

Open-source firmware for the Owon HDS25S handheld oscilloscope (GD32F303VET6 MCU, Anlogic EG4X20 FPGA), modelled
on [OpenOSC](https://github.com/bve/OpenOSC) but independent of it. It replaces Owon's application at
`0x0800C800`; Owon's bootloader and the unit's calibration stay untouched. The plan, hardware notes, stock
firmware analysis and the SWD tools live in Tools-Bench (`hds25s/docs/plan-open-firmware.md`,
`hds25s/docs/hardware/`, `hds25s/tools/`), not here.

## Layout

| Path | Contents |
|---|---|
| `src/` | Firmware: `gd32f303.h` (our register definitions, IRQ numbers, CMSIS setup), `hw.c` (GPIO, USART and clock-query drivers), `startup.c` (vector table, reset), `board.c` (power, watchdog, tick), `fpga.c`, `lcd.c`, `keys.c`, `log.c` (debug log on USART0), `battery.c` (PC5 on ADC0 as the bootloader sets it up, averaged, mV and percent), `meter.c` (meter chip U15 on USART1, input-path lines), `meterfmt.c` (frame decoding, range labels, hold/relative/statistics, hardware-free), `meter_scpi.c` (stock's `:DMM` commands), `meter_ui.c` (image 2's screen on the UI toolkit, and keys), `scope_ui.c` (image 3's screen, keys and menus on the UI toolkit), `scope.c` (FPGA scope setup, trigger, CH2, measurement reads), `cal.c` (stock's calibration formulas from the unit's record, hardware-free), `timebase.c` (stock's 35 timebases and their acquisition window, hardware-free), `gen.c` (generator), `usb.c` (USB device, own stack), `scpi.c` (SCPI parser, hardware-free), `oscfmt.c` (stock's scope reply formats, hardware-free), `osc_scpi.c` (stock's scope commands on `scope.c`), `deepread.c` (stock's whole-record read), `decode_scpi.c` (our deep-memory and decode commands, results for the screen), `modes.c` (the three screens and the switch between them), `gen_ui.c` (generator screen and keys), `main.c` (boot, loop, status block) |
| `src/ui/` | UI toolkit, hardware-free (README "UI toolkit"): `gfx.c` (drawing, clipping, palette, dirty rows), `fonts.c` (generated), `widgets.c`, `menu.c` (menu engine), `menu_scope.c` (scope settings tables), `scope_screen.c` (image 3's screen from a view struct), `meter_screen.c` (image 2's), `gen_screen.c` (generator screen) |
| `src/decode/` | Serial decoders, hardware-free: `decode.c` (thresholding, results, screen columns), `uart.c`, `i2c.c`, `spi.c` |
| `tests/` | Host unit tests, their own CMake project for the host compiler: `test_scpi.c` (also covers `oscfmt.c`), `test_cal.c` (`cal.c` against Tools-Bench `calformulas.py`: fixed cases plus `cal_cases.h`; skipped without the flash dump); `test_meter.c` (`meterfmt.c`, and `meter_scpi.c` on a fake meter); `test_timebase.c` (`timebase.c` against stock's emulated sweep, the menu's list, and `cal.c`'s trigger delay per timebase with the dump); `test_ui.c`; `test_decode.c` (decoders on synthetic records from `synth.h`), `test_deepread.c` (on a fake FPGA, `fake_fpga.h`), `test_decode_scpi.c`; `ui_preview.c` renders mock screens to PNG (`build-host/ui-preview/`) |
| `ld/app.ld` | Links the application at `0x0800C800`, at most `0x70800` bytes |
| `cmake/` | arm-none-eabi toolchain file |
| `third_party/` | ARM CMSIS 5.9.0 Core headers (`core_cm4.h` and the four it includes) and their licence, downloaded by CMake from ARM's repository, each file pinned by SHA-256 (git-ignored) |
| `tools/` | `build_hashes.sh`, `scope_boot_check.py` (host run of `scope_init()` against stock's boot log), `regtrace.py` (emulates an image and lists or compares its peripheral and FPGA writes), `gen_cal_cases.py` (writes `tests/cal_cases.h` from Tools-Bench `calformulas.py`), `ui_fonts.py` (writes `src/ui/fonts.c`) |
| `docs/` | Docs |

## Build and test

    cmake -S . -B build && cmake --build build      # needs arm-none-eabi-gcc (Homebrew cask gcc-arm-embedded)
    tools/build_hashes.sh                          # clean build, sha256 of each image
    tools/scope_boot_check.py                      # scope_init() vs stock's boot (needs Tools-Bench out/firmware)
    cmake -S tests -B build-host && cmake --build build-host && ctest --test-dir build-host   # host tests, no ARM
    uv run --no-project --with unicorn --with pyelftools tools/regtrace.py old.elf build/app.elf   # same writes?
    # Flash and restore from Tools-Bench/hds25s (debugprobe on the MCU's SWD pads, scope on):
    python tools/mcuflash.py write-app ../../Hardware-OpenScopemeter/build/app.bin
    python tools/mcuflash.py restore-app out/firmware/gd32f303-flash-a.bin --force   # back to stock
    python tools/swdlog.py                         # the same over SWD with the case open (no BLE), to out/swdlog/
    python tools/blelog.py                         # our image's log_printf() lines over BLE, to out/blelog/

## Rules

- **Never write `0x08000000`-`0x0800C7FF` (Owon's bootloader) or `0x0807D000`-`0x0807FFFF` (upgrade flag and
  this unit's identity and calibration, the only copy)** (scope: linker script, any flash-write code). The image
  must fit `0x0800C800`-`0x0807CFFF`. Reason: no Owon firmware file exists to recover from (owner, 2026-11-29).
- **Set the power hold (PA1) first and feed the watchdog from the start** (scope: startup and every blocking
  loop). The bootloader starts FWDGT (about 19 s) before jumping to us, and the board switches off when PA1 drops,
  even on USB power (Tools-Bench `hds25s/docs/hardware/README.md`, 2026-11-29).
- **Flash only with Tools-Bench `hds25s/tools/mcuflash.py`** (scope: development): it refuses other ranges, keeps
  PA1 high and resets only the core. Halting the stock firmware and erasing under it once switched the scope off.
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
- **Our code builds warning-free** (`-Wall -Wextra -Werror`); the CMSIS headers are included as system headers.
- **USART0 sends only replies, never unsolicited output** (scope: `log.c`, anything else on PA9): the BLE
  bridge light-sleeps between commands and drops bytes that arrive then; it stays awake only from a write until
  its reply has been quiet 30 ms (Tools-Bench `hds25s/firmware/ble_bridge/main/main.c`). Init USART0 early:
  the bridge deep-sleeps after 1 s of PA9 low.
- **Never select a current input path unasked** (scope: `meter.c` patterns `PAT_A`/`PAT_MA`, `main.c`): boot and
  every default stay in volts; current needs `meter_select(f, true)` from a deliberate key or an explicit SCPI
  command (`:DMM:CONFigure:CURRent`, `:DMM:RANGE mA|A|200mA|10A`; owner, 2026-11-29), and the screen shows it.
  Reason: the current path puts a shunt across the leads, so a voltage source on them would be shorted (owner's
  image 2 brief, 2026-11-29).
- **Pins of the meter selector follow the stock wrappers' polarity, not their argument** (scope: `meter.c`
  patterns). Stock's set/clear wrappers for PB5, PB6, PB7 and PD6 drive the pin *low* on argument 1; PB8 and PD3
  drive it high (`08014314`, `08014354`). The levels in `meter.c` match the pins measured on stock.
- **Test keys without the owner through `status.inject_key`** (scope: `main.c`, images from image 2 on): write a
  key number 1-18 to `0x20000040` over SWD (`mww 0x20000040 3`); main presses it once and clears it. Keep the
  field at status + `0x3C` (status is pinned at `0x20000004`); the owner asked for unattended key tests.
- **Start U15 as stock's boot does, never with `0xCC`** (scope: `meter.c`): reg `0xAA` = 1, 500 ms, `0xEE`
  (`08019C08`). `0xCC` comes from stock's DMM-calibration path; sent by the first image 2, it left U15 sending
  odd frames (range 0, `EE` in the count) under stock too, until the scope was powered off (2026-11-29).
- **`status` is pinned by `ld/app.ld`** (scope: linker script, `main.c`): `.bss` comes first in RAM, `status`
  4 bytes in, and an `ASSERT` fails the link if it moves. Until image 3 it sat at `0x20000004` only because
  `.data` held 4 bytes; image 3's first initialised statics moved it to `0x2000001C` (2026-11-29).
- **`scope_init()` writes what stock's boot writes, in its order** (scope: `scope.c`): run
  `tools/scope_boot_check.py` after any change; it must report 0 differences against `swd-boot.log`. Leaving
  out the generator table/DACs, LCD writes and `0xAA` is deliberate (the script's `SKIP`).
- **CH1 and CH2 V/div steps stay within 500 mV-10 V** (scope: `scope.c`; CH2 only boots at 100 mV, its saved setting): lower ranges clear the attenuator bit
  (`0x2A`), which stock pairs with the `0xAE`/`0x7F` pulse, *likely* latching-relay drive. Image 3 never
  pulses them (owner's image 3 brief, 2026-11-29); lift this only once their meaning is checked.
- **Refactors keep images identical**: run `tools/build_hashes.sh` on a `git archive HEAD` copy and on the working
  tree and `diff` the outputs. A change that must alter the code but not the hardware behaviour (a driver
  rewrite, a compiler update) passes `tools/regtrace.py old.elf new.elf` instead: equal "effective" writes
  for both scenarios (one image since the merge of images 2 and 3).

## Learnings

Record lessons here with scope and reason; delete those whose reason no longer holds.

- **RAM is nearly full: check `arm-none-eabi-size` before adding buffers** (scope: image 3 statics). The frame
  takes 38.4 KB; the deep read's 8000-byte record, 2 KB of thresholded bits and 1.2 KB of frames brought .bss
  + .data to 59.6 KB of 64 KB, leaving about 4.4 KB of stack (deepest path, a decode query, about 1.7 KB by
  `-fstack-usage`; 2026-11-29). Hence one record buffer, reused for long text replies.

- **`usb_clock_init()` leaves USBDPSC bit 2 (RCU_CFG0 bit 31) alone** (scope: `usb.c`), as GD's driver did and
  the library swap kept. Were the bootloader ever to set it, USBD would not get 48 MHz; it hasn't so far.
- **Keep `scpi.c` free of `strtod`/`strtol`/`printf`** (scope: `scpi.c`): newlib's `strtod` pulled in its stdio
  syscall stubs and their link warnings (2026-11-29). It parses and formats numbers itself; the host test checks
  both against the host's libc.
- **Keep float steps in `cal.c` as written, and build its host test with `-ffp-contract=off`** (scope: `cal.c`,
  `tests/CMakeLists.txt`, `scope_boot_check.py`): the values must be bit-exact with stock's single-precision
  steps, and a fused multiply-add (clang on arm64 contracts by default) changes the last bit (2026-11-29).
- **The FPGA colours its layer from the palette registers** (scope: `gfx_palette`, `lcd_palette`): image 3's
  screenshots showed the CH1 trace in `C2` (`FF20`) and the grid in `C7` and `CD`, exact stock values. Keep
  those, and `C3` (stock's CH2 colour, likely the CH2 trace), at stock's values; `test_ui` checks them
  (2026-11-29). Other registers may colour FPGA features not used yet (reference waveforms, XY).
- **`lcd_init()` sends the panel driver's setup at every boot** (scope: `lcd.c`, reg `0xFC`): stock's app sends
  48 register writes to the LCD panel's driver before its first frame (`080410A0`), the bootloader none, so a
  power-up into our images left the panel on its defaults. Seen then: lower contrast and a faint ghost of image
  2's digits that the FPGA read-back didn't show (owner, 2026-11-29; whether the setup cures both is to be
  confirmed by eye). A flash by probe resets only the core, so the panel keeps its earlier setup: power-cycle
  before judging the picture. Details: Tools-Bench `hds25s/docs/bringup-notes.md` section 6.
- **Copy stock's per-pass FPGA writes, and test after a power cycle** (scope: `scope_poll`, anything stock's
  loop rewrites; Tools-Bench `out/firmware/emu-idle.log`). FPGA registers survive `mcuflash.py`'s core reset, so
  values stock left behind hide missing writes: without D6-D9 a sine read 3-7x its frequency only after a power
  cycle (2026-11-29). ADC0 setup hid the same way.
- **Stock's measurement replies are its screen text converted back** (scope: `oscfmt_measure`): hence 4
  significant digits, a leading space on frequency and times, and times in picoseconds only in stock's us
  display range (0802E608 multiplies the shown number by 1e3/1e6/1e9 for ms/us/ns). Ours are picoseconds
  throughout, which is what Tools-Bench `hds25s.py` assumes (2026-11-29).
