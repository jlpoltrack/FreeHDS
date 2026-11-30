# Plan: open-source firmware for the HDS25S

Status: **historical.** Draft 2 of 2026-11-29, before the first code. What was built, and how, is in
[`user-guide.md`](user-guide.md), [`internals.md`](internals.md) and [`loader-and-updates.md`](loader-and-updates.md);
open items are in [`todo.md`](todo.md). Statements the build overtook are corrected below and marked *(superseded)*.
Goal set by the owner: an open replacement firmware for the Owon HDS25S, modelled on
[OpenOSC](https://github.com/bve/OpenOSC) (GPL-3.0, firmware for the ZOYI ZT703S/ZT706S). Evidence:
[`hardware/README.md`](hardware/README.md) (board, debug access, backups) and
[`firmware-analysis.md`](re/firmware-analysis.md) (stock V8.8.0).

Decisions (owner, 2026-11-29):

- **Independent project, not a fork of OpenOSC**: the hardware differs too much. Portable OpenOSC files are copied
  in with their notices and the source commit recorded.
- **Repo `Hardware-OpenScopemeter`**, GPL-3.0 (exists since 2026-11-29; the branch `hds25s-teardown` in Tools-Bench is
  history).
- **HDS25S only** (`HDS2-25-2S_1`, board HDS200-MAIN-V3.3.2): the only unit on hand.
- **The DSLogic bus capture is the last resort** for the FPGA register map.

## OpenOSC versus this hardware

OpenOSC replaces the stock application, never writes the factory bootloader or calibration, and adds a Recovery
stage that installs the main firmware from a USB drive. That design carries over; most of its code does not.

| | OpenOSC (ZT703S) | HDS25S |
|---|---|---|
| MCU | STM32H7B0, Cortex-M7, 200 MHz, about 1.4 MB RAM | GD32F303VET6, Cortex-M4F, 120 MHz max, **64 KB RAM** |
| Flash for our code | Firmware 1.10 MB, Recovery 82 KB (v0.21.19) | **450 KiB for both** (`0x0800C800`-`0x0807CFFF`, 0x70800 bytes) |
| Acquisition | MCU reads the ADC over a bus with DMA | **Anlogic EG4X20 FPGA** does acquisition, timing, the generator and the LCD; MCU uses 256 16-bit registers on EXMC |
| Display | RGB565, H7's 2D accelerator, LVGL 9.6 | **320×240, 4 bits per pixel through the FPGA**; stock keeps a 38,400-byte frame buffer and uses 64,856 of 65,536 bytes of RAM |
| USB | ST's SLA0044 library (licensed for ST chips only) | GD32 USBD library, or our own |

**Portable, copied in as needed:** `src/decode`, the `src/scpi` parser, `src/update/package.cpp` and `crc32.cpp`,
`src/data`, measurement maths, host tests. **Design only:** Recovery (it runs from RAM with a 96 KiB stack), the
update flow and its checks. **Not usable:** LVGL (no 4-bit indexed drawing), the USB stack (licence),
settings via ArduinoJson (32 KiB workspace), OpenOSC's DMM code (a different meter chip). **Renderer: our own,
4 bits per pixel**, decided now.

## Ground rules

These extend the rules in `AGENTS.md`:

- **Never write the Owon bootloader (`0x08000000`-`0x0800C7FF`) or the per-unit pages (`0x0807D000`-`0x0807FFFF`).**
  This unit's TXT record exists only there (no `TXT.BIN` on drive `1:`). *(Superseded: the plan allowed the
  upgrade-parameter page `0x0807D000` for a return to stock; the rule is now stricter, AGENTS.md.)* Flash-write code
  takes a fixed allowed range per image, as OpenOSC's does (`flash_policy.c`).
- **The watchdog is already running when our code starts.** The bootloader enables FWDGT at about 19 s
  (`08003DD4`: IRC40K, /256, reload 3000) before jumping to the app. Feed it from the first image on, keep every
  blocking operation well under 19 s, and freeze it (`FWDGT_HOLD`) whenever the debugger halts the core.
- **Drive `1:` is shared with stock**: mount it read-only until an SPI-flash write-back is proven (Phase 0.5); then
  never format it, never touch `/system/`. A FAT bug in our firmware would make stock reformat the drive at next
  boot (`f_mkfs` on mount failure), losing `table.bin`.
