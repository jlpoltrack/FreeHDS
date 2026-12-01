# Muted menu rows: build, investigate or remove (2026-11-30)

Owner rule (2026-11-30): a setting is removed only when we know the hardware cannot support it; otherwise it stays and
becomes a feature. Classified against the reverse-engineering records (`re/fpga-registers.md`, `re/firmware-analysis.md`,
`re/bringup-notes.md`, Tools-Bench `hds25s/docs/protocol.md`) at Hardware-OpenHDS 1e5fe57; nothing tested on the
scope for this list. Evidence: M measured on the scope, E stock firmware run in the emulator, S static disassembly, G guess.

**Result: build 9, investigate 6, remove 0.**

**Measured on the scope, 2026-12-01** (Gen Out on CH1, `oscm.py fpga`; Tools-Bench `hds25s/tools/gatecount.py`,
`persistcheck.py`). `:DEBug:FPGA` takes its register number in decimal (`oscm.py fpga` converts its hex argument).

| Row | Result | Verdict now |
|---|---|---|
| Coupling | `29` = `0x4` (CH1 0): 1 kHz sine with +0.25 V offset, mean 2.52 V to 0.04 V, pk-pk kept; `0x6` (CH1 2): flat at 0 V; `0x5` restores DC | Build |
| Invert | `6C` = `0xFC00` on a stopped record (`11` = 1 to redraw): the trace saturates with spikes, not flipped: the gain is unsigned | Build with an MCU-drawn trace, or drop |
| BW limit | `2E` bit 0 (CH1): 25 MHz 5.04 to 2.80 V pk-pk (3: 2.64), 1 MHz unchanged at 5.04 V; 0 is the power-on behaviour. Bit 1 (CH2) not tested | Build |
| Timebase Mode (roll) | `26` = 1 at 20 ms/div scrolls; `26` = 0 at 200 ms/div stops scrolling | Build |
| Counter | `41`/`42` cycles and `45`/`46` 125 MHz ticks over a gate of about 68 ms: 1 kHz read 999.98-1000.01 Hz (`MEAS:FCNT?` 999.3-1000.5), 1 MHz exactly 1,000,000 | Build (reciprocal) |
| Persistence | Screen reads at 5 Hz on a running 1 kHz sine: every poll still triggered (498 polls in 10 s against 511 idle), no readout timeouts | Build as an overlay |
| Grid | `CD` = 0 removed frame and grid dots together on the screen (the screenshot kept the frame); `C7` = 0 changed nothing visible | Build: one switch for frame and grid via `CD`; grid-only needs an MCU grid |
| Key beep | `AB` = 1 a continuous tone, `AB` = 0 silent | Build |

Owner's decisions (2026-12-01): Invert is removed (no hardware path); Grid is one On/Off for frame and dots (`CD`); the gate
counter becomes the frequency source everywhere it has a count; the rows are built in batches, each installed and checked.

**Built:** batch 1 (2026-12-01, installed and checked on the scope): Coupling DC/AC/GND (`CHAN<n>:COUP`; DC 2.52 V mean,
AC 0.05 V, GND flat), BW limit (`CHAN<n>:BWL`; 25 MHz 5.12 to 2.72 V, 1 MHz unchanged), Grid On/Off, Key beep; the four
survive a power cycle. Invert removed.
Batch 2 (2026-12-01, installed and checked): Timebase Mode Auto/Roll/Normal (`ACQ:ROLL`; Roll scrolls at 20 ms/div,
Normal stops it at 200 ms/div), the gate counter as the frequency source (1 MHz and 25 MHz right at 1 ms/div, 20 Hz at
1 us/div, all `CLEAN`), Measure Counter (`Ctr`, 7 digits) and Duty (25 % pulse reads about 25 %).
Batch 3 (2026-12-01, installed and checked): Acquire Mode Peak (reg `2B` = 1 takes effect only from a restarted
acquisition: the setter stops, runs and sets up again; a 1 % pulse at 1 kHz shows at 50 ms/div only in Peak). Self
calibration runs in Sample.
Batch 4 (2026-12-01): Measure Span (Record when stopped, owner's choice: the stopped record through `wav_measure()`,
as `WAV:MEAS?`); Depth and CH1 Display removed (owner). Every built row has an SCPI command (`src/menu_scpi.c`, owner).
Persistence and Averaging removed (owner, 2026-12-01): about 3 KB of RAM free (no bitmap), no spare palette colour, and the
MCU layer is opaque over the FPGA's trace, so either would mean MCU-drawn traces at about 5 Hz. All muted rows are now settled.

