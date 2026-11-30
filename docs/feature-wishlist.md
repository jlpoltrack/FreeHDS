# HDS25S open firmware: feature wishlist

Status: idea list of 2026-11-29. For UI items the tables in [`ui-openosc-compare.md`](ui-openosc-compare.md) supersede
it; this file is kept for its feasibility labels and the non-UI ideas. Phase numbers refer to the historical plan.

Source: "New open source firmware for the Zoyi ZT-703S is amazing!", Adrian's Digital Basement ][, published
and transcribed 2026-11-29 (42:42), <https://www.youtube.com/watch?v=gU0FGii4Mjo>. Transcript (local Parakeet,
git-ignored): `AI-Transcribe/out/2026-11-29-new-open-source-firmware-for-the-zoyi-zt-703s-is-a-gU0FGii4Mjo/`.
The video demonstrates [OpenOSC](https://github.com/bve/OpenOSC) (v0.21.14 at the end) on the ZT-703S and ZT-706S
and the desktop app [zoyi_gui](https://github.com/fletto2/zoyi_gui).

What follows is what the video shows worth having on the HDS25S, judged against what we know of this hardware.
Feasibility uses four labels:

- **Stock bitstream**: fits Owon's FPGA design as mapped in [`fpga-registers.md`](re/fpga-registers.md); MCU work only.
- **Own FPGA**: needs the deferred design in [`fpga-own-design.md`](re/fpga-own-design.md).
- **Hardware limit**: no firmware can provide it on this board.
- **Unknown**: not yet known; the note says what would settle it.

Phases refer to [`plan-open-firmware.md`](plan-open-firmware.md). Timestamps are approximate (transcript
segments). *Likely* marks an inference.

## Scope

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| On-screen state for the active channel (probe, coupling, which control the arrows move) | 06:02 | Stock-style "which mode am I in" confusion is the video's main complaint | Stock bitstream: MCU frame holds menus and status bars | 7 |
| Single-channel interleave for twice the sample rate, with an "uncalibrated" warning | 09:56-10:29 | OpenOSC's interleave is wavy without calibration | Stock bitstream, already better: stock runs 250 MS/s with one channel (`14` = 2) and applies offset correction from the calibration record (`B2`/`B3`, `D0`). Keep it; expose it only if it can be turned off | 4, 5 |
| Selectable record length (OpenOSC 64K to 512K) | 09:18 | Deeper records for zoom and decode | Stock: 4000 or 8000 points only (`1A`). Own FPGA: about 32K per channel, 64K single. 512K: hardware limit (136 KB of block RAM, no external memory) | 4 / own FPGA |
| "Performance" menu: CPU overclock that raises the ADC rate (100 to 140 MS/s) | 08:46 | Shows the ceiling on the ZT | Hardware limit: the MXT2088 is a 100 MS/s part that stock already runs at 125 MHz; the GD32 is rated 120 MHz and doesn't clock the ADC. Don't copy | - |
| Trace rendering choice: sin(x)/x or linear | 11:01, 23:50 | Sine interpolation hides how few samples there are at fast timebases | Unknown: the FPGA draws traces, and its resampler takes an interpolation factor (`25`, 1-20×) but no type is known. Drawing traces from the MCU instead (over the key colour) is *likely* possible but costs frame rate | 3, 7 |
| Roll mode | 12:03, 24:23 | Slow signals | Stock bitstream (`26`, write position `3F`) | 4 |
| Persistence, averaging, phosphor-style intensity (desktop app) | 23:50 | Noisy and jittery signals | Averaging of screen reads in the MCU: stock bitstream, *likely* slow. Intensity-graded persistence: own FPGA | 7 / own FPGA |

## Trigger and acquisition

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| Trigger sweep (auto, normal, single) on one key, single capture on Hold | 06:33 | Frequent action buried in stock menus | Stock bitstream (`31` bits 13:12, run/stop `2D`, status `3C`/`3E`) | 4, 7 |
| Noise reject | 25:24, 35:52 | Fixed the jittery trigger in the demo | Stock bitstream, *likely*: the MCU writes both thresholds itself (lower = upper − 12), so a wider hysteresis is just a different lower level. Check on the loopback | 4 |
| Edge trigger rising and falling only; nothing advanced | 25:24 | The video names this as a limit | Same on stock (edge, DC/AC coupling). Pulse width, runt, window, timeout, nth edge, serial triggers: own FPGA | 4 / own FPGA |
| Peak detect | (not shown) | Glitches at slow timebases | Stock bitstream (`2B` = 1) | 4 |

## Measurements and analysis

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| Hardware frequency counter, separate from waveform measurements, with extra digits | 07:04-08:12, 23:19 | Owner-relevant: checking crystal frequencies; record-based frequency is coarse | Stock bitstream: counter registers `41`-`48` (cycles and gate length), static only so far. Resolution and accuracy to check against the 4000X and DMM6500 | 4, 7 |
| Measurement set per channel, over the full record or the visible screen | 11:32 | Choice between statistics over more data and what you see | Stock bitstream computes max, min, amplitude, periods, pulse widths, rise/fall, RMS and average (`62`-`F7`). Over which span is unknown; an MCU pass over the 8K deep read can do either | 4, 7 |
| Cursors driven directly from the scope screen, time and level, per channel | 06:33, 25:54 | Stock cursor menus are hard to use | Stock bitstream: MCU-drawn | 7 |
| Protocol decode (UART with auto baud, I2C, SPI, LIN, CAN), views: decode only, waveform with annotations, split, table, frame hex dump | 12:03-12:36, 32:10 | Two channels cover UART (TX and RX) and I2C (SCL, SDA); SPI only clock plus one data line, no chip select | Stock bitstream: decode in the MCU from the deep read (4K/8K samples, so short windows only: at ~10 samples per bit an 8K record holds about 90 UART bytes, or 8-10 I2C bytes); annotations on the trace only if the MCU can draw inside the waveform area (test with image 3), else a strip or table; OpenOSC's `src/decode` is portable. Deeper capture or serial triggers: own FPGA | 7 (new item) |
| FFT: window types, scale, remove DC, full-rate span, overlaid with the time view, FFT cursors | 13:07-14:13, 32:40 | Stock FFT is poor on the ZT; useful for noise and harmonics | Stock bitstream: FFT in the MCU (Cortex-M4F with FPU) on the deep read. *Likely* 2048-4096 points fixed-point within the 64 KB RAM budget | 7 |
| Bode plot (gain and phase table, recorded sweep and replay) | 31:37-32:10 | Filter and amplifier checks with no other gear | Stock bitstream, *likely*: the MCU steps the generator's DDS and reads FPGA amplitude per point (`B0`). Phase needs the two-channel record; only point-by-point sweeps | 6, 7 |
| Save raw and CSV captures, screenshots | 12:36 | Record evidence, share results | Stock bitstream: the deep read already serves CSV export; screenshots are read back from the FPGA (`A0`-`A5`). Saving to drive `1:` needs safe FAT writes (plan ground rule) | 8 |

## Meter

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| Large digits, optional seven-segment font, hide the slow bar graph | 14:44-16:21 | The video's most-wanted meter change | Stock bitstream: MCU UI only; readings come from U15's frames (measured, Tools-Bench `hds25s/docs/protocol.md`) | 6, 7 |
| Statistics (min, max, average) and a rolling trend graph | 15:50 | Drift and intermittent faults | Stock bitstream: MCU only | 7 |
| Relative and hold | 16:21 | Lead resistance, reading a probe point hands-free | Stock bitstream: MCU arithmetic (stock's `:DMM:REL` over USB is ignored, but in our firmware it's ours) | 6 |
| Logging to internal flash as CSV, and serial logging over USB | 16:21 | Long unattended logs without a PC | Stock bitstream; flash logging needs safe writes to drive `1:` (or a separate region of the data flash, *likely* safer), USB logging needs Phase 8 | 8 |
| Thermocouple input with °C/°F | 16:21-17:22 | Not in stock on the ZT | Built 2026-11-30 as software on DC mV (200 mV range): F1 °C, types K, J, T, E, cold junction from the MCU sensor plus offset or fixed; °C or °F; an open thermocouple is not detectable (`user-guide.md`) | 6 |
| Remember the last function across power-off | 03:21 | Small but appreciated | Stock bitstream: settings storage; must stay off the per-unit pages | 7 |
| Faster autorange, diode beep | 37:32-40:44 | The ZT-706 wins on meter chip speed | Hardware limit for the chip's own speed; *likely* stock's 500 ms delay per function key (`protocol.md`) can be trimmed | 6 |
| Meter and scope at the same time | 26:32 | The video says impossible on the ZT | Unknown: the HDS25S meter is a separate chip on USART1 with its own jacks, but stock switches the input path with PB pins and the FPGA meter bit (`AA`). Worth checking whether U15 keeps sending frames in scope mode | 6 |

## Generator

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| Generator in the same menu style as the other modes; optional removal from the Mode rotation | 17:54-18:26, 29:22, 36:24 | The presenter calls the fixed rotation a deal breaker | Stock bitstream: UI only | 7 |
| Generator status shown on the scope screen while it runs | 19:29 | Know what you are injecting | Stock bitstream: UI only | 7 |
| Waveforms with set amplitude and offset (the ZT-703's are fixed) | 18:58 | Already a stock HDS25S strength | Stock bitstream: DDS phase step (`80`-`82`), table (`84`), square engine, amplitude and offset DACs (`5B`, `54`, `56`). Output off by default (owner's rule) | 6 |
| Arbitrary waveforms | (not shown) | Custom stimuli | Stock bitstream: 8192 × 14-bit table upload | 6 |
| Sweep (for Bode) | 31:37 | Frequency response | Stock bitstream, *likely* stepped by the MCU. Smooth sweep, AM, FM, burst: own FPGA | 6 / own FPGA |

## UI and workflow

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| Real menus: toggles, pop-ups, arrows to step through values, hints at the bottom | 04:58-05:30, 28:10 | The core of the video: same hardware, usable at last | Stock bitstream: our 4-bpp renderer | 2, 7 |
| Themes and colours | 06:33, 15:20, 32:10 | Readability, preference | Stock bitstream within 16 palette entries (`C0`-`CD`); whether trace colours are in that palette is unknown | 2, 7 |
| Layout options (buttons top or bottom, status bar contents: sample rate, frame rate, battery percent) | 06:33, 35:52 | Personal fit | Stock bitstream; keep it modest for the flash budget. Battery percent needs Phase 1's ADC work | 1, 7 |
| Power settings: backlight and idle timeouts, auto power-off, power-key hold time; quick off with a save bar | 27:04-27:38 | Daily use | Stock bitstream; keep saves well under the 19 s watchdog | 1, 7 |

## Connectivity

| Feature | Video | Why it matters | Feasibility on the HDS25S | Phase |
|---|---|---|---|---|
| Full control over USB SCPI, open and scriptable | 21:39, 30:33 | Automated tests from Tools-Bench; the stock HDS25S SCPI is partial | Stock bitstream; keep stock's command set so `hds25s.py` still works and add the missing commands (screen switch, screenshot, REL) | 8 |
| Combined replies (waveform plus measurements in one call) for faster updates | 29:58 | Frame rate in a desktop viewer | Stock bitstream; USB full speed and an 8K record keep it modest | 8 |
| Desktop viewer with mouse zoom, pan and cursors | 22:13-26:32 | A large screen for repair work | Host side: could grow from `hds25s.py`; works over USB or the BLE bridge (text only, so screen points, not binary) | 8 |
| Install through a recovery stage that backs up factory files, shows calibration data and rolls back | 32:40-35:20 | Low-risk trial for other owners | Stock bitstream, with the plan's caveats: Owon's install path rewrites the per-unit pages, so use it once; Recovery must copy the unit's own stock app to drive `1:` first | 8 |

## Top priorities

1. **Usable menus and on-screen state** (Phase 7, stock bitstream): the reason the video exists.
2. **Hardware frequency counter with full digits** (Phases 4 and 7, stock bitstream): registers already mapped;
   needs a bench check of resolution.
3. **USB SCPI with full control, screenshots and combined replies** (Phase 8, stock bitstream): makes the scope
   scriptable from `hds25s.py` and a desktop viewer.
4. **FFT and protocol decode in the MCU on the 8K record** (Phase 7, stock bitstream): portable OpenOSC code;
   record depth beyond 8K needs the own FPGA.
5. **Meter screen with large digits, hold, relative, statistics and logging** (Phases 6-8, stock bitstream).

Also worth an early check: trigger noise reject through a wider hysteresis (Phase 4) and whether meter and scope
can run together (Phase 6).
