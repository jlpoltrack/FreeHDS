# Gateware registers and bus timing

The register map of FreeHDS's own gateware (`gateware/`), as built so far: the bus, the system registers and the MCU's
side of the display. Simulated and placed and routed, never loaded into a scope. Stock's map is
[re/fpga-registers.md](re/fpga-registers.md); the plan is in [gateware.md](gateware.md), the structure in
[gateware-design.md](gateware-design.md). The indexes are in `gateware/rtl/fh_regs.vh`: change both together.

Index i is the 16-bit word at `0x60000000 + (i << 17)`, as with stock.

## Registers

| Index | Name | Access | Reset | Meaning |
|---|---|---|---|---|
| `00` | ID0 | read | `4648` | "FH": tells our gateware from stock's |
| `01` | LCD_DATA | write | | The frame's next word, while the gate in `02` is open. Words past the 19,200th are dropped |
| `02` | LCD_WRITE | write | 0 | Bit 0: 1 opens the gate, 0 closes it. Either write goes back to the frame's first word |
| `04` | ID1 | read | `4453` | "DS" |
| `05` | VERSION | read | `0001` | Version of this map |
| `06`, `07` | BUILD | read | | Low and high half of the build: 28 bits of the git commit, then 4 bits, of which bit 0 is set when `gateware/` had uncommitted changes |
| `08` | STATUS | read | | Bit 0: PLL locked. The rest reads 0 |
| `09` | SCRATCH | read, write | 0 | Holds what is written: a bus test |
| `0A` | REBOOT_ADDR | read, write | `000D` | Bits 23:16 of the flash address to reload from; `0D` is the golden image's place in the dual-boot plan |
| `0B` | REBOOT_KEY | write | | `B007` reloads the FPGA from that address (`rebootn` low for 8 us); any other value does nothing |
| `49` | READY | read | `0001` | Always 1, as stock's once it is up |
| `C0`-`CC` | PALETTE | write | 0 | RGB565 of pixel values 3-15. Values 0 (what lies below shows through), 1 (white) and 2 (black) are fixed |

Every other index reads 0 and ignores writes. Kept free at stock's places for the display's later parts: `03` (layers),
`AB` (buzzer), `AD` (backlight), `FC` (panel setup).

**A frame word** holds four pixels of 4 bits, in stock's order: bits 7:4 the leftmost, then 3:0, 15:12, 11:8. The
frame is 320 x 240 from the top row.

**Why the display sits at stock's indexes:** Owon's bootloader waits for `49` without a time limit, and FreeHDS's
resident loader draws its screen through `01`, `02` and the palette (`src/loader/loader.c`). Neither can be changed by a
gateware update, so any gateware must answer them. Nothing else is tied to stock.

**Open idea: an unlock key.** Stock code or an older FreeHDS on our gateware would write stock's meanings into our
registers. Once a block here can switch a relay or drive an output, it should ignore writes until the firmware has
written a key that only a firmware made for this gateware knows. The display registers stay open.

## Bus timing

The firmware's setup (`src/fpga.c`, the same as stock's: [re/bringup-notes.md](re/bringup-notes.md) section 4) against
what the design needs. The bus is sampled at 125 MHz (8 ns), and the simulation lets the two clocks drift through every
phase.

| Phase | Firmware | Shortest that passed in simulation | Use at least |
|---|---|---|---|
| Address before the strobe | 41.7 ns | 0 ns | 0 ns, see reads |
| Write: NWE low | 83.3 ns | 17 ns | 30 ns |
| Write: data valid before NWE rises | 83.3 ns | not varied alone | 16 ns |
| Write: address and data held after NWE rises | 8.3 ns | 0 ns | 0 ns |
| Read: NOE low, address 41.7 ns ahead | 83.3 ns | 26 ns | 40 ns |
| Read: NOE low, address at the same moment | (125 ns from the address) | 74 ns | 90 ns |
| NE high between accesses | 16.7 ns | 0 ns; 8 ns if NOE falls with NE | 20 ns |

Each was shortened alone, the others staying at the firmware's values (the read with the address at the same moment
shortens two). Assumed: data reaches the MCU 15 ns after our register or NOE (the limit `constraints/timing.sdc` sets and
TD meets), and the MCU samples 10 ns before NOE rises. The right-hand column adds about two clocks for line skew, which
isn't known before the pin map. **So the firmware's timing has room to spare; keep it until the bus works on the board.**

- The data lines are driven only while NE and NOE are both low, straight from the pads, with or without a clock.
- A write is taken once, after NWE rises, from the last sample with NWE low.
- A read's answer stops changing once the strobe is seen, so the MCU never samples a value in motion.