- **Set the power hold (PA1) early.** The stock app sets it (`0803E57C`); the bootloader only makes it an output.
  How long the board stays up with PA1 low is not measured yet (Phase 1).
- **The FPGA bitstream is never copied into our repo or packages**; it stays in each unit's SPI1 flash, which our
  firmware doesn't write. Acquisition runs only when that flash matches a known hash.
- **Our own FPGA design is deferred** (owner, 2026-11-29): the only toolchain that writes EG4 bitstreams is
  Anlogic's closed, licence-locked TangDynasty. The firmware stays on the stock bitstream; research and the plan
  for later: [`fpga-own-design.md`](re/fpga-own-design.md).
- **Licence: GPL-3.0** in `Hardware-OpenScopemeter`. *(Superseded: no GigaDevice library code is used at all, since
  its licence forbids combining it with open-source terms; registers are in our own `src/gd32f303.h`. AGENTS.md.)*
  CMSIS Core headers (Apache-2.0) are fetched at build time. The research notes and tools were first in Tools-Bench
  (MIT) and moved here on 2026-11-30, GPL-3.0 with the repo (owner); Tools-Bench keeps only what drives the scope.

## Phases

Each phase ends with a check on the scope.

### Phase 0: access and backups (done)

SWD on the MCU (debugprobe or J-Link, 500 kHz), JTAG on the FPGA, three flash images backed up twice with
matching hashes, stock firmware analysed, plan reviewed.

### Phase 0.5: prove restore before writing anything

Status 2026-11-29: **done.** MCU page write/erase and a full app-range restore verified (`tools/re/mcuflash.py`);
data-flash program/erase verified on a blank sector (`tools/re/spiflash.py selftest`). Wire NRST to the probe again for connect-under-reset;
a "force on" jumper on the power latch (to be traced from PA1) would stop resets from switching the board off.

- MCU flash write over SWD on a blank page (`0x0807C000`, inside the erased gap), then erase it again. OpenOCD's
  flash algorithm runs the core, so freeze the watchdog or reload it between pages.
- Restore procedure for the **app range only** (`0x0800C800`-`0x0807CFFF`) from `gd32f303-flash-a.bin`, never the
  full image (which would rewrite the bootloader and per-unit pages).
- SPI-flash write-back for drive `1:` (`spiflash.py`), tested on a blank sector.
- Done when: a write and a restore have both been verified by reading back.

### Phase 1: toolchain and bring-up

- CMake + `arm-none-eabi-gcc`; ARM's CMSIS Core headers fetched into git-ignored `third_party/`. *(Superseded: the
  plan fetched GigaDevice's firmware library V3.0.3; none of it is used, AGENTS.md.)*
- One item for clocks and EXMC: decode the stock clock setup (`08041898`) and EXMC timing, reproduce both.
- First image linked at `0x0800C800`, flashed over SWD (the bootloader only checks the initial stack pointer):
  power hold, watchdog feed, key matrix, USART0 log, power key off.
- Measure the power-hold behaviour: how long the board stays up with PA1 low, on battery and on USB.
- Try SWO on PB3 (the TDO pad) for logging; otherwise USART0.
- Battery and charger: ADC0 channels 13 and 15 (PC3, PC5), PB0; low-battery power-off.
- Done when: our image boots from the Owon bootloader, holds power, feeds the watchdog, reads keys, logs and
  powers off cleanly.

### Phase 2: LCD through the FPGA

- Frame write as stock: register index 2 = 1, 19200 half-words into index 1, index 2 = 0.
- 320 wide, 4 bits per pixel, 160 bytes per row (confirmed from a stock frame buffer left in flash at
  `0x0807E55A`); use it to settle nibble order before the first hardware test. Palette has more than 13 entries.
- Done when: our own 4-bpp renderer draws a test screen and text.

### Phase 3: FPGA register map (critical path)

Sources, cheapest first:

1. **Static**: the index table at `0x08046F50` (runs to about `0xF4`, more than the first estimate) and its
   callers, SCPI handlers and nearby strings.
2. **Emulation**: run the stock app in Unicorn or Renode with the `0x60000000` window as a logging hook, drive SCPI
   through USART0, and record exact write sequences per setting. No hardware risk; editing the calibration tables
   shows which registers depend on them (feeds Phase 5).
3. **Live over SWD**: breakpoints on the write accessors (`080153EE`, `08015440`, `080153FA`, `08015418`) with the
   watchdog frozen, logging index and value while operating the scope. Read the FPGA window only at registers the
   firmware itself reads: a read can pop a data register.
