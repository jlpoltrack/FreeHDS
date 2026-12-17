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
| `01` | LCD_DATA | read, write | | Gate open: a write stores the frame's next word. Gate closed: a read gives the next word back. Words past the 19,200th are dropped; reads there mean nothing |
| `02` | LCD_WRITE | read, write | 0 | Write bit 0: 1 opens the gate, 0 closes it; either goes back to the frame's first word. Reads: bit 15 the gate, bits 14:0 the position in words |
| `04` | ID1 | read | `4453` | "DS" |
| `05` | VERSION | read | `0001` | Version of this map |
| `06`, `07` | BUILD | read | | Low and high half of the build: 28 bits of the git commit, then 4 bits, of which bit 0 is set when `gateware/` had uncommitted changes |
| `08` | STATUS | read | | Bit 0: PLL locked. Bit 1: unlocked (`0C`). The rest reads 0 |
| `09` | SCRATCH | read, write | 0 | Holds what is written: a bus test |
| `0A` | REBOOT_ADDR | read, write | `000D` | Bits 23:16 of the flash address to reload from; `0D` is the golden image's place in the dual-boot plan |
| `0B` | REBOOT_KEY | write | | `B007` reloads the FPGA from that address (`rebootn` low for 8 us, the address set 16 clocks before); any other value does nothing. Reads 0 |
| `0C` | UNLOCK | read, write | 0 | Writing `5A01` unlocks what drives hardware, any other value locks it; the low byte is VERSION's. Reads 1 when unlocked |
| `49` | READY | read | | 1 once writes are taken, 0.5 ms after the PLL locks; 0 before, as writes made then are lost |
| `C0`-`CC` | PALETTE | read, write | 0 | RGB565 of pixel values 3-15. Values 0 (what lies below shows through), 1 (white) and 2 (black) are fixed |

Every other index reads 0 and ignores writes. Kept free at stock's places for the display's later parts: `03` (layers),
`AB` (buzzer), `AD` (backlight), `FC` (panel setup).

**A frame word** holds four pixels of 4 bits, in stock's order: bits 7:4 the leftmost, then 3:0, 15:12, 11:8. The
frame is 320 x 240 from the top row.

**Why the display sits at stock's indexes:** Owon's bootloader waits for `49` without a time limit in its install mode, and FreeHDS's
resident loader draws its screen through `01`, `02` and the palette (`src/loader/loader.c`). Neither can be changed by a
gateware update, so any gateware must answer them. Nothing else is tied to stock.

## Rules for new registers

- **What drives hardware obeys the lock.** Relays, DACs, the generator and every other block that moves something
  outside the FPGA takes its writes from `wr_hw` in `fh_core.v`, which is dead until UNLOCK holds the key of this map.
  So stock's code or an older FreeHDS, whose writes mean something else here, can't switch anything. Display, scratch
  and reload stay open. It locks again at every reset and reload. A change to the meaning of an existing register
  raises VERSION, and with it the key.
- **Our gateware is up when ID0, ID1 and READY read `4648`, `4453`, `0001`**, in that order: a floating bus that keeps
  its last value can't give three different ones.
- **Tables and records take two indexes**: a position, whose write sets where to start, and a data port that moves on
  by one with each completed read or write. The position reads back, so the firmware can check that N accesses moved
  it by N.
- **A value wider than 16 bits** sits in two neighbouring indexes, low half first; reading the low half holds the high
  one, so the pair belongs together.
- **Every setting reads back** as written; commands (REBOOT_KEY) read 0.
- A block gives its answer at most two clocks after the read address, and 0 for indexes that aren't its own: `fh_core.v`
  merges them with one more register.

**Screenshots:** write 0 to LCD_WRITE, read LCD_DATA 19,200 times (about 3 ms), check the position, read the palette.
That is the MCU's own layer while it goes on being shown; the firmware adds the traces, which it knows from the
record. Stock's composed read-back (`A0`-`A5`) has no counterpart.

## Bus timing

The firmware's setup (`src/fpga.c`, the same as stock's: [re/bringup-notes.md](re/bringup-notes.md) section 4) against
what the design needs. The bus is sampled at 125 MHz (8 ns), and the simulation lets the two clocks drift through every
phase.

The firmware's figures come from its registers (`SNCTL0` = `1091`, `SNTCFG0` = `00010914`) at 120 MHz, by the GD32F30x
User Manual (Rev 3.5, figures 21-6 and 21-7, table 21-6). Extended mode is off, so the bus runs in **mode 1**: NOE falls
together with NE, and the access mode A that stock also asks for has no effect.

| Phase | Firmware | Shortest that passed in simulation |
|---|---|---|
| Write: address before NWE falls | 41.7 ns (5 HCLK) | 0 ns |
| Write: NWE low, data valid throughout | 75.0 ns (9 HCLK) | 17 ns |
| Write: address and data held after NWE rises | 8.3 ns (1 HCLK), at least 7.3 | 0 ns |
| Read: NE and NOE low | 141.7 ns (17 HCLK) | 112 ns |
| NE high between accesses | 16.7 ns (2 HCLK), not measured | 9 ns; 10 ns with every edge up to 4 ns late |

Each was shortened alone, the others staying at the firmware's values. Every bus line's edges arriving up to 4 ns
late, each on its own, gave no error in 20,000 accesses. Counted in: 15 ns from our register or NOE to the data pads
(the limit in `constraints/timing.sdc`, which TD meets on every path), and the data valid 32.2 ns before NE and NOE
rise (GD32F303xx datasheet Rev 3.5, table 4-40; given for the shortest data setup, *likely* the same for longer ones).
**A read has 29 ns to spare**, with the three clocks of read latency `fh_core.v` gives every block (RAM, its output
register, the merge). Keep the firmware's timing until the bus works on the board.

- **NE high is all that separates two reads.** If no 8 ns sample sees it, two reads merge and the second returns the first
  one's value. The manual gives the 2 HCLK for this mode in table 21-6, but the register's description speaks only of the
  multiplexed mode: measure NE on the board (possible today, with stock's gateware) before a block relies on it.
- The data lines are driven only while NE and NOE are both low, straight from the pads, with or without a clock.
- A write is taken once, after NWE rises, from the last sample with NWE low.
- A read's answer stops changing once the strobe is seen, so the MCU never samples a value in motion.
