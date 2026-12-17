# What every FPGA ball does, traced from stock's bitstream

Found on 2026-12-17 by reading the routing and logic out of Owon's V6.1.0 image (HDS272S package), offline. **Nothing here is
checked on the board, and the HDS25S runs a V8 image not yet read**, a different file: for this unit all of it is *likely*.
The work assumes the same pins (owner, 2026-12-17), and the older images support it: seven different ones for the 242 and 272,
up to V6.1.0, use every ball below for the same thing where the trace reaches. (R14 is the exception: constant 0 or
unused in all but V6.1.0.) The three for the 100 MHz models share only part of it. It doesn't replace the confirmed pin map that a pin file needs (AGENTS.md).

## The balls

| Balls | Signal | How sure |
|---|---|---|
| C15 C16 E16 F15 C11 A11 B12 A12 C13 A13 B14 C10 E10 A14 B15 B16 | MCU data D0-D15 | traced; every carry chain agrees |
| E11 D11 D12 G14 F14 F13 E13 H13 | Register index bits 0-7 (A16-A23) | 106 of the 108 registers decoded are documented ones; the next best order gives 92 |
| D14, E15, D16 | NE, NOE, NWE | traced: every write needs D14 and D16 low; the data balls drive only with D14 and E15 low, at 63 indexes, every one documented as only read among them |
| T7 | Main clock input | *likely* the 10 MHz oscillator |
| H1 H2 J1 J3 K1 K2 L1 M2 / E1 D1 C2 C1 B2 B1 A2 A3 | ADC bits 0-7, CH1 / CH2: two's complement, a sample per clock | traced; the clock edge is open |
| H3, F1 | Clocks to the ADC's two halves | inferred: clock outputs on one shared clock |
| J4, G3 | Low while CH1, CH2 is on (`27`); *likely* the ADC's power-down | traced; the level with one channel on is open |
| L12 L13 M14 M13 G16 / H14 H16 H15 J16 K14 K16 / K15 L16 L14 M16 M15 | Panel blue 0-4 / green 0-5 / red 0-4 | traced; L13 in the other images, M14 through a wire inferred from its likes |
| N16, P16, N14, R14 | Panel pixel clock, HSYNC (low), VSYNC (low), data enable (high) | traced; names from their timing |
| K12, J14, J13 | Panel setup: serial data (high bit first), clock, select (low), from `FC` | traced; names from their behaviour |
| J12 | Goes high 10,000 clocks after the write to `F8`: *likely* the panel's reset | traced; purpose inferred |
| F16, R12 | Backlight (`AD` / 1000), buzzer (gated by `AB` bit 0) | traced |
| A10 B10 A9 C9 A8 B8 A7 C7 A6 B6 A5 B5 A4 C4 | Generator DAC bits 0-13; 0 while `90` is 0 | traced |
| E7 | Generator DAC clock | inferred: a clock output on the DAC data's clock |
| E6 | Generator off (`B8` bit 0) | traced |
| C5, D5 | Generator amplitude range (`54`) and offset (`56`), PWM over 12,500 clocks | traced |
| N5, P4 | CH1, CH2 position (`50`, `51`), PWM over 30,000 clocks | traced |
| L4 L3 M4 / F4 F3 E3 | Gain code bits 0-2 (`58`), CH1 / CH2 | traced |
| N1, B3 | Coupling (`29` bits 0 and 2), CH1, CH2 | traced |
| K3, C3 | Attenuator (`2A` bits 0 and 1), CH1, CH2 | traced |
| M3, D3 | Bandwidth limit (`2E` bits 0 and 1), CH1, CH2 | traced |
| T13, T14 | `AA` bits 0 and 1 (meter) | T14 traced, T13 in the other images |
| E4 | A free-running square wave, 10,000 clocks a period, under no register | traced; *likely* the probe compensation output |

A PWM output is high while its counter is below the register's value.

**The panel has no frame memory in use:** it is a plain RGB565 panel of 320 x 240, refreshed all the time from the FPGA's
block RAM (horizontal counts 9-328 and lines 3-242 are visible). So our gateware needs its frame store, as built. At least 13
ERAM9K blocks are written from `01`'s data; the rest of the frame is *likely* in the ERAM32K blocks, which the map
doesn't name.

**The attenuators** (2026-12-17): K3 and C3 are registers in the pads, clocked by the write to `2A` itself, with no enable and no reset.
**`AE` and `7F` reach no ball of the front end**, only, through the capture's logic, the MCU's data and the panel's pixels. So they aren't
the relays' coils; *likely* they hold the capture while a relay moves. `2A` = 1 is a steady level.

**Vertical scale:** `59` and `5A` are no DACs but factors. `59` and half A: sample + `B2`, clipped to `B6`-`B4`, times `59`, and bits
10 and up of the product are used. Half B is *likely* the same with `B3`, `B5`, `B7` and `5A` (its offset is traced, its multiplier isn't).
With coupling code 2 (GND) the sample is replaced by `37` or `38`.

**Open:** the ADC's clock edge, the levels of J4 and G3, E4's purpose, and the panel's setup
protocol in detail. `86` and `CE` take writes and `3D` and `40` answer reads, though
[re/fpga-registers.md](re/fpga-registers.md) knows no use of them.

## How it works

TD documents no map from bits to wires, but it writes two things for a design of one's own: the routed netlist as text
(`write_pnl`) and the name of every bit it set (`bitgen -info -log_file`). Comparing the two over 152 random designs shows which
bits select which source for each wire and which hold the lookup tables. No TD file is decrypted, and no design contains
anything of Owon's.

| Step | Tool, in `tools/re/fabric/` | Time |
|---|---|---|
| Build random designs (43 `logic`, 30 `clocks`, 46 `edges`, 33 `strobes`) | `designs.py` (needs TD) | 10-25 s each |
| Learn the map and check it | `fabric.py` | 2 minutes |
| Read an image: bus, registers, each output's source | `trace.py` | 20 s |

    export FREEHDS_TD_DIR=<TD install>
    python3 tools/re/fabric/designs.py out/fabric/designs logic 1 40          # then clocks, edges, strobes
    python3 tools/re/fabric/fabric.py out/fabric/designs out/fabric/fabric-map.json
    python3 tools/re/fabric/trace.py <image> out/fabric/fabric-map.json --registers --clocks

- **Checked on six designs left out of the learning**, read from their images alone and compared with TD's netlist: 54,014
  connections right, 57 left open, none wrong. An image from another TD version, as Owon's is, can't be checked this way.
- **On V6.1.0** 575,613 of 578,294 set bits have a name.
- **Not covered:** the ERAM32K blocks, the PLLs, and memory and multiplier settings. The panel's timing and the PWM periods in
  the table came from evaluating the traced logic by hand.
- `out/` is not in git: neither the map (4 MB, rebuilt by the steps above) nor anything read from Owon's images but the
  table here.

**For the unit's own V8 image:** run `trace.py` on `fpgaflash.bin` of the backup and compare it with the table.