| Row | Evidence | Our firmware (effort) | Verdict, and the test that settles it |
|---|---|---|---|
| CH1 Display | Reg `27` bit 0, `:CH1:DISPlay OFF` (E); stock's CH2-alone front-end path (S) | Write `27` = 2 with the CH2-alone set-up; cap CH2-alone at 125 MS/s (trims and Self calibration are CH1-only) or copy stock's mirror (M). Supersedes the earlier decision in `internals.md` against it | Build |
| Coupling (AC, GND) | Reg `29`, 2 bits per channel: 1 DC, 0 AC, 2 GND (E); stock took `:CH1:COUPling AC` and read it back (M) | `fe_link()` hard-codes `0x5`: per-channel code, setting, trigger and Auto Setup interplay (S) | Build. Check: loopback with generator offset, `:DEBug:FPGA 29 0`, mean goes to 0 |
| Invert | No stock command or register found (G); stopped display gain `6C`/`6D` may be signed | Unknown for the live trace; fallback an MCU-drawn trace (L) | Investigate: stopped sine, `:DEBug:FPGA 6C FC00`, shot: flipped? |
| BW limit | `:CHn:BANDwidth` changes no register (E); reg `2E` never written on the HDS25S (S); front end -3 dB about 32 MHz (M) | Write `2E`; else a digital filter for measurements and records only | Investigate: 30 MHz loopback, `:DEBug:FPGA 2E 0`/`3`/`1`, watch amplitude |
| Timebase Mode (roll) | `26` = 1 only from 100 ms/div (E); `3F` roll write position (E) | Forced roll flag and limits (M) | Investigate: `26 1` at 20 ms/div, `26 0` at 200 ms/div, shots |
| Acquire Mode | Reg `2B`: 0 sample, 1 peak (E); `:ACQuire:MODe PEAK` works (M); no averaging in stock | Peak: write `2B` (S). Average: deep reads averaged in the MCU, drawn over the FPGA layer (L) | Build, Peak first (narrow pulse at a slow timebase) |
| Averages | Not in stock | Trigger-aligned averaging in the MCU; 250 MS/s records start on either ADC half (L) | Build, with Average |
| Depth | `1A`/`1B`, `15`-`18`, `1C`, `1E`, `22` follow it (E); `:ACQuire:DEPMem 4K` works (M); 4K halves the rate | `timebase.c` takes a depth but only 8000 is modelled: 4K table, position and pan checks (M) | Build |
| Measure Span | FPGA's window unknown (likely the screen) | Record span from the 8000-sample deep read (M) | Build |
| Counter | `:HORizontal:COUNter` writes nothing (E); gate counter `41`-`48` read statically only (S) | Read `41`-`48` (reciprocal), fallback the `D4`/`DE` frequency as a large counter (S) | Investigate: read-only `41`-`48` on 1 kHz and 1 MHz loopback |
| Duty | `E0`-`E3` pulse width sums and counts, scaling decoded (E) | Duty = positive width / period; deep-record fallback (S) | Build (25 % square) |
| Generator Shape | Reg `8B` (E); all four shapes in `gen.c` | Already live in code; the guide and a comment are stale, and the menu path's `gen_shape()` switches the output on (use `gen_load(s, gen_is_on())`) (S) | Build (fix) |
| Persistence | The FPGA draws the trace; we can only overlay opaque pixels | Overlay of earlier screen reads in dimmer colours (L), or an own FPGA design | Investigate: 5 Hz screen reads of a running 1 kHz sine, does triggering suffer? |
| Grid | Grid in palette `C7`/`CD` (M); `C7` is also our `UI_FRAME` | Palette swap or an MCU grid; needs a spare colour (S) | Investigate: `:DEBug:FPGA CD 0`, then `C7 0`, shots |
| Key beep | Reg `AB` 1 for the beep time (S, five call sites); stock beeps 50 ms per key, 500 ms before auto off | 50 ms pulse per key from `keyev.c`, plus the setting (S) | Build. Check first: `oscm.py fpga AB 1`, then `AB 0` (todo item 16) |