4. **Bus capture** (last resort): 27 signals against the DSLogic's 16, so two captures that can't be correlated.

Output: `docs/re/fpga-registers.md`. Done when it covers timebase, trigger, channel setup, capture start, status and
readout, generator and LCD. Record depth is whatever the stock bitstream allows; the EG4X20 has 1088 Kbit of
block RAM (DS303), which bounds it. The DS300 ball map lets FPGA pins be traced to the ADC, EXMC and LCD.

### Status (2026-11-29, evening; the current state is in `user-guide.md`)

As of that evening, checked on the scope with the generator looped to CH1:

- **Scope:** stock's acquisition and trigger; six timebases; CH1 and CH2 500 mV-10 V/div; trigger edge, level, sweep
  and source; all 12 measurements; screen and waveform readout over USB with stock's SCPI, so `hds.py
  status/capture/meas` work unchanged.
- **Generator:** sine, square and ramp, frequency, amplitude and offset from the unit's calibration record.
- **Meter:** every function and range decoded, hold, relative, statistics, stock's `:DMM` SCPI (current over SCPI
  allowed by the owner).
- **UI:** our toolkit on the scope screen: status bar, markers, measurement panel, soft keys and menus that drive the
  real settings; battery reading.
- **Not started then:** pulse and arbitrary waveforms, FFT, cursors, save/recall, settings storage, our own loader
  (Phase 8), power management. *(Superseded: since built are all 35 timebases, pulse, cursors, serial decode, settings
  storage, the loader with stage 0 and two slots, power management, Auto Setup and SCPI over BLE. Still not started:
  arbitrary waveforms, FFT, save/recall.)*

### Phase 4: acquisition

- Front-end outputs PB5-PB9, PD3, PD6 (*likely* relays and gain switches), from the stock channel-setup code.
- Capture, trigger, roll and readout through the FPGA; refuse to run if the FPGA flash hash is unknown.
- Check against the bench: Gen Out → CH1 loopback, the MSO-X 4024A (`scope4000x/`), the DMM6500 (`dmm6500/`).

### Phase 5: calibration

- Decode the TXT record (`0x0807D800`, 0x674 bytes) and `1:/system/table.bin` (0x838 bytes) from the code that
  applies them (`0803F270`, `080463E4`) and from Phase 3's emulation. Read-only.
- Done when our DC readings match stock on every range.

### Phase 6: multimeter and generator

- The meter chip (U15, *likely* LQFP-64, beside an LM385-1.2 reference and a row of *likely* solid-state relays) has no markings; the owner identifies it as a 20,000-count multimeter chipset.
  Treat it as a black box and learn its protocol on USART1 (9600 baud). Static analysis
  ([`meter-chip-candidates.md`](re/meter-chip-candidates.md)) found a binary protocol: single command bytes from the
  MCU (`0xEE`, 0-6 per function; `0xCC` is stock's calibration path, never our start byte, AGENTS.md), `0xBB`/`0xEE` replies, and `f ` + 8-byte reading frames
  (function/range, 16-bit count, sign and decimal point, flags). U15 is *likely* an LQFP-64 MCU running Owon's
  meter firmware (an HDS272 owner read "DM1106EN" on the same part); the stock firmware drives the range relays
  itself. (`MEAS?` and the `$...` frames are USB calibration and generator traffic, not this link.)
  - **Frames measured** for all eight functions (2026-11-29, `tools/re/meterlink.py`, layout in Tools-Bench `hds25s/docs/protocol.md`):
    `f ` + function/range, 16-bit count, sign/decimal point, coupling, flags, `AA 55`, CR LF.
  - Static: finish the frame decode from the stock DMM code (`multimeter.c`), especially the decimal-point bits.
  - Live: listen to both directions (PA2 TX, PA3 RX; LQFP-100 pins 25 and 26 per the GD32F303 datasheet Rev3.5)
    with the DSLogic or a 3.3 V UART (the debugprobe's spare UART, GP8/GP9) while switching every meter function
    and range from the front panel. Two signals and ground, so this is the cheap use of the DSLogic.
  - Check readings against the DMM6500 (`dmm6500/`) on each range.
- Generator through the FPGA registers; the FPGA drives the MS9714 (14-bit, 125 MS/s DAC).
  Check with the loopback and the 4000X.

### Phase 7: UI and budgets

- Flash budget: Recovery + firmware within 450 KiB. RAM budget: 64 KB for frame buffer (37.5 KB if kept whole),
  capture buffers, stack and everything else; consider drawing in strips instead of a full frame buffer.
- Screens: scope, DMM, generator, settings.

### Phase 8: USB, SCPI, Recovery and install

*(Superseded by what was built: our own USB stack with vendor-class SCPI only, no mass storage and no drive `1:`; one
resident loader in two slots after a frozen stage 0, the main image at `0x08025000`, updates over USB and BLE, no
`.osm` files. See [`loader-and-updates.md`](loader-and-updates.md); the findings on Owon's bootloader below stay
valid.)*

- USB: separate modes as stock does, switched through PB1 (D+ pull-up): vendor-class SCPI (`5345:1234`, bulk
  `0x81`/`0x01`, stock command set so `hds25s.py` keeps working) or mass storage for drive `1:`. Not a composite
  device. *(Built: SCPI only, `1209:0002`.)*
- Owon's bootloader install path (`08005760`, `08005DCC`), as found by the review:
  - Entered only when `updata_flag == 1` at `0x0807D000`; the power key only powers off. A broken first stage
    therefore means SWD recovery.
  - Package checks: model string at header +0xA0 must be `HDS2-25-2S_1`; the major version must match the unit's;
    a downgrade is refused ("upgrade error 4") unless the version string ends in `z`. Header and payload are
    byte-added with a key string (pointer at `20000BA4`); the CRC is over the decoded file.
  - Sections: 0 = FPGA (chip-erases the FPGA flash), 1 = TXT (overwrites calibration), 4 = OS (erases the whole
    `0x0800C800`-`0x0807CFFF`, no length bound).
  - **Every install rewrites the per-unit pages**: it copies the package version into the TXT record, erases
    `0x0807D800`-`0x0807FFFF` and reprograms 10 KB from RAM (`08004C40`). A power cut there loses the record.
- **First install by probe, later installs over USB; BLE is a stretch goal** (owner, 2026-11-29). BLE goes
  through the C3 bridge's transparent UART link (USART0), with no C3 reflash. The Owon path erases stock before any code of ours
  runs, so a probe-free install could never back up stock first (`install-recovery.md`). No package builder,
  no Owon-format packages. First install: full SWD backup (`spiflash.py`, flash dump), then `mcuflash.py`.
- **Owon publishes no firmware file** (owner, 2026-11-29), so each owner's own SWD backup is their only stock
  image. Never ship or share a stock image: it is Owon's code.
- Recovery: our resident loader at `0x0800C800` (frozen stage 0, then Recovery, then the main firmware) does
  later updates over USB and restores the owner's backup, after checking unit ID, hash and stock's CRC
  (`install-recovery.md`, section 4). *(Built differently, `install-recovery.md` section 6: stage 0 at `0x0800C800`,
  loader slots A and B, main image at `0x08025000`; the restore through the loader (section 3) is not built.)*

## Testing

- Host unit tests for portable code (as OpenOSC).
- Emulation of the stock app for FPGA traffic (Phase 3).
- Hardware-in-the-loop from Tools-Bench: `hds25s.py` over USB/BLE, the 4000X and DMM6500 as references, the PPK2
  for power.

## Risks

| Risk | Mitigation |
|---|---|
| Per-unit record lost (single copy, rewritten on each Owon install) | Never use slot 1; use the Owon path once; backup in `gd32f303-flash-a.bin`; restore proven in Phase 0.5 |
| Watchdog reset during long operations or SWD flashing | Feed it everywhere; `FWDGT_HOLD` when halted; page-wise flashing |
| FPGA registers hard to decode | Static + emulation + SWD logging; the stock code is unoptimised |
| 64 KB RAM, 450 KiB flash | Own 4-bpp renderer; budgets in Phase 7; prototype early |
| Drive `1:` reformatted by stock after our FAT bug | Read-only until write-back is proven |
| Bricking | Bootloader never written; SWD works; restore proven before the first write |

## Still needed

- Nothing further for the GD32. In hand: GD32F303xx Datasheet Rev3.5 and GD32F30x User Manual Rev3.4 (the
  firmware library listed in `vendor-docs.md` is not used: AGENTS.md): Anlogic DS300 (covers the EG4X20BG256 ball map and configuration),
  DS301-DS303, MXT2088 (dual 8-bit 100 MS/s ADC, 1 Vp-p inputs).
