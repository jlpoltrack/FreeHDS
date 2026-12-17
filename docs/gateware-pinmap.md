# Finding the FPGA's pins without a probe

The MCU can't see the FPGA's balls, but the two chips can work out together which ball is on which bus line. State
(2026-12-17): built and simulated, **never run on a scope**, and no bitstream has been made.

| Part | Where |
|---|---|
| Mapping gateware | `gateware/pinmap/rtl/` |
| The MCU's program, run from RAM | `gateware/pinmap/mcu/` (`pinmap.c` the procedure, `main.c` the GD32) |
| Ball list | `gateware/pinmap/balls.py` |
| All checks | `python3 gateware/pinmap/run.py [--td]` |
| Start it over SWD, read the result | `tools/re/pinmap.py run`, `decode` |

## How it works

1. **The MCU reads the whole bus once.** If anything but silence or the mapping gateware's ID answers, it stops: to other
   gateware the next step would look like register writes, and stock's registers switch relays.
2. **The MCU sends a code on each line**, all lines of a group at once: first the 16 data lines, then, with the data
   lines released, the 8 address lines, NE, NOE and NWE. The FPGA listens to its 181 free balls in turn and notes which
   ball carries which line. Bits are told apart by their shape, not their length, because the FPGA's internal oscillator
   may be anywhere from 203 to 377 MHz.
3. **A go code on NWE** says the MCU has let go of the data lines. Only if all 27 lines are found does the FPGA answer
   from then on, on the data balls it found, while NE and NOE are both low.
4. **The MCU reads the list over the bus**, checks every address and data line through it, counts the traffic on every
   ball, and measures its own bus timing at the firmware's speed.

A line that reaches no ball means no answer. A data line on a ball that can't be driven, or one that doesn't reach the
MCU, shows as a missing bit; the list comes through all the same, each number being sent twice in a word.

## What it gives

| Wanted | Found |
|---|---|
| Order of the 27 bus lines | yes |
| The 10 MHz clock's ball (X1) and frequency | yes |
| Length of NE, NOE and NWE at the firmware's speed | yes; the gap between accesses only as a sum with the program's own pauses |
| Other balls with traffic | yes, below about 25 MHz; faster signals fold down |
| Order of the 16 ADC bits | **no**: the ADC gives data only when the FPGA clocks it, and this gateware drives nothing but the data bus. A later step, once the bus works |
| Panel, DAC, front end, backlight, buzzer | no: they are the FPGA's outputs |

## Why nothing should get hurt

- Every ball is an input with the weak pull-up that unused balls have too. Only the 27 likely bus balls have a driver.
- The MCU never drives a data line while NE and NOE are low, and the FPGA never drives one otherwise: either rule alone
  prevents a clash. The simulation counts every violation.
- The FPGA forgets the lines after about 0.2 s without an access.
- The program writes no flash, keeps the power on and feeds the watchdog.

The parts stock drives (relays, panel, backlight, generator) see only pull-ups meanwhile, as they do while the FPGA
loads. *Likely* harmless for a second; not checked.

## Simulated

`run.py` runs the real MCU code against the real gateware (Verilator) on made-up boards with random wiring, clocks and
noise: the oscillator at both limits, two balls on one line, a data line on an unexpected ball, a dead data line, a
missing line, the MCU starting over, ordinary firmware on this gateware, and other gateware under this program. TD places
and routes it in 2,622 LUTs and 954 registers, with 0.98 ns to spare at the fastest oscillator.

## Before the first run

- The owner's yes to a bitstream from *likely* pins: AGENTS.md allows none so far. `build.tcl` can't write one.
- A way to load it and to get stock back, proven first ([gateware.md](gateware.md)). Over JTAG into the FPGA's RAM it
  would be gone at the next power-off and touch no flash.
- The PLL's loop filter values checked with TD's PLL wizard.
- An SWD probe on the scope, with FreeHDS running.
