# Firmware for FreeHDS's gateware (package F)

How the main image drives our gateware ([gateware-plan.md](gateware-plan.md) row F) while it keeps driving stock's
exactly as today. Written 2026-12-18; step 1 (the cut) is built, the rest not yet.

## One image, chosen at boot

- **Our ID registers decide:** after `fpga_wait_ready`, `00` and `04` read `FH` `DS` only under our gateware
  ([gateware-registers.md](gateware-registers.md)). Anything else is stock's, driven as today.
- **Under stock nothing changes:** the register trace of every `tools/regtrace.py` scenario stays identical, and
  `tools/scope_boot_check.py` still reports 0 differences.
- **No second build:** a unit switches gateware with a flash write and a reload (stage 3 onwards), and its main image
  must follow without a firmware update, or a failed gateware update would leave a firmware that can't drive the
  gateware the FPGA fell back to.

## Where the cut goes

Most of stock's indexes stay ours: the display (`01`-`03`, `49`, `A0`-`A5`, palette, `FC`), the buzzer and backlight
(`AB`, `AD`) and the generator (`54`, `56`, `5B`, `80`-`90`, `B8`). So `lcd.c`, `beep.c`, the screenshot code and
`gen.c` stay one copy; ours needs only UNLOCK and OPEN first (and OPEN bit 4 around the generator).

The rest is the scope's register-level code: `scope.c`'s writes, `scope_meas.c` and `deepread.c` before the cut.
`scope.h` stays the interface the UI, SCPI and settings use. Behind it:

| File | What |
|---|---|
| `scope.c` | the policy, shared: settings, ranges, timebases, trigger levels in volts, run/stop/single state, what the UI asks |
| `scope_hw_stock.c` | today's register writes and reads, moved unchanged, behind a small backend interface (built) |
| `scope_hw_fh.c` | the same interface on our registers: acquisition, trigger, record, trace view, measurements, counters |

The backend is a `const` table of functions chosen once at boot (one indirection a call, no branches spread through
`scope.c`). What only our gateware has (64K points, segments, more trigger kinds) is asked through capability calls,
so the UI and SCPI offer it only when present.

### The interface as built (step 1)

`src/scope_hw.h`: `struct scope_hw`, and `scope_hw`, the one in use. `scope.c` owns the state (`struct scope_core sc`
in `scope_priv.h`: channels, trigger, timebase set and applied, run, pause, display layers, the window's position, the
capture and the stopped pan, `scope_info`); it changes the state, then tells the backend what changed. It also keeps
the front end's values from the calibration record and the trims (`scope_fe_*`: trims, position DAC, ADC phase,
couplings, gain codes, attenuators, interleave offset and clip), in stock's units, which ours takes as they are
(VRT_TRIM, FE_POS, FE_LINES, FE_ATT, VRT_OFFSET, VRT_CLIP).

| Call | What it does |
|---|---|
| `depth` | record points per channel: the horizontal position's limits (stock 8000; ours up to 64K) |
| `init` | the boot setup after `fpga_wait_ready`; stock's calls back `scope_priv_setup` for the full setups in its order |
| `poll` | every main-loop pass: stopped, triggered, CH1's max and min; and what the gateware needs each pass |
| `relay_poll`, `relay_release` | end an attenuator relay pulse when due, or now |
| `channel(ch)` | a channel's whole front end and its trigger levels (range, gain, attenuator, coupling, position) |
| `position(ch)` | a channel's position, then its levels |
| `ch2(on)` | CH2 switched on or off: the front end for the new channel set |
| `input`, `bwl` | the couplings; the bandwidth limits |
| `trims(d0, z1, z2)` | the interleave and zero trims, with what moved |
| `levels(ch)`, `trigger` | a channel's trigger levels; source, edge, sweep and coupling |
| `force`, `run(on)`, `peak(on)` | a trigger now; start or stop, the setup kept; peak detect or sample |
| `capture` | a full acquisition setup at the timebase, position and layers set, started |
| `layers` | the display layers (`03`, the same register in ours) |
| `view` | stopped or paused: the screen's window over the stored record |
| `window`, `measure`, `screen` | `scope_window`, `scope_measure`, `scope_read_screen` |
| `record`, `wait_stop` | the whole record of a channel (`deep_read`); after a pause, until the acquisition has stopped |
| `trace` | `scope_trace`: the first register writes, for SWD and the boot check |

`scope_hw_choose` (`scope_hw.c`) reads `00` and `04` at the start of `scope_init`: `scope_hw_ours` is true for `FH`
`DS` only, and `scope_hw_pick` gives stock's backend for anything this build can't drive, ours included until step 3
(logged; our gateware ignores stock's writes while locked). `tests/test_scope_hw.c` holds the choice. Under stock the
cut changed nothing: regtrace's FPGA writes, reads and results are identical in every scenario, blank or plausible
record; the full trace differs only in the USART0 receive buffer's RAM address (DMA0 channel 4), as the scope's state
moved from `.bss` to `.data`.

## Fast flash

19.3 KB of the zero-wait flash was free before the cut (`_fast_end` `0x0803B478`, 2026-12-18), 18.4 KB after it
(`0x0803B660`: the table, its calls and the shared values cost 488 B). Stock's register-level code is about
16 KB of `scope.c`, `scope_meas.c` and `deepread.c` together with their policy. Ours goes in hot; if the two no longer
fit, stock's backend joins `COLD_FILES` (only a unit still on stock's gateware runs it), judged by the bytes executed
past `0x08040000` in regtrace's `ui` scenario ([internals.md](internals.md)), not by guess.

## Tests

- **Stock's side:** `tools/regtrace.py old.elf new.elf` after each step: identical.
- **Ours:** the gateware's core, built by Verilator as a C++ model without pads, linked into a host test whose
  `fpga_read`/`fpga_write` run the model's bus a clock at a time. The host tests drive `scope_hw_fh.c` through
  `scope.h` with a known ADC stream: boot, every range, captures and triggers, the trace view, 600 points,
  measurements and counters, the generator; the results are checked against the gateware's own Python models.

## Steps

1. The cut: `scope_hw_stock.c` and the backend table, stock's behaviour bit for bit (regtrace identical). Done
   2026-12-18 (above).
2. The Verilator host harness, with a first test that reads our ID registers through `fpga_read`.
3. `scope_hw_fh.c`: identification, unlock and open, front end and vertical scaling, acquisition and trigger, readout.
4. The trace view and the display path: the FPGA draws the traces, so the MCU's frame carries only the UI.
5. Measurements, counters, 600 points, then the features only ours has.
