# HDS25S: our own FPGA design (research and plan)

Status: research only, 2026-11-29; **deferred by the owner the same day** (the only toolchain that can write an EG4 bitstream, Anlogic TangDynasty, is closed, licence-locked and not on macOS; Wine on the Mac was checked on 2026-11-30 and isn't the way: build on yoga, section 1). Revisit if an open place-and-route for EG4 appears. No hardware was touched and no design code exists. Question: what would it take
to replace Owon's bitstream in the Anlogic EG4X20 with an open design, and what would it buy over stock?
Background: [`plan-open-firmware.md`](../plan-open-firmware.md) (the MCU firmware plan, which keeps the stock
bitstream), [`fpga-registers.md`](fpga-registers.md) (what the stock bitstream does), [`hardware/README.md`](../hardware/README.md)
(board, JTAG header CO6, flash backup), [`bringup-notes.md`](bringup-notes.md) (EXMC, LCD path).

*Likely* marks an inference. Datasheet citations: DS300 = Anlogic EAGLE datasheet 3.9.4 (2024.07), DS303 = family
overview 1.2, both in `vendor/` (git-ignored; indexed in its `docs/vendor-docs.md`); page numbers are the printed ones. Web sources are listed at the end.

## Verdict

- **Feasible.** The FPGA can be loaded into SRAM over JTAG from the header we already use, leaving the SPI flash
  with the stock design (a power cycle brings stock back). The stock bitstream is plaintext in a format
  prjtang has documented, so its pin configuration can be decoded offline.
- **Toolchain: Anlogic TangDynasty (TD) is the only complete one.** No open place-and-route or bitstream writer
  exists for EG4. TD runs on x86-64 Linux or Windows, not macOS, and needs a licence file (free but time-limited).
  Yosys can do synthesis. Loading works from macOS: TD writes a `*_sram.svf` that the owner's OpenOCD and J-Link
  can play.
- **The FPGA logic is not the hard part; the board is.** Without schematics, every peripheral the stock design
  drives has to be found and reproduced: ADC, DAC, LCD panel and its init, front-end relays, gain and offset DACs,
  backlight, buzzer. That is most of the effort and nearly all of the risk.
- **What it buys:** record length about 8× stock (32K points per channel, 64K on one channel, against 8K), a
  high-resolution averaging mode, a digital bandwidth limit, better triggers, segmented capture, and generator
  modulation, sweep and burst. **What it can't buy:** analog bandwidth, more than 250 MS/s, more than 8 bits at
  speed, and a faster generator (*likely* limited by its output stage).
- **Recommendation:** finish the MCU firmware on the stock bitstream first, as planned. Steps 1-2 below are cheap,
  and their results (pin map, the chip behind register `FC`, the LCD panel) help the stock-bitstream path too.
  After that, decide whether the gains justify roughly 3-5 months of part-time work.

## 1. Toolchain

### TangDynasty (Anlogic)

| Item | Finding |
|---|---|
| What it is | Anlogic's complete flow: synthesis, place and route, timing (SDC), bitstream, ChipWatcher logic analyser, IP generators (PLL, BRAM), download tool. TD User Guide 4.2 (community translation) |
| Versions seen | 5.0.3 (Sipeed's Linux package), 5.5.1 (March 2022), 5.6.x mentioned on AUR; newer releases are on Anlogic's site |
| OS | Linux x86-64 (the guide names RHEL 6 and later) and Windows 7 SP1 and later. **No macOS build** |
| Cost and licence | No fee, but a licence file `Anlogic.lic` is required and has an expiry date. Sipeed used to supply one (`Anlogic_20230606.lic`, mid-2023) but stopped renewing it; by late 2024 the software and licences were only on Anlogic's site. Registration reportedly needs a Chinese phone number for the code. Forum members have shared licence files valid to 2026, but those are third-party copies |
| Download cable | TD's own downloader expects Anlogic's USB cable (`0547:1002`); the owner doesn't have one and doesn't need it (section 3) |
| Host for us | The owner's Linux server (yoga: Lenovo Yoga Slim 7i Aura, Intel Lunar Lake, so x86-64, Ubuntu Server; `~/.claude/REPOS.md`) is the natural host: TD in a directory under `~/`, batch mode from a Tcl script. Mac options (Wine, a Rosetta Linux VM): next section |

Output files from "Generate Bitstream" with the `svf` option on (TD guide p.149-151): `*.bit`, `*.bin`,
`*_sram.svf` (loads SRAM only, lost at power-off), and **`*_spi_bk.svf`, `*_spi_norefresh_bk.svf`,
`*_erase_spi.svf`**, which write or erase the configuration flash, and `*_refresh.svf` (reload from flash). Only
`*_sram.svf` and `*_refresh.svf` may ever be played on the scope (section 3).

### TD on macOS via Wine (research, 2026-11-30)

Question: can TD's Windows build run on the owner's Mac (Apple M4, 16 GB, macOS 27) under Wine 11.23? Nothing
was installed. Checked here: no `wine` on PATH, no Wine cask; Rosetta 2 is installed (`arch -x86_64
/usr/bin/true` runs).

**Answer: possible but unverified, and not worth it.** No report of TD under Wine (Linux or macOS) or on
Windows-on-ARM was found. TD has a native Linux build, and an x86-64 Linux host exists (yoga), so Wine only adds
risk.

What Wine 11.23 added (development release, tagged 2026-11-27):

- "Support for ARM64 macOS" (ANNOUNCE): Wine itself runs as native arm64, **macOS 27 only** (README, commit
  `4fd5fe15`), the loader wrapped in a `.app` bundle, 4K page mode and a reserved low 8 GB.
- **Self-building it needs a paid Apple Developer membership** ($99/year): native Wine uses a restricted
  entitlement ("Cross-architecture Compatibility Framework") through a provisioning profile tied to the Mac (wiki
  "ARM64 Provisioning Profiles"; free accounts "being worked on"). The release is source only: no WineHQ binary.
- **x86-64 Windows programs need a separate emulator.** Wine ships none; x64 code runs as ARM64EC through an
  emulator DLL (`xtajit64.dll` slot, `HKLM\Software\Microsoft\Wow64\amd64`), in practice FEX built for ARM64EC
  (Hangover's `libarm64ecfex.dll`). 11.22 added AVX to that emulation, 11.23 to 32-bit. Rosetta 2 is not used.
- Prebuilt arm64 packagings that bundle FEX: **Mach9** (athei/mach9, notarized app, 0.4.0 on 2026-11-17, aimed
  at games) and **CrossOver Preview** (native arm64 since July 2026, "very unpolished",
  CodeWeavers expects it fixed for CrossOver 27). Neither lists TD or any FPGA tool.
- The older route, x86-64 Wine under Rosetta 2: Gcenx `macOS_Wine_builds` 11.21 (`wine-devel-11.21-macos-x64.tar.xz`,
  226 MB, 2026-10-31, x64 only); the Homebrew cask `wine@devel` is stuck at 11.16 and was disabled on 2026-09-01
  (fails Gatekeeper). Apple ends general Rosetta 2 after macOS 27 (macOS 28 keeps it for old games and for
  Intel binaries in Linux VMs, per MacRumors), so this route has no future.

TD itself:

- Windows build: 64-bit MSI (Sipeed: `TD_5.0.4_27252_Win7_64bit_NL.msi`); the Linux build bundles its own Qt
  (AUR package) and is one large `bin/td` ELF (80.6 MB in 4.6.8). Its own USB cable driver is unsigned, but we
  don't need it (loading is SVF over J-Link).
- Current release: **TD 6.2 ("2026.2")** for Linux on Anlogic's site (AUR `tang-dynasty-bin`, archive
  `TD_Release_2026.2_NL.zip`, size not given). Older: TD 5.0.3 Linux 413.91 MB and TD 5.0.4 Windows MSI on
  Sipeed's station (captcha for files over 10 MB), TD 4.6.8 SP1 Linux 68.5 MB from Anlogic. A third-party
  repackage (`SayCV/gh-cdn-cvp`, 477 MB) exists; don't use it. Sizes from the fnirsi-1013d-mcp notes.
- **Licence: FlexLM-style text file, not bound to a host.** An Anlogic licence used by the fnirsi-1013d-mcp
  project (2026-10) reads `FEATURE TD`, expiry 2027-09-30, `HOST_ID ANY`, and TD just opens
  `<TD>/license/Anlogic.lic` (no environment variable). Sipeed handed one file to all users, which fits.
  *Likely* the same for a licence issued to the owner, so MAC addresses under Wine or in a VM don't matter;
  check the `HOST_ID` field when it arrives.
- Headless Linux use is proven for a sister project: fnirsi-1013d-mcp runs TD 4.6.8 in batch mode (`td
  flow.tcl`) in WSL Ubuntu 24.04 with the GTK libraries stubbed, 11-16 s per build (AL3 part, smaller than
  ours), with byte-identical rebuilds of a shipped bitstream (`fpga/al3/TD_SETUP.md`, 2026-10-18).

Ranking:

| Rank | Host | For | Against |
|---|---|---|---|
| 1 | **yoga, native x86-64 Linux** | Native speed; the proven headless batch flow; `HOST_ID ANY` licence; reachable over SSH from the Mac | Build on yoga, copy `*_sram.svf` back |
| 2 | x86-64 Linux on the Mac with Rosetta for Linux (Lima `vmType: vz` with Rosetta, or OrbStack `--arch amd64`) | Offline on the Mac; same Linux build; Apple keeps Rosetta for Linux VMs after macOS 27 | Not tried with TD; Rosetta speed unknown for TD; a few GB of VM |
| 3 | Wine on the Mac | Would allow TD's GUI natively | Native arm64: no binary, $99/year to self-build, FEX through ARM64EC untried on TD. Rosetta x64 Wine: no Homebrew cask, Rosetta ending. No TD report either way |

Steps for rank 1 (nothing run yet):

1. Owner: download TD 6.2 for **Linux** and a licence from anlogic.com (account), copy both to yoga.
2. On yoga: check the zip listing (no absolute or `..` paths), unzip under `~/anlogic/`, put the licence at
   `<TD>/license/Anlogic.lic`, read its `FEATURE` line (expiry, `HOST_ID`) and record it in `docs/vendor-docs.md`.
3. `ldd bin/td`: install missing X11 libraries (`libsm6 libice6`), stub GTK only if headless.
4. Build a trivial `eagle_20` BG256 design from a Tcl script with `bitgen` SVF output; `scp` `*_sram.svf` to the
   Mac, then the SVF guard and OpenOCD (section 3). The build script goes in `tools/re/`.

### A working example: fnirsi-1013d-mcp (read 2026-11-30)

<https://github.com/mikljohansson/fnirsi-1013d-mcp> (`fpga/al3/TD_SETUP.md`, `build.sh`, `build.tcl`,
`td/td_install.sh`, `fpga/al3/AGENTS.md`) builds the FNIRSI 1013D's FPGA (Anlogic AL3A10) with TD and no GUI:

- **Install** (WSL Ubuntu 24.04): TD 4.6.8 SP1 for Linux (68.5 MB zip, from Anlogic with the owner's account;
  agents never log in). `td_install.sh` records the zip's sha256 and listing, refuses absolute or `..` paths,
  unpacks to `~/anlogic/`, copies `Anlogic.lic` (`FEATURE TD`, expires 2027-09-30, `HOST_ID ANY`, git-ignored)
  to `<TD>/license/`, and stubs with empty `.so` files the two GUI libraries `ldd bin/td` reports missing
  (`libgtk-x11-2.0`, `libgdk-x11-2.0`). `libsm6`/`libice6` must be installed for real: a stubbed `libSM`
  fails at load (`SmcInteractDone`).
- **Build**: `build.sh` copies the HDL to a work folder and runs `LD_LIBRARY_PATH=shim:<TD>/lib <TD>/bin/td
  flow.tcl`. `build.tcl` replays the GUI log's top-level commands: `open_project`, `import_device <db> -package`,
  `elaborate -top`, `read_adc` (pins), `optimize_rtl`, `read_sdc`, `optimize_gate`, `place`, `route`, reports,
  `bitgen ... -bin`. 11-16 s per build; deterministic; only the bitgen user code changes the output.
  Issuing the GUI log's nested steps (`legalize_phy_inst`, `start_timer`) separately made `route` segfault.
- **Proof of the toolchain**: rebuilding the known design gave a byte-identical `.bin` first.
- **Before hardware**: an Icarus Verilog testbench suite (`tb/run.sh`, reference models) must pass; each
  bitstream version gets a version word, hash and bench report. Their FPGA boots from a config flash the MCU
  can't reach, written with an external SPI programmer.

For us: the install and build recipe carries over to yoga as is, and *likely* the `HOST_ID ANY` licence.
Differences: they started from an existing open Verilog rewrite (Atlan4's) of the 1013D design, and we have no
HDL for the HDS25S, so ours would be written from the register map; the EG4X20 needs a TD whose database covers
`eagle_20` (TD 4.6.8's coverage of EG4 not checked; current releases have it); and we load test designs into
SRAM over JTAG (section 3) instead of writing the config flash, so a power cycle restores stock.

### Open source

| Project | State (checked 2026-11-29) |
|---|---|
| Yosys `synth_anlogic` | In mainline (`techlibs/anlogic`: LUTs, carry, BRAM and LUT-RAM mapping, `eagle_bb.v`). Synthesis only; TD then places and routes the netlist |
| prjtang (mmicko) | Documents the Anlogic bitstream container and has `libtang` tools (`tangbit` packs and unpacks and writes SVF, `tangunpack`). Its `devices.json` lists **EG4X20BG256 as `eagle_20`, IDCODE `0x00014c35`**: 1259 frames of 3904 bits, 9216 bits per BRAM frame, the same geometry as EG4S20. **No database is published**: it is built by running fuzzers that drive TD, so TD is needed anyway. Dormant 2022-2026; new commits on 2026-11-20 (LED example, "mimic TD") and a new `prjtang-test-cases` repo (2026-11-26) comparing nextpnr with TD on the Lichee Tang. Early work is restarting, but nothing usable yet |
| nextpnr | **No Anlogic backend upstream** (himbaechel has example, gatemate, gowin, ng-ultra, xilinx). mmicko's fork has an `anlogic` directory on branch `gowin_anlogic`, whose last commit (2020-01-26) is "Empty gowin and anlogic implementation" |
| openFPGALoader | Loads EG4S20 and EG4D20 SRAM from `.bit` or `.svf`, writes their flash; supports J-Link and CMSIS-DAP. **EG4X20's IDCODE `0x00014c35` is not in its part table** (`src/part.hpp`), so it needs a one-line local addition. Its Anlogic driver shows the JTAG sequence (IR length 8: `REFRESH 0x01`, `IDCODE 0x06`, `JTAG_PROGRAM 0x30`, `SPI_PROGRAM 0x39`, `CFG_IN 0x3B`, `JTAG_START 0x3D`, `BYPASS 0xFF`) |

**Recommendation:** TD on Linux for synthesis, place and route, timing and `*_sram.svf`. Keep the HDL portable
(plain Verilog, vendor primitives such as PLL and BRAM behind thin wrappers) so a future open flow could take
it. Load from macOS with OpenOCD (already installed) and the J-Link EDU.

### Sipeed boards with EG4

Lichee Tang / Tang Primer (2018, EG4S20BG256, 64 Mbit SDRAM in package, on-board Anlogic-compatible JTAG). The
other Tang boards (Nano 1K-20K, Primer 20K/25K) are Gowin parts and don't count. Community material: Sipeed's wiki
(TD install, examples `Tang_FPGA_Examples`), prjtang's test cases (written for this board). A Tang Primer, if one
can still be bought, would be a risk-free board for toolchain bring-up and for checking openFPGALoader and SVF
loading before touching the scope. Optional.

## 2. Pin map without schematics

What the design must connect, and an estimate of the balls involved:

| Interface | Signals | Known from |
|---|---|---|
| EXMC (MCU bus) | D0-D15, A16-A23, NOE, NWE, NE0: 27 | `bringup-notes.md` section 4 (MCU side) |
| ADC MXT2088 | D0A-D7A, D0B-D7B (outputs), ENCA, ENCB (clocks in); maybe S1, S2, DFS: 18-21 | MXT2088 datasheet, pins 37-44, 17-24, 47, 14, 8, 9, 4 |
| DAC MS9714 | DB13-DB0, CLOCK: 15 | MS9714 datasheet (AD9764 pinout) |
| LCD panel | *Likely* RGB parallel (16 or 18 bits plus PCLK, HSYNC, VSYNC, DE) plus a 3-wire setup bus (register `FC`): about 20-26 | `fpga-registers.md`; the FPC connector |
| Front end | Relays (`AE`, `7F`), coupling (`29`), attenuator (`2A`), gain (`58`), position, trim and generator DACs (`50`, `51`, `59`, `5A`, `54`, `56`, `5B`): unknown chips, *likely* serial DACs or PWM | `fpga-registers.md`; parts U11, U39 not identified |
| Misc | Backlight PWM, buzzer, 10 MHz oscillator input, *likely* the single-channel interleave input switch | |
| Config flash | CCLK, MOSI, D0/MISO, CSO_B: dedicated, fixed by DS300 section 4.3 | DS300 p.64-66, p.106-111 |

### Options

| Method | Gives | Cost | Risk |
|---|---|---|---|
| **A. Decode the stock bitstream's I/O tiles** | For each ball: used or not, input, output or bidirectional, I/O standard, pull, registered or DDR, clock or PLL pins | Run prjtang-style fuzzers with TD for `eagle_20` BG256X I/O tiles only (prjtang's `tilegrid` and `led` minitests are a template), then read the stock image with `libtang`. Days of scripting | None (offline). The backup (`out/firmware/fpgaflash.bin`) is plaintext: the header follows prjtang's format exactly (sync `CC55AA33`, IDCODE block, FRAMES word = 1259 × 488 bytes), and the body has 3.98 bits of entropy per byte, half of it zeros, so it is neither encrypted nor compressed. **Analyse locally; never commit or publish it or anything derived byte for byte** |
| **B. JTAG boundary scan, SAMPLE, stock running** | Which ball toggles with which stimulus: SWD writes to EXMC registers (a different pattern per address and data line), the generator on and off, V/div changes (relays, gain), a signal on CH1 (ADC lines), LCD lines toggling | Needs the **BSDL** (IR opcodes for SAMPLE and EXTEST, cell order). A small script around OpenOCD `irscan`/`drscan` | None if only SAMPLE is used: it captures without driving (DS300 p.77: SAMPLE works in user mode) |
| C. Continuity and visual (power off) | ADC S1/S2/DFS and DAC mode straps, LCD FPC pinout, part numbers of U11, U39 and the relay drivers | Meter and photos | None |
| D. Datasheet pinouts | ADC and DAC pin functions, then the traces to vias near U3 | Already in hand | None; BGA balls can't be probed directly |
| E. Our own all-inputs "pin spy" bitstream | Confirms EXMC lines from SWD pokes, with SAMPLE or an internal edge counter | After TD is set up | Low: every user pin is an input, which is how every power-up looks during configuration. Not useful for the ADC, DAC or LCD, which stay silent without the stock design |

**Never try unknown JTAG opcodes on the scope.** EXTEST also selects the boundary register, but it *drives* the
pins (contention with the ADC outputs and the MCU bus), and other opcodes reach the configuration flash
(`SPI_PROGRAM`). Use only opcodes documented in the BSDL or in openFPGALoader.

**Recommended (cheapest reliable): A, then B if a BSDL can be had, with C alongside.** A needs no hardware and
TD is needed anyway; it gives a direction and standard for every ball, which already separates the 16-input ADC
group, the 15-output DAC group and the 16 bidirectional EXMC lines by bank and position. B then assigns
functions to balls without risk. Without a BSDL, B's cell order would have to be inferred from A's map (cells
usually run around the die in pad order), which is more work and less certain. Public searches found no
EG4X20 BSDL; TD's install *likely* contains BSDL files for its boundary-scan support (to check), otherwise ask
Anlogic.

## 3. Loading without risk

**The EG4 supports SRAM configuration over JTAG, and JTAG overrides the strapped mode.** DS300 p.69 and p.76: "JTAG
mode can be entered in any mode"; JTAG configuration can "interrupt other mode by command … regardless of any
ongoing configuration mode". The configuration flash is not touched; at the next power-on the FPGA reloads the
stock design from it in Master SPI mode. The stock design keeps the JTAG pins active (we read the IDCODE with it
running); ours must too (TD's "JtagPin" setting, DS300 p.80, Table 2-29).

Procedure (for when the time comes; nothing here was run):

1. Build with TD on Linux, `svf` option on. Copy only `<name>_sram.svf` (and `<name>_refresh.svf`) to the Mac.
2. Check the file before playing it: a small guard script (later, in `tools/re/`) that refuses any SVF
   whose name isn't `*_sram.svf` or `*_refresh.svf`, and any SVF with more than a few clocks of data after an IR
   load of `0x39` (`SPI_PROGRAM`). openFPGALoader's own SRAM sequence enters `0x39` briefly with clocks only.
3. MCU side: halt the stock app over SWD with the watchdog frozen (`FWDGT_HOLD`), so it doesn't react to an
   FPGA that stops answering. The bootloader's EXMC setup stays in place, so the host can then read and write
   our registers through SWD (`mww 0x60000000 + (i << 17)`) without any MCU firmware.
4. Play the SVF: `openocd -f interface/jlink.cfg -c "transport select jtag" -c "adapter speed 1000"
   -c "jtag newtap eg4 tap -irlen 8 -expected-id 0x00014c35" -c init -c "svf -tap eg4.tap <file>_sram.svf"
   -c shutdown`. JTAG timing allows TCK up to 10 MHz (DS300 p.77, tJCP ≥ 100 ns); the image is about 5.9
   Mbit, so 6 s at 1 MHz. Sipeed reports TD's own cable only works at 400 kbit/s or less; that is about their
   cable, not the part.
5. Back to stock: power cycle (the key or `tools/re/mcuflash.py hold-power` flow), or play `*_refresh.svf` (the
   `REFRESH` instruction reloads from flash, as openFPGALoader's `reset()` does). After a refresh the stock MCU
   app must also restart, since its register state is gone.

Alternative: openFPGALoader with `-c jlink` and EG4X20's IDCODE added locally, loading `.bit` into SRAM (`-m`,
its default). Never `-f`. That needs a local build; the SVF route needs nothing new.

During configuration all user I/O is tri-state or weakly pulled up (DS300 p.80, HSWAPEN); this happens at every
power-up, so a load itself is no new risk to the analog side. What our design drives after DONE is.

Later, for users: deploying our design means either the MCU firmware loading it into SRAM at each boot (only if
the CO6 JTAG lines also reach MCU pins: to trace) or a new layout of the 2 MB configuration flash (stock image
0.73 MB; DS300 p.78 dual and multi boot need a flash over 12 Mbit, which this one is). Both are decisions for
after a working design; the plan's rule that our firmware never writes the FPGA flash stands until then. Our
firmware would also have to identify the loaded design by an ID register, since the flash hash no longer says
which design is running.

## 4. Performance ceiling

### FPGA resources (DS303 Table 3-1, DS300)

| Resource | EG4X20BG256 | Relevance |
|---|---|---|
| LUTs | 19,600 | Ample: a capture, trigger, display and DDS design is a few thousand |
| Block RAM | 64 × 9 Kbit + 16 × 32 Kbit = 1088 Kbit (136 KB); no in-package SDRAM on the X variant | **Sets record length** |
| Multipliers | 29 (18×18) | FIR filters, interpolation, measurement maths |
| PLL | 4; VCO 300-1200 MHz, output up to 400 MHz, 45° phase steps (*likely* of the VCO), dynamic shift; output jitter 160-200 ps p-p, phase accuracy ±125 ps (DS300 p.98-99; TD guide) | ADC clocks and interleave skew |
| I/O | 193 user I/O, 4 banks; LVCMOS33 up to 166 MHz; input delay 32 steps up to 3.8 ns, output delay 4 × 100 ps (DS300 p.50, p.54, p.100-101) | 125 MHz ADC and DAC buses fit without DDR |
| BRAM speed | 220 MHz (DS300 p.100) | Capture at 125 MHz per converter, or 62.5 MHz in 16-bit words |

### Record length

Stock: 4000 or 8000 points (`1A`/`1B`), with either one or two channels. Our budget, if the FPGA keeps the MCU's
4-bpp frame for LCD refresh as stock *likely* does (320 × 240 × 4 = 307 Kbit):

| Use | Blocks | Bits |
|---|---|---|
| UI frame | 38 × 9K (2K × 4) | 307 Kbit |
| Generator table, 8192 × 14 (as stock) | 4 × 32K (2K × 16) | 128 Kbit |
| FIFOs, readout, trigger | 4 × 9K | 36 Kbit |
| **Samples** | 12 × 32K + 22 × 9K | **about 70K samples** |

So **32K points per channel with two channels, 64K on one channel**: 8× stock. If the panel has its own frame
memory (an 8080-style controller rather than RGB), the frame store goes and about 100K samples fit. OpenOSC's
512K comes from the H7's 1.4 MB RAM; there is no way to that here without external memory. Deep records cost
readout time: 64K over EXMC at about 100 ns per read is 6.5 ms, fine.

### Sample rate and the ADC

- **MXT2088: dual 8-bit, rated 100 MS/s per channel, minimum 1 MS/s**, 475 MHz analog input bandwidth, SNR
  about 47 dB and ENOB 7.5 at 10-26 MHz (datasheet tables). **Stock already runs it at 125 MS/s**, 25% over its
  rating, and 250 MS/s interleaved.
- **Interleave works**: the datasheet's S1/S2 modes include a data-align mode for exactly this (two clocks in
  antiphase, or one clock with channel B's data delayed half a cycle). Stock's `D0` (*likely* a clock phase,
  `0x12` from calibration) and `B2`/`B3` (offset mismatch) are what an interleave needs. Skew can be trimmed with the
  I/O input delay (32 steps over 3.8 ns, about 120 ps each) and the PLL's dynamic phase shift (45° steps,
  *likely* of the VCO period: 125 ps at 1 GHz); OpenOSC
  calibrates offset, gain and timing on the device the same way.
- **Ceiling: 250 MS/s on one channel, 125 MS/s per channel with two.** More needs more converters. Pushing the
  converters past 125 MHz isn't worth it on a 100 MS/s part; an in-spec 100/200 MS/s mode for better ENOB is
  worth measuring.
- **Clock jitter**: 160-200 ps p-p from the PLL (*likely* about 30 ps rms) limits SNR to about 46 dB at 25 MHz
  input, roughly the ADC's own figure; stock has the same limit.
- **Below 1 MS/s**: keep the converters at full rate and decimate in the FPGA (stock *likely* does the same;
  its divider runs to 250,000,000). Averaging 4^n samples adds n bits for slow signals: a **high-resolution mode
  with 10-12 effective bits** on slow timebases, which stock lacks (it has sample and peak detect only).

### What the FPGA can't change

- **Analog bandwidth**: set by the front end (spec 25 MHz; measured 2026-11-30 on the generator loopback: -3 dB at
  about 32 MHz, rise 11.5 ns, a lower bound, Tools-Bench `hds25s/results/bandwidth.md`). Register `2E` (bandwidth limit) isn't written on this model: either no analog filter switch is
  fitted, or it is unused. A **digital FIR bandwidth limit** (multipliers) can replace it.
- **Vertical resolution at speed**: 8 bits.
- **Input ranges, noise, offset range**: analog parts.
- **Generator speed**: MS9714, 14-bit, 125 MS/s, so Nyquist is 62.5 MHz, but stock stops at 10 MHz sine, 5 MHz
  square and pulse, 1 MHz ramp (manual). 5 Vpp at 10 MHz needs about 160 V/µs, so the limit is *likely* the
  output amplifier or the reconstruction filter. Higher frequencies at small amplitude are worth measuring;
  no big gain expected.

### Triggers and features that could beat stock

| Feature | Stock | Own design |
|---|---|---|
| Record length | 4K/8K | 32K per channel, 64K single (above) |
| Acquisition modes | Sample, peak detect | Plus high-res (boxcar averaging), averaging over captures, envelope |
| Bandwidth limit | None on this model | Digital FIR, selectable |
| Trigger | Edge (rising, falling), auto, normal, single; DC/AC coupling; fixed 12-count hysteresis | Edge with set hysteresis, pulse width (<, >, =), runt, slope (rise or fall time), window, timeout, holdoff, nth edge; UART/I2C/SPI byte triggers on the analog channels; sub-sample trigger interpolation to cut jitter |
| Segmented memory | No | Yes: many short captures with timestamps |
| Display | FPGA draws traces | Same, plus intensity-graded persistence (costs BRAM) |
| Frequency counter | Yes (`41`-`48`) | Reciprocal counter with finer resolution |
| Generator | Sine, square, ramp, pulse, arbitrary; no modulation (EEVblog users) | Plus AM, FM, PM, sweep, burst, noise, trigger sync with the scope; longer arbitrary tables if BRAM allows |

## 5. Effort and risk

### Phased plan

Estimates are working days for one person with FPGA experience; rough, and dominated by reverse engineering.

| Phase | Work | Done when | Days |
|---|---|---|---|
| 0. Toolchain | TD on yoga with a licence; Yosys optional; SVF guard script; blinky for a Tang Primer, or a minimal all-inputs design | A design loads into the scope's SRAM over JTAG, DONE goes high (IDCODE and status read back), a power cycle restores stock | 2-4 (the licence is the unknown) |
| 1. Pin map | Methods A, C, then B (section 2) | Every used ball has a function, with evidence; the chips behind `FC`, the front-end DACs and the LCD are identified | 10-20 |
| 2. MCU bus register file | EXMC slave with the stock indexing (`0x60000000 + (i << 17)`), ID and version registers, a scratch register, `49` = 1 | SWD writes and reads back every register at stock's EXMC timing | 3-5 |
| 3. LCD passthrough | Panel init (the `FC` list, now from our side), RGB timing, 4-bpp frame store, palette `C0`-`CD`, backlight, buzzer | Stock's MCU frame (or our firmware's) shows correctly; no flicker | 10-15 (panel timing from a DSLogic capture of the stock design on the FPC) |
| 4. ADC capture | PLL clocks to ENCA/ENCB, input registers, BRAM ring, decimation, readout; front-end control matching stock's register meanings so stock's calibration record still applies | Gen Out → CH1 captured at every timebase, DC levels match stock on each range | 15-25 |
| 5. Trigger | Edge with hysteresis, pre/post-trigger, auto/normal/single, roll; then the extras | Stable edge trigger on the loopback, 4000X as reference | 7-12 |
| 6. Generator | DDS, table, square/pulse engines, amplitude and offset DACs, output enable | Frequency and amplitude match stock on the 4000X; output off by default | 7-10 |
| 7. Display and measurements | Trace rendering in the FPGA (stock does it) or in the MCU at first; measurements in MCU code (OpenOSC's are portable) plus an FPGA frequency counter | Feature parity with stock | 10-20 |
| 8. Interleave and extras | 250 MS/s with skew/offset/gain calibration, high-res, FIR, extra triggers, segmented memory | Interleave spur below what stock shows | 10-20 |

Total about 75-130 days: **3-5 months at part-time pace, more if the panel or front end resist.** The MCU
firmware needs matching work in Hardware-OpenScopemeter for everything after phase 2.

### What stock's bitstream does that we must redo

From `fpga-registers.md`: LCD refresh and panel setup, palette, MCU frame plus waveform layer (graticule,
traces, reference waveforms, progress bar, screenshot read-back); acquisition (rate, decimation, pre/post-trigger,
roll, peak detect, interleave with offset correction and clipping); readout through a resampler (window,
samples per column, interpolation 1-20×); trigger and status; every front-end control line; all measurements
(max, min, periods, pulse widths, rise/fall, RMS, average, amplitude, frequency counter); the generator. The
graticule and trace rendering, and the measurements, can move to the MCU at first; everything else is
hardware-facing and has to be in the FPGA.

### Risks

| Risk | Effect | Mitigation |
|---|---|---|
| Driving a ball that is another chip's output (ADC data, MCU bus, panel) | Contention: hot pins, possible damage over time | No output until phase 1 has the ball's direction from the stock bitstream itself (method A); EXMC data driven only while NE0 and NOE are low |
| Latching relays (`AE`/`7F` *likely* coil drive) held on | Coil and driver overheat | Pulse-only drive with a hardware timeout in the FPGA (stock: 400 ms) |
| Generator output enabled with garbage | Signal into whatever is connected | Output off at reset and until the MCU writes a full setup; DAC code at mid-scale |
| ADC clock wrong (too fast, none, below 1 MS/s) | Bad data; out-of-spec operation | Always clock at 100-125 MHz and decimate; PLL lock checked before enabling capture |
| I/O standard not matching a bank's VCCIO | Wrong levels, misreads | Take standards from the stock bitstream (method A); bank voltages unknown otherwise |
| LCD panel misconfigured | White or garbled screen; a static image or wrong drive *could* stress the panel over long periods | Copy stock's init list and timing exactly; keep sessions short until confirmed |
| Accidental flash write (wrong SVF, openFPGALoader `-f`) | Stock design gone; the scope needs the flash restored | SVF guard; never `-f`; `fpgaflash.bin` backup exists, and the MCU can reach the flash over SPI1 (read proven; write proven only on the data flash) |
| JTAG disabled by our design | No more JTAG loads until a power cycle | Keep the JTAG pins dedicated (TD default) |
| Battery current with a busy design | Shorter runtime | Measure with the PPK2 (`ppk2/`) against stock |
| TD licence lapses | No builds | Keep the TD install and licence on yoga; record the expiry date in `docs/vendor-docs.md` |

## Open questions

| Question | Cheapest check |
|---|---|
| Can the owner get TD 6.2 for Linux and a licence (yoga is x86-64: settled 2026-11-30)? | Owner |
| Is the owner's licence `HOST_ID ANY` like the one seen in fnirsi-1013d-mcp? | Its `FEATURE` line |
| Does TD's install include a BSDL for EG4X20BG256? | Look in the TD tree after install; else ask Anlogic |
| LCD interface: RGB with a 3-wire setup bus, or an 8080 controller with its own frame memory? | Count and continuity on the FPC; the chip behind `FC` from method B |
| Which chips are the position, trim and generator amplitude/offset DACs (`50`, `51`, `59`, `5A`, `54`, `56`, `5B`), and how are they driven? | Photos and markings of U11, U39 and the parts near the front end; method A/B |
| Is there an analog switch that routes one input to both ADC halves for interleave? | Method B while switching CH1-only vs both channels |
| Does stock clock the ADC at 125 MHz all the time and decimate, or divide the clock? | Probe ENCA with the 4000X at a slow timebase (no hardware change) |
| ~~Real -3 dB bandwidth of the front end~~ about 32 MHz measured through our generator (a lower bound) | The 4000X generator for the front end alone |
| Do the CO6 JTAG lines also reach MCU pins (for loading at boot)? | Continuity from CO6 pads to the GD32 |
| Do MXT2088 S1, S2, DFS go to the FPGA or straps? | Continuity on its LQFP pins, power off |

## Recommended first three steps

1. **Toolchain without the scope**: TD on yoga with a licence (a Rosetta Linux VM on the Mac as fallback, not Wine), a trivial design built to
   `*_sram.svf`, the SVF guard script written. Optional: try it on a Tang Primer.
2. **Offline pin map (method A)**: fuzz the `eagle_20` BG256X I/O tile bits with TD (prjtang's scripts as the
   template, our scripts in `tools/re/`) and decode the stock image locally into a ball-direction-standard
   table. Write the result up (functions and evidence, no copied bitstream content).
3. **Non-invasive confirmation**: with a BSDL, a SAMPLE-only boundary-scan logger over the J-Link while
   stimulating EXMC from SWD and switching the front end; alongside, power-off continuity on the ADC straps, the
   LCD FPC and CO6.

Then decide on phases 2 onward.

## Needed from the owner

- **TangDynasty**: an Anlogic account (registration reportedly needs a Chinese phone number) or another way to
  get a current TD **for Linux** (6.2, `TD_Release_2026.2_NL.zip`; the Windows MSI isn't needed) and a licence
  file `Anlogic.lic`, both copied to yoga.
- **Vendor documents** (Anlogic's site, behind its login): the **EG4X20BG256 BSDL file**; the current **TD
  Software User Manual** (the community translation is 4.2); Anlogic's **EAGLE PLL, I/O and BRAM user guides**
  (dynamic phase shift details, I/O delay steps, BRAM modes); the **ChipWatcher** guide if it works with a
  generic JTAG cable.
- Optional: a Lichee Tang / Tang Primer (EG4S20) as a test board.
- Later, at phase 1: photos of the LCD FPC and the front-end parts (U11, U39, relay drivers) at readable
  resolution, and continuity checks listed under open questions.

## Sources

- prjtang: <https://github.com/mmicko/prjtang> (README, `devices.json`, `docs/architecture/bitstream_format.rst`,
  commits to 2026-11-20); test cases: <https://github.com/mmicko/prjtang-test-cases>
- nextpnr upstream himbaechel micro-architectures: <https://github.com/YosysHQ/nextpnr/tree/master/himbaechel/uarch>;
  fork branch `gowin_anlogic`: <https://github.com/mmicko/nextpnr/tree/gowin_anlogic>
- Yosys Anlogic techlib: <https://github.com/YosysHQ/yosys/tree/main/techlibs/anlogic>
- openFPGALoader: FPGA list <https://trabucayre.github.io/openFPGALoader/compatibility/fpga.html>, cables
  <https://trabucayre.github.io/openFPGALoader/compatibility/cable.html>, Anlogic notes
  <https://trabucayre.github.io/openFPGALoader/vendors/anlogic.html>, sources `src/part.hpp`, `src/anlogic.cpp`
  at <https://github.com/trabucayre/openFPGALoader>
- TD on Linux (Sipeed): <https://en.wiki.sipeed.com/hardware/en/tang/Tang-primer/get_started/install_linux.html>;
  AUR package: <https://aur.archlinux.org/packages/tang-dynasty-bin>; licences and versions (EEVblog):
  <https://eevblog.com/forum/fpga/latest-version-of-anlogic-ide>
- Wine on macOS (2026-11-30): 11.23 announcement <https://gitlab.winehq.org/wine/wine/-/raw/wine-11.23/ANNOUNCE.md>
  and commits `wine-11.22..wine-11.23`; wiki pages ARM64-Provisioning-Profiles
  <https://gitlab.winehq.org/wine/wine/-/wikis/MacOS-Building/ARM64-Provisioning-Profiles> and Emulation
  <https://gitlab.winehq.org/wine/wine/-/wikis/Emulation>; Hangover <https://github.com/AndreRH/hangover>; Mach9
  <https://github.com/athei/mach9/releases>; CrossOver Preview arm64 (2026-07-31)
  <https://www.codeweavers.com/blog/mjohnson/2026/07/31/crossover-preview-the-right-to-bear-arm64-on-mac>; Gcenx
  builds <https://github.com/Gcenx/macOS_Wine_builds/releases>; Homebrew `brew info --cask wine@devel`; Rosetta
  after macOS 27 <https://www.macrumors.com/2026/10/27/macos-27-2-stops-removing-rosetta/> and
  <https://developer.apple.com/news/?id=w5ngl9k2>
- TD 6.2 Linux packaging: <https://aur.archlinux.org/cgit/aur.git/plain/PKGBUILD?h=tang-dynasty-bin>; Windows MSI
  name: <https://github.com/sipeed/sipeed_wiki/blob/main/docs/hardware/en/tang/Tang-primer/get_started/install_TD_win.md>;
  headless TD, licence fields and archive sizes: <https://github.com/mikljohansson/fnirsi-1013d-mcp/blob/main/fpga/al3/TD_SETUP.md>
- TD User Guide 4.2 and EG4S20 datasheet, community translations: <https://github.com/kprasadvnsi/Anlogic_Doc_English>
- Tang Primer: <https://tang.sipeed.com/en/hardware-overview/lichee-tang/>
- HDS25S specifications (manual): <https://www.manualslib.com/manual/3635906/Owon-Hds25-S.html>; HDS200 thread:
  <https://www.eevblog.com/forum/testgear/owon-hds-200-handheld-oscilloscope-w-builtin-dmmawg/msg4904279/>
- OpenOSC: <https://github.com/bve/OpenOSC> (README: 512K at 140 MS/s, CH1 interleave to 280 MS/s with offset,
  gain and timing calibration)
- Local: DS300 3.9.4, DS303 1.2, MXT2088 Ver 1.0, MS9714 V1.4 (`vendor/`, git-ignored; text in
  `out/vendor-text/`)
