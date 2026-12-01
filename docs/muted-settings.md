# Muted menu rows: build, investigate or remove (2026-11-30)

Owner rule (2026-11-30): a setting is removed only when we know the hardware cannot support it; otherwise it stays and
becomes a feature. Classified against the reverse-engineering records (`re/fpga-registers.md`, `re/firmware-analysis.md`,
`re/bringup-notes.md`, Tools-Bench `hds25s/docs/protocol.md`) at Hardware-OpenScopemeter 1e5fe57; nothing tested on the
scope for this list. Evidence: M measured on the scope, E stock firmware run in the emulator, S static disassembly, G guess.

**Result: build 9, investigate 6, remove 0.**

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
