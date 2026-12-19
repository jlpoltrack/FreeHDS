# Firmware for FreeHDS's gateware (package F)

How the main image drives our gateware ([gateware-plan.md](gateware-plan.md) row F) while it keeps driving stock's
exactly as today. Written 2026-12-18; steps 1 (the cut), 2 (the host harness) and 3 (our backend) are built, the rest
not yet. No unit runs our gateware yet, so nothing a user sees has changed.

## One image, chosen at boot

- **Our ID registers decide:** after `fpga_wait_ready`, `00`, `04` and `49` read `FH`, `DS` and 1, in that order,
  only under our gateware ([gateware-registers.md](gateware-registers.md)). Anything else is stock's, driven as today.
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
| `force`, `run(on)`, `peak(on)` | a trigger now; start or stop, the setup kept (never waits); peak detect or sample |
| `stop_soon`, `busy_ms`, `has_record` | ours (NULL in stock's): a Stop that lets a capture writing over the shown record finish; that capture's time left; a record to show |
| `capture` | a full acquisition setup at the timebase, position and layers set, started |
| `layers` | the display layers (`03`, the same register in ours) |
| `view` | stopped or paused: the screen's window over the stored record |
| `window`, `measure`, `screen` | `scope_window`, `scope_measure`, `scope_read_screen` |
| `record`, `wait_stop` | the whole record of a channel (`deep_read`); after a pause, until the acquisition has stopped |
| `trace` | `scope_trace`: the first register writes, for SWD and the boot check |

`scope_hw_choose` (`scope_hw.c`) reads `00`, `04` and `49` at the start of `scope_init` (`scope_hw_read_ours`, which
`gateware.c` uses too): ours for `FH`, `DS`, 1, stock's for anything else. Until step 3 ours also got stock's backend,
which was wrong to call harmless: only the ADC, front-end and generator groups obey the lock, while the capture,
readout, trace view and vertical scaling take any write. With step 3 stock's backend never runs on ours.
`tests/test_scope_hw.c` holds the choice. Under stock the cut changed nothing: regtrace's FPGA writes and the results
of its scope scenario are identical in every scenario, blank or plausible record (regtrace hooks writes, not reads:
the reads differ by the ID reads, now three); the full trace differs only in the USART0 receive buffer's RAM address
(DMA0 channel 4), as the scope's state moved from `.bss` to `.data`.

## Fast flash

19.3 KB of the zero-wait flash was free before the cut (`_fast_end` `0x0803B478`, 2026-12-18), 18.8 KB after it
(`0x0803B660`: the table, its calls and the shared values cost 488 B), 14.3 KB after step 3 (`0x0803C6E8`: our backend
is 4,232 B, all hot), 13.4 KB with the trigger delay, the finer step, the counters' levels and the review's fixes
(`0x0803CA98`; Auto Setup's and self calibration's checks are in other files), 11.6 KB after step 4 (`0x0803D280`;
`0x0803D2B0` with the bench fixes), 7.8 KB after step 5 (`0x0803E0C8`: the measurements, high resolution, record lengths
and their streaming over SCPI, 3,608 B), 7.0 KB with its review's fixes and the references (`0x0803E410`), 6.4 KB with
the review of 87afb7f9 and 1ae19d28 (`0x0803E650`: the waiting Stop, the lease's wait), 3.8 KB with the trigger kinds
and holdoff (`0x0803F0A0`: 2,640 B, mostly the Trigger page's rows, the kinds' registers and the screen's glyphs; the
SCPI setters, their queries and the settings code are `SLOW` or cold; `0x0803F130` with the review of 316c12f7), 4.1 KB
with the review of 3b7d0776 (`0x0803EF90`: the kinds' register writes, the trigger step, `TRIG:MODE?` and half the
Trigger page's row rebuild moved to `SLOW`, 416 B), 4.0 KB with the review of c322ef60 (`0x0803F028`: the decoder's wait
for a fresh record and the waiting Stop's message, 152 B). Stock's register-level code is about 16 KB of `scope.c`,
`scope_meas.c` and `deepread.c` together with their policy. Ours goes in hot; if the two no longer fit, stock's backend
joins `COLD_FILES` (only a unit still on stock's gateware runs it), judged by the bytes executed past `0x08040000` in
regtrace's `ui` scenario ([internals.md](internals.md)), not by guess.

## Tests

- **Stock's side:** `tools/regtrace.py old.elf new.elf` after each step: identical.
- **Ours:** the gateware's core, built by Verilator as a C++ model without pads, linked into a host test whose
  `fpga_read`/`fpga_write` run the model's bus a clock at a time. The host tests drive `scope_hw_fh.c` through
  `scope.h` with a known ADC stream: boot, every range, captures and triggers, the trace view, 600 points,
  measurements and counters, the generator; the results are checked against the gateware's own Python models.

## The host harness (step 2)

`gateware/sim/host/`: `fh_host.v` is `fh_core` with the panel's timing (`panel.v`) and a stand-in for the PLL's phase
step, in one 125 MHz clock, without pads, PLL or vendor cells; `tests/gw_model.cmake` has Verilator make it the C++
library `gw_model`, and `gw_model.h` is its C face (building and the skip: [development.md](development.md#tests)).
One model a process:

| Call | What it does |
|---|---|
| `gw_open(cfg)`, `gw_close()` | start (reset held fh_top's 65,538 clocks, registers random from a seed) and end |
| `gw_write(i, v)`, `gw_read(i)` | one bus access, pin by pin; a test's `fpga_write` and `fpga_read` call them |
| `gw_run_clocks(n)`, `gw_run_us(us)` | time passes; `gw_clocks()`, `gw_time_ns()` since the start, for `board_millis` |
| `gw_adc_source(fn, user)` | `fn` gives each clock's four ADC bytes, as the pads' DDR registers take them (else 0) |
| `gw_get_pins(&p)` | the pins: ADC clock and phase steps, front end, DAC, generator, backlight, buzzer, reloads asked |
| `gw_panel_frames()`, `gw_panel_frame()` | complete frames, and the last (320 x 240 RGB565) from the panel's pins |
| `gw_bus_errors()` | reads whose answer moved after the moment the MCU may take it |

**Timing:** each access is `sim/tb/mcu_bus.v`'s, from `fpga.c`'s registers at 120 MHz with the datasheet's worst hold
and data setup: a write 41.7 ns address to NWE, 75 ns NWE low, 7.3 ns hold, 16.7 ns NE high (140.7 ns, 17.6 clocks);
a read NE and NOE low 141.7 ns, then 16.7 ns (158.4 ns, 19.8 clocks). The MCU's clock is not the FPGA's, so every
phase between the two comes round. A read returns the core's pad register 47.2 ns before NOE rises (the MCU's 32.2 ns
setup and the 15 ns to the pads) and counts a bus error if it moves after that. Time passes only with accesses and
`gw_run_*`: the CPU's own time between accesses is not counted, so the model's time is a lower bound and a loop
waiting on `board_millis` moves on by its own polling reads. A read cut to 80 ns fails `test_gw_harness` with stale
answers and bus errors.

**Not modelled:** the PLL and its lock (always locked), a reload (`REBOOT_KEY` counted in the pins, not done), the ADC
itself (its clock, phase and lanes: the test gives the bytes the pads would take). `gen.c`'s table port goes through
`fpga_write` since step 4, so the model sees it. About 2.5 million clocks a second on
the 8-core build machine, 50 times slower than the FPGA: a panel frame (15 ms) takes 0.8 s.

`tests/test_gw_harness.c`: ready 0.52 ms after the start through `fpga_wait_ready`'s loop, IDs `4648` `4453`, VERSION,
BUILD, STATUS, scratch, the lock (OPEN refused while locked, the key, the generator's group on E6, a wrong key
closing all), palette, backlight and layers, `meter.c`'s METER values on T14 with the lock closed, T13 low with
bit 0 at 0 and 1,204 of 2,315 clocks high with it at 1, ADC_LIVE from the harness's bytes, a frame written through `01`
seen on the panel pixel by pixel, a frame's 375 x 264 pixels of 19 clocks, the clocks per access, and `scope_hw_ours` true and `scope_hw_choose` keeping stock's
backend on what the model answers.

## Our backend (step 3)

`src/scope_hw_fh.c` drives map version 1 ([gateware-registers.md](gateware-registers.md)); `tests/test_gw_scope.c`
runs it through `scope.h` on the harness. What it does, and what it leaves:

- **Boot:** UNLOCK with map 1's key, OPEN bits 1-3 with bit 4 kept as found (the generator's, for `gen.c`), the ADC
  in two's complement with its clocks off and then on (half B's lateness is taken only with them off, and a core-only
  reset may leave them on), the whole front end. FE_ATT is not written by `scope_init`, which runs at the compiled
  defaults: the attenuators hold their state (the lines read back) until `scope_settled`, after `settings_init`, writes
  FE_ATT once to the stored ranges, naming only a channel whose line differs; never a safe range first (owner,
  2026-12-18; review of e0485135). Under another map's gateware it logs once and writes nothing at all, whatever the
  scope is asked. Panel, palette and backlight stay `lcd.c`'s; `F8` is not written (ours resets the panel). A bench
  build opens only the groups `-DBENCH_GROUPS=<mask>` names (OPEN bits 1-4, `gen.c`'s too; the panel always), and
  writes no FE_ATT without bit 3 ([gateware-bench.md](gateware-bench.md) stages 3-5).
- **Front end:** FE_LINES from `scope_fe_gain(true)`, `scope_fe_input()` and the bandwidth bits; FE_POS from the
  position DACs; VRT_TRIM, VRT_OFFSET, VRT_CLIP and VRT_POS as stock's `59`/`5A`, `B2`/`B3`, `B4`-`B7`, `37`/`38`.
  FE_ATT is written only when a channel's attenuator bit changes, naming that channel alone; a capture under way
  stops, and the next starts once FE_ATT's bit 8 is clear and 100 ms more have passed (stock's settle time); a bit 8
  still set after 1 s is logged and captures go on. The ADC's
  phase and edges are fixed, from stage 4's sweep ([gateware-registers.md](gateware-registers.md#adc-timing)); stock's `D0` is not used.
  With CH1 alone ADC_CLOCK bit 5 (G3) sends it to both halves; an image without that bit ignores it, and interleaved shows CH1 and CH2 in turn.
- **Acquisition:** stock's 8000 values a channel by default (4000 to 65536 since step 5, below): two
  channels one value a word, one channel two, interleaved at 250 MS/s (half B half a clock late) at stock's fast
  timebases. Peak detect only from a divider of 2 (at 1 every sample is kept): a (max, min) pair over two sample times,
  read back as max, min. PRE puts the trigger at the record's middle at h 0, moved by h columns; past half a record PRE
  is 0 and ACQ_DELAY the words from the trigger's to the record's first, rounded up (even in pairs), so every position
  stock allows (5 M samples, up to 5 M words) keeps the screen's centre on the record. The trigger's place and START are
  computed from the timebase exactly, not from the rounded step: at 5 ns/div and the largest h that step's 0.02 % would
  be 1,200 values. Auto triggers by itself after one screen's time, at least 100 ms. `poll` starts each capture after
  the last, Single stops after one; a trigger setting restarts the capture under way (ours takes them at its start).
  Roll is set up (mode bit 6), its view following ACQ_COUNT.
- **Trigger:** edge, with `cal_trig`'s level and stock's 12 counts of hysteresis, the source, AC coupling (the mean
  over 2^20 clocks, 8 ms: our choice), force. With each level, FREQ_LEVEL: each channel's own DC level (the counters
  have no AC mean), so the counters follow the trigger level (owner, 2026-12-18); step 5 reads them.
- **Trace view:** each record's view puts its measured trigger (PRE - DELAY, SUB, FRAC) on x 160 - h, off the screen
  when h is past 148, with the step in 8.16 (TRACE_STEP and TRACE_STEP_FINE), and the gain and raise
  of a V/div changed since the stop (stock's `6C`-`71`). While a capture runs the columns are held; a record's own
  pass is drawn before the next capture starts (at most 50 ms waited, where the next frame's pass ends within 16), so
  no record is drawn with another's view.
- **Readout:** `record` and `screen` read RD_POS/RD_DATA; the screen gives 300 (max, min) columns of the trace view.
  `window` gives the view's start and the measured trigger. A one-channel record has no CH2: zeros. While captures
  follow each other one may complete during a read, and the gateware then reads the new record: ACQ_STATUS bit 3 is
  checked before and after, and the read is done again from the new record (at most 3 times). A record completed
  since the last poll is taken before a capture is dropped (Stop, a new setup, an attenuator change), as the gateware
  then shows and reads it. The record lease's wait for a fresh record (`zoyi_scpi.c`) is the backend's `fresh_ms`:
  ours adds Auto's own trigger wait (at least 100 ms) to the record's time.
- **Refused under ours** until its stage: self calibration (`:SYSTem:TRIM`, its keys: trims found before stage 4
  maps the ADC clock's phase would be stored for the wrong one; owner, 2026-12-18: it stays refused until stage 4).
  `scope_hw`'s `selfcal` says so; self calibration shows its refusal message. Auto Setup was refused until step 5 gave
  `measure` real readings, and runs since.
- **Left for later:** shutting the lock on a fault (before a hand-over `relay_release` shuts it). The other trigger
  kinds and holdoff came later ("Trigger kinds and holdoff" below).

**Where ours fell short of stock** (gateware, not firmware), all closed on 2026-12-18: roll's view now crosses the
ring's end (step 4 below), and the two gaps step 3 found: a horizontal position past half
a record showed an empty screen for want of a trigger delay (now ACQ_DELAY), and TRACE_STEP's 8 fractional bits put the
5-20 ns/div views up to 6 % off in scale (now 16 with TRACE_STEP_FINE: 0.02 % at 5 ns).

Tests (`test_gw_scope`, about 48 s for 490 ms of model time and two more boots): boot picks ours, unlocks and opens,
keeps the generator's bit; captures of known sines at 5 us (two channels), 10 us (one channel, DIV 2, falling) and 2 us
(interleaved), each record equal to the scaled stream value for value, with the trigger on the level and edge; Single
stops after one; Normal reports TRIG; peak's pairs and envelope; force; the screen readout's pairs; the panel shows CH1
in every column within its values, and CH2; roll's setup; every range on both channels gives stock's gain and coupling
pins; FE_ATT written only on a change; the lines move 100 ms after the last change, and captures start again 100 ms
after that; positions past the record (h 3000 at 5 us/div, 71,000 words of delay, and the largest at 5 ns/div,
4,996,000), each record equal to the stream that many words on, the trigger where the stream itself crosses the level,
and the panel showing the record where the view puts it; a 3-clock sine at 5 ns/div 120 columns a period on the panel,
within one (TRACE_STEP alone made it 128). Every capture's trigger is checked on the stream as well as on the record.
Also: positions within the record (h +-40 at 5 us/div, -4000 at 5 ns/div: PRE moved, no delay, the screen readout's
trigger column); peak with both channels (each channel's pairs and envelope, and its screen readout); CH2 as the source
(half B's edges, at CH2's level); self calibration refused; every boot through `main.c`'s order
(defaults, `scope_init`, the stored ranges, `scope_settled`): no FE_ATT write when the stored ranges match the lines,
one naming CH1 alone at 500 mV/div (the lines move after the gateware's 100 ms rest, captures 100 ms later); a record
completed between polls then a Stop, a new setup or CH2's attenuator, each after a change of format: the record read
back equals the stream, its trigger on the level; the lease's wait (Auto at least 105 ms); and a gateware of another
map, to which nothing is written.

## References

R1-R4 work as under stock (Settings > Reference, `:REFerence<n>:*`, `refs.c`'s store unchanged): a save is the
channel's screen readout (`scope_read_screen`, ours the shown pass's 600 points, or the view read from the record:
the stored record when stopped, the newest drawn one when running), Fixed or Follow as before. What differs is who
draws the line ([gateware-registers.md](gateware-registers.md#reference-slots)):

- **The first two shown go to the gateware's slots** (`refs_app_layer` in `refs_app.c`, from `scope_ui.c`'s fill,
  which runs only while the screen may be drawn: never during a screenshot's read-back or a data-flash erase with a
  reference shown). Each slot's 300 columns are what the MCU would draw: `ui_scope_ref_line` (`src/ui/scope_screen.c`,
  the same walk that draws them on the frame) gives each column's rows, cut to the grid by the backend
  (`scope_ref_column`), so the two can't differ. A slot is loaded only when its reference, its points (the store's
  signature) or its Follow scale change: 300 REF_DATA writes and at most one REF_IDX, about 45 us of bus time; the
  flash is read then, not at each redraw. REF_SHOW follows the slots in use. A load whose points can't be read (an
  erase runs) is left to the MCU, which then can't read them either, as under stock.
- **With the trace layer off** (LAYERS bit 1, a Single armed) the slots can't show: the MCU draws every shown
  reference on its frame as under stock, REF_SHOW 0 and the slots kept, and the slots take over at the next fill once
  the layer is back. Hidden first, no stale slot shows if the layer returns before that fill, and the frame then still
  has every line; when the layer goes off, the slots' lines are missing until the next frame is drawn.
- **The others, and every tag `Rn`, are the MCU's**, drawn on its frame as under stock (`ref_below` and `ref_tag_y`
  in the view tell `references()` which lines are below). The frame is over the gateware's layer, so a reference
  drawn by either sits over the traces and under the markers, cursors and menus, in the same violet (CB).
- **Under stock** `scope_ref_slots()` is 0: nothing is written, the MCU draws all four (`regtrace --fpga-only` and
  the `ui_preview` PNGs identical).

Tests (`test_gw_refs`, about 80 s beside the other tests): R1 saved from a stopped record and R2 from a running one
through `refs_app.c` and our screen readout (each spanning the stream's sine after the trim), R3 a flat line; with
R1-R3 shown, REF_SHOW 3, R1 and R2 below the frame and R3 on it, 600 REF_DATA writes; the panel violet exactly where `ui_scope_ref_line` puts the three in the grid,
the live trace's pixels under them violet (over the traces), a time cursor's dots across them pink (under the frame);
a redraw with nothing changed loads nothing; Follow at 100 mV/div loaded again and drawn twice as tall; R1 cleared, R2
and R3 moving into the slots; all hidden, no violet and REF_SHOW 0. A wrong word put into slot 0's load at column 150
shows on the panel in x 161 alone, and the next load is right again. A Single armed (LAYERS 1): R1-R3 all on the panel
from the MCU's frame, REF_SHOW 0, nothing loaded; R2 cleared meanwhile and the layer back before a fill: no stale R2;
filled, the slots again. Points that can't be read (an erase runs): no slot, no line; loaded once they can. `refs.c`
is replaced by RAM there (`test_refs` covers its flash). `test_scope_ui` runs `scope_ui.c`'s own fill with the real
`refs_app.c` under our backend on a fake FPGA: R1 and R2 in the slots, all on the frame while a Single is armed.

## Steps

1. The cut: `scope_hw_stock.c` and the backend table, stock's behaviour bit for bit (regtrace identical). Done
   2026-12-18 (above).
2. The Verilator host harness, with a first test that reads our ID registers through `fpga_read`. Done 2026-12-18
   (above).
3. `scope_hw_fh.c`: identification, unlock and open, front end and vertical scaling, acquisition and trigger, readout,
   and the trace view set from each record. Done 2026-12-18 (above).
4. The display path: the MCU's frame carries only the UI over the FPGA's traces (the trigger marker, cursors and
   record map placed as the view places the trace), roll's view across the ring's end, the generator's group opened
   by `gen.c`. Done 2026-12-18 (below), roll's view across the ring's end with the gateware's wrap that day.
5. Measurements, counters, 600 points, then the features only ours has: Auto Setup again, record lengths to 64K, high
   resolution. Done 2026-12-18 (below). The references in the gateware's two slots followed that day (above). Left:
   see the end of that section; also from step 4, decode labels under ours still use the nominal step `w.step` (at 500
   ns/div with two channels 3 values a column against the view's 2.5).

## The display path (step 4)

- **Marks from the backend:** `scope_display` (a backend call) gives the trigger's x, seconds a screen column and the
  record map; `scope_ui.c` draws the marker, the time cursors and the map from it. Stock's reproduces the old
  arithmetic exactly (`regtrace --fpga-only` and the `ui_preview` PNGs identical). Ours derives them from the view
  that draws the trace: the trigger's x from the record's measured trigger and START, the cursors' scale from the
  record's own timebase, the map's span from the exact values a column (750 at 500 ns/div with two channels, where
  stock's nominal `1E` gives 900). The UI keeps its frame free of traces (pixel value 0 everywhere else).
- **Roll across the ring's end** (gateware, 2026-12-18; no firmware or register change): roll records into the whole
  32768-word ring with `first` 0, so its points count from the ring's address 0, as RD_POS does, and the firmware's
  view puts the newest at the right edge from ACQ_COUNT mod 32768, START below 0 just after a wrap. Once the ring has
  been written through (`acquire.v` `rec_wrap`), `trace_cols.v` takes START's point modulo the ring and reads on
  past its end, so the older words are drawn before the newest in time order, measurements and the 600 points with
  them. Of the two ways, `first` following the write position would have moved RD_POS and START off the ring's
  addresses, a firmware change; this one costs a flag and a mask. Before the first wrap nothing is drawn left of
  address 0, as before. Reading the record (`deep_read`) wraps in software.
- **The generator's group (OPEN bit 4):** `gen_init` opens it at boot, then writes stock's off state (`90` = 0, `B8` = 1, `54`, `5B`,
  `56` at its 0 V code), and it stays open, so with the output off Gen Out is at 0 V and E6 high, as under stock. (Until 2026-12-19 it
  was open only while the output played, and Gen Out stood at about +3.5 V otherwise.) It opens with the output off, E6 high and `54`
  and `56` at 0, the level they had while shut, so opening adds no step of its own. The lock before a hand-over shuts it: E6 low, `56` at 0, about
  +3.5 V until the next boot. Found shut later, the next opening writes all of it again, the table too. Under stock
  `gen.c`'s writes are unchanged (no group: `scope_gen_group` is NULL). Its table port goes through `fpga_write`
  (it wrote the pointer `fpga_reg`). A UART table survives off and on.

Tests (`test_gw_display`, about 31 s for 487 ms of model time): the scope screen drawn by `frame.c` over the FPGA's
traces and read off the panel. The trigger marker's apex on the trace's level crossing within a pixel at 5 us/div (h
0, 40, a stopped pan to -70), 500 ns/div with two channels, and 5 ns/div (h 0, -60), and the edge arrow with h 3000
(delayed past the record); time cursors placed at the record's rising crossings land on the trace's crossings within
a pixel, and their dT is one period; the record map's start, span and trigger. Roll after a wrap: the trace across
the ring's end from the left edge with no column missing, no map, and the record read across the ring's end without a
step. The generator at boot: OPEN bit 4 written, then `gen_init`'s `90`, `B8`, `54`,
`5B`, `56`; off: DAC `2000`, E6 high, `54` and `56` at their codes. On, as it stands and after a lock shut the group: E6 low,
the DAC's pins playing the sine table for 256 clocks; a square loaded while shut is played after the next opening. `test_gw_groups_<mask>` builds the bench masks 0, `06`
and `1E`: only those groups opened, and no FE_ATT write without bit 3 (step 5 adds `02` and `0E`, and the generator's
output reported off when its group can't open).

## Measurements and the features only ours has (step 5)

- **Measurements** (`measure`) from the MEAS words of the last shown pass, read between two equal MEAS_SEQ reads (3
  tries), in stock's units of `struct scope_meas` so `oscfmt.c`, the screen and SCPI are unchanged: maximum, minimum
  and mean as screen counts (the position added), the RMS of the values about the position, the swing as `vamp` (ours
  has no top and base), periods and widths in points at `rate_hz` the points' rate (a peak point is a pair of values;
  past 32,767 points both are counted in 2^j points), widths as up to 40 averaged events, `scr_hz` from the points'
  period. A high-resolution word counts as `nsum / 2^shift` of a count. `poll` gives CH1's maximum and minimum
  likewise, as stock's `62`/`63`.
- **Counters:** each channel's EDGES and CLOCKS read between equal SEQ reads, as `gate_cycles`/`gate_ticks` (an exact
  reciprocal count, so `oscfmt` shows CLEAN), held while stopped as stock's. FREQ_GATE is two screens' time within
  100-500 ms (written on a change only), so the clocks stay below `SCOPE_GATE_TIMEOUT`.
- **600 points** (`screen`) from POINTS when the record shows (TRACE_CTRL bit 6) and the values are 8-bit (POINTS
  gives top bytes: a sum's top byte is not a count); else the record readout as before.
- **Auto Setup** runs (`scope_hw.autoset` true). On an open input it steps down to 50 and 10 mV and back, each
  attenuator crossed at most twice, and ends "no signal"; a 200 kHz 1.6 Vpp sine ends at 500 mV/div and 1 us/div.
- **Record length** (Acquire > Record, `ACQ:MDEPth`): 4K, 8K (the default), 16K, 32K, 64K values a channel at the
  timebase's own rate, so a longer record reaches further either side of the screen; the format caps it: two channels
  32768 (in peak 16,384 pairs, two words each), high resolution 32768 with one channel and 16384 with two. `scope.c`'s
  horizontal limits and the stopped pan follow the backend's `depth()` (the stored record's while stopped); `ACQ:MDEP`
  and its `?` the next capture's (`capture_depth`, `scope_depth_format`), as OpenOSC's configuration. `deep_read_at`
  reads it in pieces of 8000; WAV:DATA?, WAV:FRAM? and WAV:ENV? stream a window longer than the record buffer in
  pieces under the lease, each piece read behind the last (a first piece that fails answers `NAN` and `-230`, a later
  one goes out as 128s with `-230` queued; the lease's 2 s idle limit is 10 s while a block is owed); WAV:MEAS?
  measures a window's first 8000 values, Span Record the 8000 the screen shows (`deep_shown_first`). `SYST:CAP?`
  gives `REC=65536`.
- **A capture past half the ring** (more than 16,384 words: 64K one channel, 32K two, high resolution's 32K and 16K)
  writes over the record shown, and so does any capture after such a record: the gateware drops its record as the
  capture begins (`acquire.v`), and the backend does too (`begin`: `rec.ok` false), so no readout, screen readout or
  view takes a half-written record. With no record at all (one dropped so and a setup restarting the capture, or the
  first capture after a kind change out of roll) any capture counts as such, so a Stop waits there too. Nothing waits
  for such a capture in the main loop (owner, 2026-12-19): a Stop marks itself
  waiting (`stop_soon`, `scope_info.stopping`, the state READY, which the screen shows as `WAIT`, as for a Single armed)
  and the capture under way finishes, however long (64K one channel from 10 ms/div, 32K two from 20 ms/div run past 1
  s), its record ends the run in `poll` and is shown; the screen says why it waits (`Waiting for trigger: Stop again to
  end` armed past its time, else `Waiting for capture: ...`), and in Single that record counts as the Single's
  (`singles`, so Save on Single fires). A second Stop stops at once, with no record if none was complete (logged). A
  Stop waits also for a capture past its time: armed (`busy_ms` `UINT32_MAX`, Normal or Single with nothing to trigger
  on: the second Stop ends it) or after a late trigger (owner, 2026-12-19,
  reversing that day's stop at once, which dropped a capture triggered 30 ms into a 13 ms one 0.5 ms after its trigger).
  `busy_ms` reads the capture's state: after the trigger the post-trigger words' time left (from the poll that first saw
  it), armed past `fresh_ms` not known, else `fresh_ms` from its start. A setup meanwhile keeps the waiting Stop for its
  own capture; one that rolls, an attenuator change or a refused capture stops at once. A change of acquisition mode, a
  screen change (`scope_stop_now`) don't wait: their record isn't wanted, and the scope comes back stopped (`modes.c`);
  Auto Setup ending on a scope stopped or stopping stops at once too (provisional, 2026-12-19: chosen for the owner, to
  confirm). A pause is refused while such a capture runs (`busy_ms`) or a Stop waits; a record read then
  (`deep_read_at`) answers -1 and touches nothing, since a restore would restart the capture, and the decoder's tick
  skips; running, the tick also waits `fresh_ms` from the last setup, as the lease does, or a record longer than its 500
  ms (a kind other than Edge at 100 ms/div and slower) never completed. The record lease waits for such a capture before
  pausing, servicing USART0, within its own 1 s, else answers no data (`docs/scpi.md` "One record"), at once while a
  Stop waits; a lease whose pause finds no record lets the scope run on (`has_record`).
- **High resolution** (Acquire > Mode Hi-res, `ACQ:TYPE HRESolution`, Rigol's name: OpenOSC has none): from DIV 2,
  one channel a sum of DIV samples a value, two channels of 2 x DIV samples at half the rate (A's word, then B's), the
  shift the smallest that fits 256 samples; the firmware divides each sum to a count, rounded. Peak and high
  resolution are one setting, so never both.
- **Under stock** nothing changes: the Record row and Hi-res are not offered (the menu shows stock's rows), `ACQ:TYPE
  HRES` and an `ACQ:MDEP` other than 8000 are refused, `regtrace --fpga-only` and the `ui_preview` PNGs are identical.
  The settings record grows by an 8-byte block (offset 136, its own check; zeros are 8K and Sample), so an older build
  or a unit on stock's gateware keeps the rest. A stored Hi-res or length past 8K is kept there under stock, not applied
  and not saved back as Sample and 8K, so a fall back to stock's gateware loses neither (provisional, 2026-12-18: chosen
  for the owner, to confirm; `settings_acq_keep`); a mode picked under stock drops the Hi-res for good (Sample, Peak,
  Sample stores Sample: `test_settings_acq`, through `settings.c` on the real `scope.c`).
- **The review of 567555df** (fixed here): a Stop before a new setup's first record showed the old record under the
  new timebase's rate, label and pan (`window`, `display`'s new `rate_hz` and `scope.c`'s `capture_note` now take the
  record's own timebase and channel set, through the backend's `shown`); a capture completing during a new setup's or a
  trigger change's writes was shown but not taken (now CMD_STOP first); an attenuator change ended a Single with a
  record from the old range (now kept running for one at the new); another map's zero format divided by zero; a
  masked build's generator reported ON (now off, with a log line). Stock's Single has the same attenuator race
  (`scope.c` notes the new range as the record's); fixing it would change stock's writes, so it stays.
- **The review of 316c12f7 and 496dfd22** (fixed here): a record read refused while such a capture ran restored with
  a full setup, restarting it, so with the decoder's 500 ms tick a capture longer than that never completed and a
  waiting Stop never ended; a screen change during a waiting Stop came back running, and so did a change of
  acquisition mode (its restart dropped the Stop), Auto Setup and self calibration (they took the scope as running);
  a read during a waiting Stop waited up to 1 s for nothing (now `NAN` at once).
- **The review of 87afb7f9 and 1ae19d28** (fixed here): a lease taken with no record held the pause for good (64K
  Normal, the signal gone: every answer `NAN`, the scope paused while a host polled, still after the signal came back);
  Stop and the lease's pause blocked the main loop up to 1 s (the beeper and USART0's ring not serviced) and a capture
  over 1 s left no record (now the waiting Stop above); with the trace layer off (a Single armed) the slots' references
  vanished (now the MCU draws them all, "References"); Span Record kept the 8000 read before a pan; a stored Hi-res came
  back under stock after Sample, Peak, Sample (now given up once another mode is collected, `settings.c`).
- **The review of 79f912d3** (fixed here): a Stop or pause during a capture past half the ring read a record partly
  from the new capture (64K at DIV 25 paused 3 ms in: 14,995 of 65,536 values; now waited for, above); `ACQ:MDEP`
  judged a new length by the stored record's (now the next capture's); a rolling record past 8K read every piece as
  the newest 8000 (now each from its place: the newest less the length, plus `first`); WAV:FRAM?, WAV:ENV? and a first
  WAV:DATA? described the record before a setting (now the lease is taken first, as PRE?'s); a flat input showed
  rise and fall times (widths now gated on `SF_MIN_SWING` with the period); a host's stall over 2 s mid-stream gave
  128s silently (now 10 s, then `-230`).

Tests (`test_gw_meas`): a sine and a 30 % square on two channels at 5 us/div, every reading against the record read
back (max, min within a count, mean within 0.05, RMS within 0.5 %, periods to half a point, a sine's 10-90 % rise time,
the square's width, duty and rise), CH1's poll maximum and minimum, POINTS' envelope; an open input; FREQ_GATE at five
timebases, both counters exact to the clock and held when stopped; a 50 us/div period at the points' rate; Auto Setup
on an open input (from a negative pulse trigger, given back, also on a cancel) and on a sine (from a 1 ms timeout:
ending on Edge, rising, triggered); a 64K record read in pieces equal to the stream, panned 25,000 values from the centre,
two channels capped at 32768, the screen's 8000 about the panned centre; 3 ms into a 64K capture at 100 us/div a pause
refused and a Stop returning at once, waiting (READY) and stopping with the capture's record equal to the stream, the
same for a two-channel 32K one, in Normal with the signal gone a Stop still waiting after 30 ms and a second one
stopping at once without a record, then armed past its time and triggered at 30 ms, a Stop 0.5 ms after the trigger
waiting 5-15 ms and ending with that record (the trigger at its middle, the sine after it), a mode change and
`scope_stop_now` without a wait; reads every 5 ms during a 64K capture at 100 us/div refused while it completes, and while a Stop
waits, which then ends with its record; Auto Setup over a waiting Stop ending stopped;
a 64K roll read in pieces without a step, pieces 0 and 8000
different; an open input without widths or edge times; high resolution's one- and two-channel records equal to the
summed stream, its measurements in counts, the shift at 1 ms/div. `test_gw_scpi` runs `zoyi_scpi.c` on the harness:
ACQ:MDEP raised and refused with an 8K record shown, `?` the configured length; WAV:FRAM? after a timebase change and
WAV:DATA? after a length change with the new record's rate and length; WAV:DATA? of a 64K record while running equal to
the stream (the lease waiting for the capture under way); 64K in Normal with the signal gone, WAV:DATA? and WAV:SEQ?
asked again and again answering NAN with the scope never paused, the block again once the signal is back; a second
STOP leaving no record, then RUN at 8K with no signal: NAN, nothing held; WAV:DATA? during a waiting Stop `NAN` at
once, the Stop's record once stopped. `test_scope_hw` puts a 64K capture at 10
ms/div on a fake ACQ_STATUS: a Stop returns at once and still waits 1.5 s later, the record taken when it completes;
record reads 500 ms apart during it and during a waiting Stop refused without a restart (`deepread.c`), Peak
chosen while a Stop waits; in Normal armed past its time a Stop waiting and a second dropping the capture, and
triggered late the post-trigger time left (half the record's) and the Stop ending with its record. `test_modes` runs `modes.c` over
the same fake: a screen change during a waiting Stop, by the Mode key or `modes_set`, comes back stopped.
`test_scope_ui`: no decode while such a capture runs or a Stop waits, nor before `fresh_ms` after a setup (Pulse at
100 ms/div); the waiting Stop's two messages. `test_scope_hw` also: a Single armed past its time, the record after the
Stop counted as the Single's; a restart at 8K after a 64K capture dropped the record, and Pulse after roll, each Stop
waiting for its record.
`test_zoyi_scpi` streams 32K records through WAV:DATA? and WAV:FRAM?,
a 3 s stall mid-block (the record kept) and an 11 s one (128s and `-230`), a failed first piece (`NAN`), and checks
ACQ:MDEP; `test_record` the new settings block and what stock keeps of it; `test_scope_hw` stock's `display` and
`fresh_ms` against the arithmetic they replaced (580 cases).

**Left after step 5:** the decoders and CSV saves still take a deeper record's first 8000 values (a rolling one's oldest; a reference takes the screen readout, "References" above), a
known limit the user guide states: each places its results by sample from the record's start,
so taking the screen's 8000 needs its own offset; a Stop before a new setup's first record keeps the old record's
horizontal position for the pan (`sc.cap.h`; its timebase and channel set are now the record's); a lost PLL lock
(which resets the whole core, `AA`'s write too) is not noticed. Gateware needs found: **TRACE_GAIN's 8.8 bits** (at
most 255.996) can't scale a stopped high-resolution record zoomed in V/div more than `nsum / 2^shift` times, the
samples a count holds: 2 at 10 us/div with one channel, 5 at 20 us/div, 4 and 10 with two; the trace is then drawn
flattened (`view_write` clamps it). The gain wants more bits or a shift of its own.

## Trigger kinds and holdoff

Our gateware's trigger kinds (`docs/gateware-registers.md` "Trigger kinds") and holdoff, through `scope.h`:

- **Settings** (`struct scope_trigger`): the kind (Edge, Pulse, Runt, Window, Slope, Timeout, Nth edge), OpenOSC's time
  condition (Greater, Less, Inside, Outside, Any: strict, `t > lower`, `t < upper`) with its lower and upper time (1 ns
  to 1 s, OpenOSC's defaults 1 us and 10 us), the second level (runt, window, slope; at the probe tip as the first, kept
  to whole counts within the screen), the Nth edge's N (1-65535, default 2) and holdoff (0 off, up to 1 s). The edge
  setting is each kind's direction: a pulse's or runt's polarity, the window's enter or exit, the slope's way, the level
  Timeout waits in. Timeout's time and the Nth edge's idle time are the lower time. Our runt has no width condition: the
  condition is ignored for it and its page has no When or times (provisional, 2026-12-19: chosen for the owner, to
  confirm; SCPI: `docs/scpi.md`).
- **Counts** (`scope_hw_fh.c` `write_kind`, at each capture's start and each trigger change): the times in the
  trigger's samples, 8 ns, 4 ns interleaved (`scope_trig_step_ns`), whatever DIV is. A strict condition takes the
  sample past the time (`t > lower`: T1 = lower / step + 1, as w >= T1), a strict upper the time rounded up (`t <
  upper`: T1 = ceil(upper / step), as w < T1); holdoff is rounded up. So a timebase change that turns interleave on
  or off rewrites them (1 us: 126 samples at 8 ns, 251 at 4). Inside and Outside take the two limits in either order,
  the smaller as the lower, as OpenOSC sorts them (`trigger_qualifier.cpp`).
- **Auto** triggers by itself after one screen's time (at least 100 ms) plus what a real trigger of the kind needs
  from the arming: the limit the condition uses (the larger of the two for Inside and Outside, none for Any), the
  timeout's or idle time, and the holdoff (`write_wait`, ACQ_WAIT; a record lease's `fresh_ms` with it). Without that
  a 30 ms timeout never showed a real trigger in Auto (review of 3b7d0776).
- **Roll:** with a kind other than Edge the slow timebases that would roll take triggered records instead, as OpenOSC's
  (`rolling()` in `request.hpp`); Edge rolls as before (provisional, 2026-12-19: chosen for the owner, to confirm). A
  kind change that turns roll on or off is a full setup, as a roll mode change.
- **Auto Setup** measures with Edge: from another kind it sets Edge, rising (OpenOSC's `auto_setup.cpp`), keeps it when
  it succeeds and gives the kind and its direction back on a cancel or without a signal.
- **Stock** has Edge alone (`scope_hw.trig_kinds` false): `scope.c` refuses the other kinds, the condition, the
  times, N, the second level and a holdoff other than 0; the Trigger page keeps stock's eight rows and
  `regtrace --fpga-only` is identical. The settings record grows by a 24-byte block (offset 144, its own check, zeros
  Edge and holdoff off); under stock a stored block is not applied and is written back as it was, so a fall back to
  stock's gateware loses none of it (as for Hi-res).
- **UI:** under ours the Trigger page starts with Type and shows only the kind's rows (`ui_trig_rows`), Holdoff
  before Force trigger; Lower and Upper are greyed where the condition doesn't use them and step by the trigger's
  sample, up to 1 s as over SCPI. The top bar shows the kind's glyph in place of the edge's (`kind_icon`), and a
  hollow second marker shows the second level. A kind set by a host while a number editor is open on the page leaves
  its rows until the editor closes; then the page keeps the same setting's row where the new kind has it. Up and Down move the first level, OpenOSC's primary one; the second is set in the menu or
  over SCPI (`TRIG:LEV:LOW`/`HIGH`, `docs/scpi.md`).

Tests: `test_gw_trig` on the harness, two channels at 5 us/div: each kind fires on a stream that should fire it and
not on one that shouldn't (edge; pulse over 1 us, under 300 ns, inside 400 ns to 1 us, the record's pulse as wide;
runt, window, slope between two levels; timeout 2 us, the record high that long up to the trigger; the third edge
after 2 us without one), and each the other way (a low pulse, a runt downwards, leaving the window, a falling slope
told from a slow rising one, a level held low, the third falling edge); widths at the limits at 8 ns and at 4 ns (one
channel interleaved), both polarities: over 1 us not at 125 or 250 samples, at 126 or 251; under 300 ns at 37 or 74,
not at 38 or 75; Outside and Inside with the limits in order and swapped, Any; holdoff of 10 us and 3 us on pulses
coded by width, the trigger taken the first counted one from the arming at three skews; T1, T2 and HOLD at 8 ns, then
4 ns with one channel at 200 ns/div, and back; roll at 100 ms/div off with Pulse and on again with Edge; ACQ_WAIT for
each condition, the Nth edge and holdoff, and in Auto a 30 ms timeout on a level that rises 80 ms after the arming
triggering for real at 110 ms. `test_gw_settings` (`test_settings_acq.c` on the harness): a stored runt applied into
the registers and collected back byte for byte, every field changed and stored, the defaults stored as zeros.
`test_gw_meas` Auto Setup from other kinds, `test_scope_ui` the rows under an open editor, `test_zoyi_scpi` the
commands' round trips, ten-digit times, the runt's conflict, the band judged in counts and stock's refusals,
`test_record` the block, `test_settings_acq` stock keeping a stored Runt and holdoff through two saves, `test_ui` the
rows of each kind and their 1 s limit.

**The review of 3b7d0776 and 5bedc87a** (fixed here): a Stop dropped a capture whose trigger came after its own time
(`busy_ms` judged by elapsed time alone; now by its state, above); Auto Setup kept the kind, so a qualified kind it
never fires left Auto's own trigger drawing; Inside and Outside with the lower limit above the upper never fired;
`TRIG:WHEN` was taken for Runt, which has no width condition; Auto's own trigger came before a long limit's real
one; time replies had 7 digits (100,000,008 ns read 0.1 s); the menu's times stopped short of 1 s; a host's kind
change moved an open editor to another row; `TRIG:LEV:LOW`/`HIGH` judged the order before rounding to counts.

**The review of c322ef60 and 3263b87e** (fixed here): `TRIG:MODE RUNT` answered `-221` at the default condition
(now always taken; only `TRIG:WHEN` other than `ANY` while Runt is set is `-221`); a power-off during Auto Setup
stored its temporary trigger (now cancelled first, as self calibration); the first Stop on an armed capture showed
nothing (now a message) and its record didn't count as the Single's; a restart after the record was dropped, and the
first capture out of roll, let a Stop stop at once with no record; the decoder's tick restarted a slow kind's every
record; `run.py` dropped a Verilator build's timeout message when its last lines held a `%` line, keyed builds by a
failed `--version` and didn't name the bench that hung (`tests/test_gw_run.py`).
