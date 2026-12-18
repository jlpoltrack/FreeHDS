# Firmware for FreeHDS's gateware (package F)

How the main image drives our gateware ([gateware-plan.md](gateware-plan.md) row F) while it keeps driving stock's
exactly as today. Written 2026-12-18, before any of it is built.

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

The rest is the scope's register-level code: `scope.c`'s writes, `scope_meas.c` and `deepread.c`. `scope.h` stays the
interface the UI, SCPI and settings use. Behind it:

| File | What |
|---|---|
| `scope.c` | the policy, shared: settings, ranges, timebases, trigger levels in volts, run/stop/single state, what the UI asks |
| `scope_hw_stock.c` | today's register writes and reads, moved unchanged, behind a small backend interface |
| `scope_hw_fh.c` | the same interface on our registers: acquisition, trigger, record, trace view, measurements, counters |

The backend is a `const` table of functions chosen once at boot (one indirection a call, no branches spread through
`scope.c`). What only our gateware has (64K points, segments, more trigger kinds) is asked through capability calls,
so the UI and SCPI offer it only when present.

## Fast flash

19.3 KB of the zero-wait flash is free (`_fast_end` `0x0803B478`, 2026-12-18). Stock's register-level code is about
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

1. The cut: `scope_hw_stock.c` and the backend table, stock's behaviour bit for bit (regtrace identical).
2. The Verilator host harness, with a first test that reads our ID registers through `fpga_read`.
3. `scope_hw_fh.c`: identification, unlock and open, front end and vertical scaling, acquisition and trigger, readout.
4. The trace view and the display path: the FPGA draws the traces, so the MCU's frame carries only the UI.
5. Measurements, counters, 600 points, then the features only ours has.
