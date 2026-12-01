# Hardware-OpenHDS

Open-source replacement firmware for the Owon HDS25S handheld oscilloscope, multimeter and signal generator
(GD32F303VET6 microcontroller, Anlogic EG4X20 FPGA). It replaces Owon's application and leaves Owon's bootloader and
the unit's calibration untouched. Modelled on [OpenOSC](https://github.com/bve/OpenOSC) for the ZOYI ZT703S/ZT706S,
but an independent project: the hardware is too different to fork.

## Status and warning

Developed and tested on one unit (HDS25S, board HDS200-MAIN-V3.3.2, stock firmware V8.8.0). Scope, meter, generator,
serial decode, stored settings, USB and BLE SCPI and the loader work there. Not yet checked on the scope: key holds and
repeats, Auto Setup, horizontal position, I2C and SPI decode, CH2 with a real signal and the battery thresholds
([docs/todo.md](docs/todo.md)).

**Use at your own risk.** Installing replaces Owon's application, and Owon publishes no firmware file to restore from:
take a full backup over SWD first, which needs a debug probe and the case open. Owon's bootloader and the per-unit
record (serial, calibration) are never written, and the install tool refuses to touch them.

## Screenshots

Rendered by the host build from mock data (the FPGA's trace layer is imitated).

| | |
|---|---|
| ![Scope with UART decode](docs/images/scope-decode.png) | ![Meter](docs/images/meter.png) |
| ![Generator](docs/images/gen.png) | ![Settings menu](docs/images/menu-root.png) |

## Features

- **Scope:** stock's 35 timebases (5 ns to 1000 s/div), two channels at 10 mV-10 V/div with 1X/10X/100X/1000X probes, edge
  trigger (source, level, DC/AC coupling, Auto/Normal/Single), horizontal and vertical position, cursors, the 12
  measurements of stock, Auto Setup. OpenOSC's key scheme: F1 Scale, F2 Position, F3 Trigger and F4 Analyze own the
  arrows, with holds and repeat.
- **Serial decode** (not in stock): UART, I2C and SPI from the 8000-sample record, on the screen or over SCPI.
- **Meter:** voltage, current, resistance, continuity, diode and capacitance, hold, relative, min/max/average, a 60 s
  trend, big digits. Current is never selected unasked (a double HOR press).
- **Generator:** sine to 25 MHz, square and pulse to 5 MHz, ramp to 1 MHz, on its own screen; the output always starts off.
- **Connectivity:** stock's SCPI over USB and, through an ESP32-C3 on the internal UART, over BLE (binary replies as
  base64), plus debug commands for scripted tests (keys, screenshots, FPGA registers).
- **Settings** kept over power-off, dim and auto-off, low-battery warning and clean power-off.
- **Safe updates:** a resident loader in two slots updates itself and the firmware over USB or BLE; an update cut short
  leaves the loader in charge, and a rerun finishes it.

## How it works

Owon's FPGA bitstream stays in place and acquires, triggers and draws the graticule and trace; the firmware drives it
through its registers and draws everything else into the 320x240, 4-bit frame. The flash is shared like this
([details](docs/loader-and-updates.md)):

| Address | Contents |
|---|---|
| `0x08000000` | Owon's bootloader (never written) |
| `0x0800C800` | Stage 0 (1.3 KB; changed only with a layout change) |
| `0x0800D000` | Main image (184 KB of 350 KB, all in the zero-wait flash) |
| `0x08064800` | Loader slots A and B (46 KB each, the settings are in the SPI data flash), then the main image's commit record |
| `0x0807D000` | Owon's per-unit pages: serial, calibration (never written) |

## Install and update

The first install needs a debug probe (an RP2040 running debugprobe, or a J-Link) on the MCU's SWD pads: back up the
flash, then write the install image ([wiring and backups](docs/hardware/README.md)):

    cmake -S . -B build && cmake --build build         # needs CMake 3.25+ and arm-none-eabi-gcc
    tools/re/mcuflash.py write-app build/install.bin   # settings go back to defaults

Every later update goes over USB (about 4 s) or BLE (about 37 s) without a probe, with the scripts in Tools-Bench
`hds25s/`:

    python tools/oscupdate.py ../../Hardware-OpenHDS/build/app.bin          # add --ble for the BLE bridge

Hold F1 at power-on to stay in the loader. More: [docs/loader-and-updates.md](docs/loader-and-updates.md).

## Going back to stock

Restore from your own backup (the application range only; Owon's code is never in this repository):

    tools/re/mcuflash.py restore-app out/firmware/gd32f303-flash-a.bin --force

## Build and test

    cmake -S tests -B build-host && cmake --build build-host && ctest --test-dir build-host   # host tests, no ARM

Details, tools and the source layout: [docs/development.md](docs/development.md).

## Documentation

- [CHANGELOG.md](CHANGELOG.md): what changed in each version
- [docs/user-guide.md](docs/user-guide.md): screens, keys, menus, decode, settings, power
- [docs/scpi.md](docs/scpi.md): SCPI commands over USB and BLE
- [docs/loader-and-updates.md](docs/loader-and-updates.md): first install, updates, the loader
- [docs/internals.md](docs/internals.md): FPGA, timebases, calibration, decoders, settings log, UI toolkit
- [docs/development.md](docs/development.md): build, tests, tools, source layout
- Research: [docs/re/](docs/re/) (stock firmware, FPGA register map), [docs/hardware/](docs/hardware/) (teardown, debug
  access), [docs/plan-open-firmware.md](docs/plan-open-firmware.md) (historical), [docs/todo.md](docs/todo.md) (open
  items), [docs/ui-openosc-compare.md](docs/ui-openosc-compare.md) (UI backlog)
- Contributors and agents: [AGENTS.md](AGENTS.md) (rules and lessons)

## License

GPL-3.0 ([LICENSE](LICENSE)). The only third-party code is ARM's CMSIS Core headers (Apache-2.0, fetched at build
time, not in this repository). The UI's small and medium fonts are converted from the X11 misc-fixed fonts (public
domain). The UI layout follows OpenOSC (GPL-3.0); no OpenOSC code is copied.
