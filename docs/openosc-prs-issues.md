# OpenOSC pull requests and issues: what they mean for OpenScopemeter

Read 2026-11-30 with `gh api` against bve/OpenOSC (GPL-3.0): all 40 pull requests (37 closed, 3 open; 21 merged
into main, the rest ported by the maintainer or declined) and all 196 issues (170 closed, 26 open), with every
comment and review comment fetched; PR file lists for the large ones. Roughly 100 items were read in detail, the
rest by title and first comments. No scope was touched and no OpenOSC code was copied: everything below is our own wording of
behaviour, with its issue or PR number. Companion to [ui-openosc-compare.md](ui-openosc-compare.md) (UI and keys,
from their README, wiki and code), which this file extends with what their bug reports and reviews show.

**Hardware caveat.** OpenOSC targets the ZOYI ZT703S/ZT706S: an STM32H7B0 that samples the ADC itself (software
trigger, software renderer, 64K-512K records), plus a separate multimeter controller on a UART. The HDS25S has a
FPGA that triggers, acquires and draws, and a different meter chip (U15). So most of their scope bugs (EXTI bus
stalls, sub-sample trigger placement, FFT, glow, records, USBTMC) cannot occur here. What carries over: the meter
chip's behaviour (a MCU-class DMM chip with a custom UART protocol, as U15 is), UI/key decisions that users
argued out, calibration practice, and some measurement arithmetic.

**Evidence labels.** *Verified*: merged code, a maintainer statement after testing on a ZT703S, or a measurement in
the thread. *Request*: a user proposal, whether or not it shipped. *Speculation*: marked as such. The maintainer
owns a ZT703S only; ZT706S fixes are "built, not run" and are not treated as verified.

## Summary

- **Nothing contradicts our hardware rules.** Two behaviours differ from ours (Auto Setup trigger channel, what the
  battery shows while charging); neither is wrong, but the first follows the owner's "same as OpenOSC" rule.
- **Most valuable for the work in progress:** the thermocouple design is already built and merged there (type K
  from DC mV, user-set cold junction, NIST ITS-90; PR #153 merged today, adding seven more types), and their calibration threads show what users trip over (zero changes Vrms not Vpp; ground check;
  channel gain match).
- **Two likely shared bugs, both cheap:** a "Level 50 %" that is a fraction of a code off 0 V (#55) and a false
  first reading when the meter chip changes range by itself (#151).
- **Settled UI details** that can be mirrored without further study: charge counter, auto-hold dead band, jack
  hints, bar-graph scale numbers, trend spans (10 s to 1 h), generator frequency steps on the 1-2-...-9 grid,
  more probe presets.
- **Process lesson:** every subjective layout change they merged drew "make it optional" demands and a revert
  (#185, #189); menus grew until a clean-up thread started (#201). Add options sparingly, and keep one menu
  principle (see Pitfalls).
- **Ecosystem worth knowing:** two host apps built on their SCPI extensions (zoyi_gui, desktop C++/MIT; openosc-panel,
  browser Web Serial/MIT), an ESP32-C3 companion in their tree (Wi-Fi/BLE SCPI, SWD over Wi-Fi), Rigol-style and XDM1041
  SCPI profiles so ngscopeclient works. Our SCPI is stock Owon names by decision; see item 16.

**Built, owner-approved 2026-11-30** (details in [user-guide.md](user-guide.md) and [internals.md](internals.md)): item 3 (Level 50 %
snaps to 0 V within half a count), item 4 (self-ranging false frame: `meterfmt_rangewatch`), item 5 (Auto Setup keeps the trigger channel), item 11 in part (probe 1000X; 20, 50, 200, 500 and 10000 not wanted), item 6 in part (the `~` mark only), item 8 in part (jack hint, trend span, auto-hold dead band), item 7 (generator frequency on the 1-2-...-9 grid; the owner asked for Up/Down in the editor, OpenOSC uses Left/Right on its card).

## Ranked actionable items

Effort: S under a day, M a few days, L a week or more. Confidence (Conf): H/M/L that the item applies and the
action is right, given the evidence label. "Ours" says what the code or docs do today.

| # | Item | Source | Ours now | Action | Eff | Conf |
|---|---|---|---|---|---|---|
| 1 | Thermocouple mode: design facts and review pitfalls | #52, #153, #183 | in progress | Checklist in note 1 | S (checks) | H |
| 2 | Self-calibration: what users trip over | #80, #142, #10, #101 | in progress | Checklist in note 2 | M | M |
| 3 | "Level 50 %" must snap to 0 V within half a code | #55 | `scope_keys.c` `level_midpoint` rounds the midpoint to a microvolt, no snap | Snap when `|mid| <= vdiv/50` | S | H |
| 4 | Drop the false first reading when the meter changes range itself | #151, #181 (open PR, reviewed twice) | `meter.c` `update_session` skips frames only after our own function or range change | Log U15 frames across an auto-range crossing; if the first frame is wrong, skip one frame after any range-index change | S-M | M |
| 5 | Auto Setup should keep the selected trigger channel | #22 | `autoset.c` picks the larger-signal channel as source | Keep the user's source unless it is off, flat or noise | S | M |
| 6 | Counter readout honesty (digits by reading count, `?`/`~` marks, fall-backs) | #25, #27, #171-#173 | `ctrfilter.c` agreement filter, no digit or uncertainty rule on screen | Mark unverified counter values; use the counter when the window holds too few periods | S-M | M |
| 7 | Generator frequency steps on the 1-2-...-9 x 10^n grid | #38 | Left/Right change shape; digit editor only | Adopt with the generator-card work | S | H |
| 8 | Meter details OpenOSC settled (charge counter, auto-hold dead band, jack hint, bar numbers, trend span, HOLD) | #132, #189, #218, #226, #134, #41 | none yet | Build per note 8 | S each | H |
| 9 | Meter silence recovery | #28, #3, #8 | `meter.c` shows STALLED/NO LINK, never restarts U15 | Optional: after a long silence, power-cycle U15 (off at least 1 s there) | S | L |
| 10 | Bode (frequency response) as a host tool | #72, #78, #122, #136, #137, #241 | not built | Host tool in Tools-Bench; note 10 | M-L | M |
| 11 | Probe presets 20, 50, 200, 500, 1000, 10000 | #97, #241, #37 | 1X/10X/100X | Add to the F1-hold picker and settings validation | S | H |
| 12 | Battery: trim, charging display, charger check | #107, #110, #158 | icon, 90 mV charge correction, bolt | Add gain/offset trim; keep ours; verify charger end voltage | S | M |
| 13 | Resistance and capacitance unit choice (kOhm not 0.670 MOhm; nF/uF break points) | #168 | units come straight from U15's prefix bits | Re-prefix in `meterfmt` | S | M |
| 14 | Hold/settings discoverability toasts and a hold-key table | #209, #145, #37 | toasts exist; no list of holds | One help row or usage tip | S | M |
| 15 | Wake on measurement | #169 | none | Optional; 10 % same-range rule, never in mV ranges | S | L |
| 16 | SCPI for desktop apps and ngscopeclient (frame, peak, envelope; Rigol profile) | #121, #91, #148, README | stock names, `:DEBug` and `:LOADer` | Low priority; note 16 | L | L |
| 17 | HOLD versus function keys | #202 | a function change ends HOLD (`meter.c` session reset) | Keep ours; recorded as a difference | - | H |
| 18 | Pan/zoom state indication | #111, #127, #129, #106 | horizontal position built | Check indicators and limits against these cases | S | M |

## Notes

### 1. Thermocouple mode (#52, #153, #183)

Verified on a ZT703S by the maintainer, except the other seven types (author's test, no reference thermometer).

- **Source and compensation.** The meter reads DC mV; software adds the cold-junction EMF and inverts NIST ITS-90.
  The ZT703S has **no sensor at the jack**, so the junction temperature is a user setting (menu, default 25.0 C,
  accepted -50..100 C) and the screen must say so. HDS25S: same situation unless U15's jack has a sensor, which
  nothing in `meter-chip-candidates.md` shows. Our DC mV range is 200 mV (`range_dcv`), and a type K couple needs
  -6.5..+55 mV, so it fits; resolution on that range decides the digit (0.01 mV is about 0.25 C): check it.
- **Type K as shipped (0.16.0, #52).** Polynomial and inversion over -270..1372 C, F4 cycles DC mV, AC mV, Type K,
  C/F switch, SCPI `CONF:TEMP`, `SYST:DMM:TEMP:CJUN`, `:UNIT`, readings in C. HOLD, REL, trend, min/max/avg work
  as for any function. **An open couple is not detected** (their own caveat): a floating mV input drifts, so say
  "no couple" only if U15 gives a usable cue (OL at the lowest range, for example).
- **Review findings on #153 to copy as test cases.** (a) At a 0 C junction, -6.441090 mV must invert to about
  -260 C (-259.999 in their host test); a first segment starting at -6.404 mV rejects it. (b) A manual junction of
  -45 C passed validation but failed conversion: validation and conversion windows must be the same. (c) SCPI must
  report which curve is selected (`SYST:DMM:TEMP:TYPE?`). (d) The session log must record the type, and a type
  change mid-session starts a new function. (e) Other types: Mosaic Industries' rational polynomials needed fixes
  (type B 250-700 C and type T 200-400 C coefficient), the junction EMF came from fits over -40..150 C (B from 0 C),
  and a conversion outside the valid junction window shows **no value**, with a tooltip saying why.
- **Support** (#183): three users want it; one makes thermocouples for work (K, J, T, N, R). Suggests K alone is
  the 90 % case, but the other types cost one table each.
- **Ours:** `docs/feature-wishlist.md` and `ui-openosc-compare.md` still say "no thermocouple input known"; update
  them when the mode lands. Where to put it: OpenOSC's F4 group cycles mV, mA and Type K; our F1 group (DC V, DC mV)
  is the nearest fit (DC mV then Type K). Keep the cold-junction input a number editor with C/F and the 25 C default.

### 2. Self-calibration (#80, #142, #10, #101)

Verified (maintainer reproductions and fixes on a ZT703S).

- **Zero fixes Vrms, not Vpp.** #80: two channels differed in Vpp after "hardware zero", "software zero" and
  "factory zero"; none touches gain. The cure was a gain page: a factory-gain display, a **match to other channel**
  step using one stable square wave on both inputs, and **swap probes** to cancel the probe/cable difference; the
  difference between channels fell from 0.47 % to 0.09 %, stored **per range**. Our routine (zero per range,
  interleave trim) leaves any CH1-CH2 gain difference as is: measure it once with Gen Out split to both inputs and
  say so in the doc even if it is not corrected. The same signal-source trick (a stable reference on both inputs,
  then the probes swapped) is what our loopback tests already do for the interleave image.
- **Ground check.** The wizard refused to run when the ADC mean was more than 40 codes from the expected zero, and
  the flag stuck after a gain run (#142: it kept saying "probe ground not connected" with a good ground). The fix:
  every run resets the check, and a **Retry ground** action takes a fresh reading. Our version: never keep a
  failure latched across runs; show the measured offset in counts next to the pass/fail.
- **Per-unit identity.** Their calibration files are keyed by a CRC of the factory record, and an old identity's
  files are archived when it changes (#10): calibration saved for another unit must not load. Ours lives in
  settings flash, never in Owon's record (`0x0807D000+`, untouched); keep a unit identity (serial or record CRC) in
  the record so a copied settings image cannot apply this unit's trims to another.
- **Factory record ambiguity (#10, merged as 0.9.0).** Some ZT703S units carry a short record (offsets and CRC, no
  gain words) that parses as a long one with a wrong gain; the maintainer found a CRC-valid long record that is also
  a valid short one and added an explicit override. Our unit's record is read for the interleave and positions
  only; if a second HDS25S ever shows a differently sized record, do not guess by length.
- **Interleave (#101).** Their interleave is "experimental", stock never enables it, and noise jumped when it
  switched on at 20 us/div; the fix was an Auto mode that interleaves only at the two fastest timebases with CH2
  off. HDS25S stock does run 250 MS/s on one channel, so ours is the stock mode with trims; no action beyond
  keeping the 5A trims per range (done).

### 3. Level 50 % off by a fraction of a code (#55)

Verified. On a signal centred on 0 V the midpoint of max and min landed a fraction of a code off zero; at 10 V/div a
code is a few hundred millivolts, so the level (kept in volts) walked off the grid at lower V/div. Fix: a midpoint
within half a code of the calibrated zero is exactly 0 V. Ours keeps the level in microvolts (correct) but rounds
the raw midpoint (`level_midpoint`), and 10 V/div (lifted today) makes the effect worse: one count is 0.4 mV at
10 mV/div, so 0.4 V at 10 V/div. Snap when `|mid|` is at most half a count (V/div / 50). Same issue's other asks
are already ours or settled: limits at the grid edge with a notice and the level returning when the range widens;
repeat acceleration up to 8x.

### 4. False reading at an automatic range change (#151, #181)

PR open (not merged, two maintainer reviews, hardware-tested by the author on a ZT703S: 20 range switches over
a 0.5-4.5 V sine). At an AUTO range switch the chip's first reading is 0 V or the old digits at the new scale
(23.03 V while stepping 2.2 to 4.5 V); the switching reading is sometimes flagged MANUAL (2 of 20), so the check
must judge by the reading before. Rules from review that matter for any filter: judge only numbers and overloads
(a `--.--` placeholder must pass through to hold and statistics), run it before the charge counter integrates, and
keep the raw stream raw for logs. Ours skips frames after our own function and range requests only; U15 changes
range by itself and we have not looked. Check with `meter_log`: sweep a 0.1-5 V ramp across the 2 V/20 V ranges and
look for a frame with the old count at the new range index. Their own #11/#64 notes: the chip's autorange also picks
too high a range from OL and toggling the function cures it (OEM firmware does the same), so do not chase it.

### 5. Auto Setup and the trigger channel (#22)

Verified fix (0.11.0). AUTO took its source from "the faster channel" and trigger-channel choice flipped to CH2
even with CH1 selected. They now set up on the trigger channel and move to the other one only when the trigger
channel is off, flat or only noise. Ours deliberately picks the larger signal as source (`autoset.c`, "the larger
channel is the trigger source"). Reason to switch: it is what users complained about and the owner's rule is to
follow OpenOSC; reason to keep: our survey already handles empty channels. Decide with the owner; the change is
the source choice plus its test. Related, same fix list: AUTO restores the starting acquisition when cancelled,
including a held record (ours restores V/div, timebase, sweep).

### 6. Counter readouts (#25, #27, #171-#173)

Verified (merged 0.13.0 and 0.22.0 pre-release, ZT703S). Their counter overlay rules: the last digit at the decade
of max(2 Hz, 1.4 ppm) divided by the square root of N settled readings, at most 7 digits, 10 % hysteresis; an
uncertain reading shows 3 digits and `?`; a value that is not clean carries `~`. Fall-backs: when the screen window
holds fewer than four periods the counter's frequency fills in (marked `CNT`), and when the comparator counts no
edges on a small fast sine the record's own frequency is shown with `~`. Resolution of the gate counter is about
1 edge per window (roughly 2 Hz) whatever the frequency, so slow signals need reciprocal timing (their `timed
edges` option, CH1 only). Ours: the agreement filter exists (`ctrfilter.c`) and the screen readout already takes the
screen's period when counter and screen disagree; what is missing is any statement of confidence on screen. Cheap:
show `~` when the filter's winning group is small or the pair is unverified, and the screen's own value when the
window is too short. Slow-signal reciprocal counting: unknown whether our FPGA counter registers allow it.

### 7. Generator steps (#38)

Verified fix (0.13.6). Stepping by a tenth of the value was not reversible (1 kHz, 1.1 kHz, 990 Hz, 1.089 kHz...);
now Left/Right walk the 1, 2, ... 9 x 10^n grid, a step back returns to the same value, an off-grid value moves to its
nearest neighbour, exact values go through the editor. The UART baud got the same treatment (three-digit rates
including the standard ones). Also: some fractional frequencies were refused for a 32-bit divider fraction; they now
round the rate to about 1e-9 first. Ours has not built generator stepping yet (`ui-openosc-compare.md` section 7):
use the grid from the start. Check our DDS word calculation for the same fractional refusal at odd frequencies.

### 8. Meter details they settled

| Detail | Source | Notes for us |
|---|---|---|
| Charge counter | #132, shipped 0.21.10 | Signed mAh/Ah beside the range in DC A and DC mA; keeps the total across range changes; resets on function change or entering the meter; missing readings pause it; HOLD and REL keep it running from live readings |
| Auto-hold dead band | #189, shipped 0.22.3 | After a value is held, an input falling to zero must not trigger a new capture: dead band (setting, per function), waits for a new stable non-zero signal |
| Statistics survive OL | #218, fixed 7bc4f53 | Min/max/avg stay visible during OL and resume, including across auto-range; the Statistics view shows the live reading above them. **Ours already does this** (`meterfmt_session_feed` returns before updating on OL) |
| Jack hint | #41, #202, #226 | `COM+V`, `COM+mA`, `COM+10A` beside the reading; the maintainer's answer to a "dangerous" function change was this text (current shunt only on the A jacks). Ours: red CURRENT band only |
| Bar graph scale | #134, #139 | Scale numbers follow the active range (2.5 V range: 0, 0.5 ... 2.5); the debate ended with notches, numbers without the unit, bigger end notches; optional |
| Trend | #226, #239, #152 (open) | Fixed window selectable 10 s to 1 h, fills from the right, dashed min and max, grid at round values, break marks at HOLD and at OL, units per division printed; Omega not "Ohm" |
| Leading zeros | #159, #157 | Removed on screen only; logs keep the chip's text |
| AVG digits | #5 | Round min/max/avg to the displayed resolution, no negative zero |
| Capacitance scale | #2 | Cap is a 9,999-count function: dial and bar scale must say so |
| Function memory | #204, #228, #236 | Default off: leaving V for the resistance group gives Resistance, not the last member; an option (default off) remembers per group. Same as ours (F3 cycles from Res) |

### 9. U15 silence and restart (#28, #3, #8)

Their meter chip froze on some units ("command was not confirmed", the screen locked). The merged fix: a silence
watchdog power-cycles the chip and restarts its UART, with **at least 1 s off** between power cycles, plus
`SYST:DMM:PACK?` to read the newest raw packet. U15 differs (500 ms off/on is stock's own, and the keep-alive logic
is ours), and we have not seen a freeze, so this is a safety net, not a bug fix: `meter.c` reports `NO LINK` after
2 s without frames and waits for the owner. If the owner has ever had to power-cycle the scope to recover the meter
(`AGENTS.md`, the `0xCC` note says it once did), add the restart. Also from #3: the generator link on the 706S
re-sent its last state after a NO ACK; ours has no such link.

### 10. Bode as a host tool (#72 and the Bode issues)

Verified (0.18.0, ZT703S): the generator sweeps a sine on a log grid with a settle time per point, both channels are
read at the drive frequency (CH1 as live reference, so source roll-off divides out), gain in dB and phase from
CH2 minus CH1, 1/3/10 averages, A/B cursors with a delta, a results table (peak, both -3 dB points, bandwidth,
margins), CSV. Pitfalls they hit and fixed: a DAC underrun mid-sweep (retry the point once; a second ends the
sweep keeping the points so far, #78); -3 dB markers missing for band-pass and notch (search both crossings around
the peak or notch, #122); labels: `fc` for low/high-pass, `f1`/`f2`/`f0` for band responses (#137, #136); a notch
bottom with the output below the noise needs `--` in the phase cell (#136); **relays chatter if DC coupling lets the
range change mid-sweep** (#241 comment: relays switched rapidly from 7.4 kHz until the sweep ended; AC coupling
cured it), which matters for us since the attenuator relay pulses at 200/500 mV (`AGENTS.md`): fix V/div for the whole
sweep. HDS25S advantages: sine to 25 MHz (flat within 0.5 dB to 10 MHz), generator locked to the ADC clock so
phase is coherent. Needs both channels' sample records at the drive frequency: Tools-Bench `deepcheck.py` already reads the
8K record. A host tool (Goertzel per point) in Tools-Bench, not firmware.

### 11. Probe presets

#97/#37 (HT25 ignition probe, 10000:1) and #241 (20:1 and 200:1 attenuators, closed by a commit 21 minutes after it was opened)
ask for 20, 50, 200, 500, 1000, 10000. Need the picker, saved-setting validation (their stored limit was 1000), SCPI and
the V/div labels. Ours has 1X/10X/100X in software as stock. At 10000:1 the V/div label reaches 100 kV/div.

### 12. Battery (#107, #110, #158, #104)

- #107: the displayed level drifted from a multimeter (4.2 V cell shown as 90 %); the fix was **battery gain and
  offset** settings, with the low-battery shutdown still on the factory scale. Already compare item 10; do it.
- #110: while charging the ZT703S shows `CHG` until the charger reports full, because the cell voltage follows the
  charger (up to 4.35 V on those units) and a percentage then means nothing. Ours shows a value corrected by 90 mV
  and a bolt. Ours: the reading sits 82-97 mV above the cell while charging, measured on the owner's meter
  (`docs/re/bringup-notes.md` section 9), a small effect on this charger; keep ours, but a percentage near full
  while PB0 is low is the part to distrust.
- #158 (hazard, not a bug): their charger holds the cell at 4.35 V, over a 4.20 V cell's rating. **One
  point of ours (cell 4.203 V on the owner's meter, USB connected, charge finished, 2026-11-29) suggests the HDS25S
  charger ends near 4.2 V; one reading is not a check: log a full charge before relying on it.**
- #104: auto power-off did not run on battery when the "external power" pin stayed high. Ours waits only while
  USB is configured or the generator is on (`main.c`), not on mere power: fine.

### 13. Units (#168)

Accepted into the 0.22.0 pre-release: resistance 0-999.99 ohm, 1-999.99 kohm, then Mohm (670 kohm not 0.670 Mohm); capacitance below
1 nF in pF, 1 nF to 1 uF in nF, above in uF including mF (22 mF as 22000 uF), digits following the real resolution.
Ours shows what the chip's unit bits say (`decode_unit`: kOHM/MOHM, nF/uF/mF, no pF). The HDS25S lowest cap range
is in nF so pF does not occur. Change is in `meterfmt` and the host tests only.

### 14. Discoverability and shortcut settings (#209, #145, #37, #103)

Users could not find the holds (hold MENU for Settings; F1 and F3 holds missing from the Scope shortcuts page).
Proposals: a usage tip when a panel opens, information rows for each hold, one README line. #145/#103 want a
configurable F1 and F4 hold; the maintainer shipped F4 configurable (cursor settings, measurements, acquisition,
record memory, interleave) and kept F1 as the probe picker. Ours: System opens Settings (no hold needed) and F1/F2/F3
holds are fixed. Cheap: a "Holds" help line in `user-guide.md` and a one-time toast. Not worth a configurable hold.

### 15. Wake on measurement (#169)

Shipped (Off, DMM, Scope, Both). DMM: a change of 10 % within the same range wakes the backlight and restarts the idle
timer; the thread warns about static charge on open mV and AC mV leads (disable there); scope: a genuine trigger
event. Ours has dim and auto-off only. Optional, small.

### 16. SCPI ecosystem (#121, #91, #214, README)

- Their desktop extensions: one-query frame (`WAVeform:FRAMe?` with preamble per channel), peak decimation (min and max
  per bucket so glitches survive), `ENVelope?` (whole record as min/max pairs), `MEASure? [SCReen|RECord]`, file
  commands, idle timeouts. Review findings worth copying if we add such commands: consecutive frame queries must
  advance in RUN; never read files from the background USB pump (FatFs not re-entrant: the equivalent for us is
  anything that touches the record buffer or frame while `uart_scpi_busy()`); keep the worst stack chain bounded.
  A one-query screenshot over BLE (20 s today) is where this would pay.
- #91: ngscopeclient (Rigol DS1100 driver) failed on USBTMC until large host read sizes were accepted; they ship
  Rigol and XDM1041 command profiles for it. Ours is raw bulk with stock Owon names and no class requests
  (`usb.c` `handle_setup`), so USBTMC items (#91, #219 clear timeouts, ngscopeclient) are N/A unless we add a class
  layer: deliberate, and `ui-openosc-compare.md` section 13 already keeps stock names.
- #214: their Wi-Fi SCPI and SWD ports accept any client; maintainer calls the risk low and keeps firmware update
  USB-only. Our BLE bridge has the same exposure model; keep updates behind a deliberate step (they are: `:LOADer`).
- #177 (open): a mode-switch command is lost if the port is closed right after the write (they reconnect USB on a
  mode switch). Ours does not re-enumerate on mode switch; no action.

### 17. HOLD and function keys (#202)

On their meter HOLD freezes the display and an F-key used to change the function behind it, which a user called
dangerous; the fix locks F1-F4 while HOLD is on. Ours ends HOLD when the function changes (`meter.c` resets the session
with the function), so nothing changes behind a frozen screen. Both are safe; ours leaves hold on a press that
changes function, theirs refuses. No change; recorded because a future "Hold modes" feature (compare item 8) must
decide again.

### 18. Pan and zoom state (#111, #127, #129, #106)

Bugs they fixed in the pan/zoom view that apply to any horizontal-position feature: a zoom that stays after Back with
no indicator, and the time/div card showing the zoomed span; a PAN indicator that stuck after returning to centre;
panning to the limit leaving the trigger mark half a division off when pretrigger was 50 %; "no record to move"
shown when no signal was present (misleading). Check the same four against `horizontal-position.md` once the
position is tested on the scope.

## Hardware facts (their meter chip, scope behaviour that may match ours)

All *verified* by the maintainer or a user measurement on ZT703S/706S unless marked.

| Fact | Source | Relation to U15 |
|---|---|---|
| Range key only steps upward and wraps; down takes up to 6 steps, 2.4 s | #66 | Same as ours (`meter.c` range seek steps until the frames match) |
| Chip reports about 3 readings a second | #126 | Ours: frame rate not stated in `internals.md`; the beep-lag argument applies |
| Test current for diode, continuity and the 250 ohm range is fixed by the chip, no command | #117 | Same assumption in our todo |
| Beeper belongs to the chip: no command for diode beeps; each range key command sounds a beep; a "pseudo beep" hack repeats HOLD (rejected as it breaks real HOLD) | #49, #66, #213 | Our todo already asks "when does the buzzer sound": expect the chip, never write `0xAB` |
| Capacitance range keys: behaviour differs by board revision (one unit steps 5 manual ranges, another stays Auto and drops the AUTO flag without setting MANU); a packet with neither flag is treated as manual | #11, #12 | Our `meterfmt` takes flags as they come; do not gate by function without a unit that proves it |
| No AC+DC at once, no diode-mode resistance, no extra data in frames | #54, #185 | Matches our single-function frames |
| Going from current straight to mV does not work; go via V | #140 (user advice) | Ours selects volts on leaving current; OK |
| Autorange picks a range too high after OL, in OEM firmware too; toggling function cures it | #64 | Do not implement a workaround |
| Chip needs a 1 s off time between power cycles on their board | #28 | Ours: 500 ms off/on (stock's) works |
| Only the voltage and current jacks matter for the shunt; the current shunt is across the A and mA jacks only | #202 | Same safety logic as `AGENTS.md` current rule |
| Stock Vpp comes from a median-filtered extrema pass; they report raw min/max instead | #199 | Ours: FPGA measurement registers as stock; no choice |
| ADC is 8-bit and the front end stops at 20 mV/div on ZT703S; below that is only digital zoom | #174 | HDS25S goes to 10 mV/div through stock's ranges (done 2026-11-30) |
| 1 kHz square on the probe-calibration jack when the generator is off | #32, #230 | HDS25S has no such jack; Gen Out is separate (compare doc, skip) |

## Pitfalls and process lessons

- **Optional or reverted.** The two most-argued merges (reading digit position/size, #185/#189; bar-graph scale with
  units, #134) were followed by "make it optional" and a user rolling back. Prefer a setting for any subjective
  layout change; prefer defaults that match the previous look.
- **Menu sprawl.** #201 (17 comments): ten settings in the wrong place, a Display page that holds scope settings,
  duplicated entries (cursors, trigger centre, view). Their maintainer offered "a default arrangement plus user
  edits" and the thread pushed back (complex to save and test). Our compare doc item 6 (contextual panels) is the
  same decision: write the placement rule down before adding settings.
- **Rejected on purpose.** Short-press power off (#118, #119): an accidental tap would switch the device off mid
  measurement. Hold-based diode beep (#213). Faster resistance readings and a 1 mA test current (#74, #117): chip.
  Wi-Fi authentication (#214): low risk.
- **Settings save policy.** Their fork saved only at power-off to spare NOR; the review objected that a crash or
  power loss then loses the session's changes (#25). Ours writes in quiet moments and at power-off (`AGENTS.md`):
  keep it.
- **Process.** Their maintainer replied with a reproduction and a version number on nearly every report, asked
  reporters for one named measurement (a SCPI query, a before/after), and closed requests that hardware cannot do
  with the reason. Our `todo.md` "needs the owner" list is the same idea.
- **Tests.** Host tests for the pure parts (PR #196, `pio test -e native`; 130 cases by 2026-11-30), a stack-budget
  check in CI, and layout pictures checked for clipped text (PR #231). Ours has host tests and `ui_preview`; a
  stack check exists in the linker script. Nothing missing.

## Not applicable (one line each)

- Scope software pipeline: sub-sample trigger placement (#34, #25), EXTI bus stalls (#33), DMA record patches,
  record sizes 64K-512K (#130, #131, #135, #138), interpolation, persistence, glow, density (#62, #85, #86),
  Auto HD/Peak (#215, #225), digital gain (#98), square grid (#223), sampling-rate profiles 200/280/360 MHz (#47, #101, #23).
  Reason: our FPGA draws and triggers; hardware differs.
- FFT, MATH and X-Y bugs (#17, #184, #191, #211, #224, #243, #244): we have none of them yet; recheck when built.
- Recovery and storage: factory USB update mode, ZTK files, FAT repair, Windows eject, NOR cache, screenshots and
  CSV files (#16, #84, #154, #147, #176, #188, #222, #238, #29, #100-#105, #161-#166, #186, #245). We have no file
  system and our own loader (`docs/loader-and-updates.md`).
- USBTMC and CDC details: clear timeouts (#219), large read sizes (#91), PC9 stuck high (#170), stalls on unplug
  (#35), mode-switch reconnect (#177, #149 is already our `:SYSTem:KEY`). Our USB is a bulk text pipe.
- Video, pulse, runt and rise/fall triggers (#82, #133, #237): the FPGA trigger word is edge only.
- RTC, clock and logging to files (#100, #144, #152): no RTC known on the HDS25S and no file system.
- Third channel from the multimeter (#120, #150, #180) and arbitrary waveform (#175, #203 sweep): too large and
  tied to their capture pipeline; a generator sweep would be a host loop on our side.
- ESP32-C3 companion (#214, README): ours is the BLE bridge in Tools-Bench `hds25s/firmware/ble_bridge`; their SWD-over-Wi-Fi
  needs SWD wiring we do not have inside the HDS25S.
- Translations, tooltips per kind, language packs, theme JSON (#108, TRANSLATING.md): out of scope.
- Retro-Go (OpenOSC-RetroGo), Panel and desktop-app feature requests: not our repo.
- Open ZT706S/ZT703S-specific items: external generator module NO ACK (#3), AC V.F.C. (#19), 20 MHz DAC cap (#128), 706S diode beep (#205, #213).

## Ecosystem and forks

Forks (28) are plain copies; the work worth knowing came through pull requests and linked projects:

- **vvzvlad** (fork pushed today): `SYSTem:KEY` (#149, merged, same as our `:SYSTem:KEY`), firmware update over SCPI
  (#148, merged, with whole-image check before replace and an identity check after), power-on start screen (#115),
  thermocouple types (#153), autorange transient (#151), trend record (#152), third channel (#150).
- **fletto2** (testing fork, tester feedback loop, 48 test builds): counter overlay, DMM freeze fixes, SCPI for desktop
  apps (#121), reciprocal counting, USB auto mode, remember-function option; desktop app
  [zoyi_gui](https://github.com/fletto2/zoyi_gui) (C++, MIT, 99 stars).
- **Fyfar**: web app [openosc-panel](https://github.com/Fyfar/openosc-panel) (TypeScript, MIT, Web Serial: scope,
  generator, Bode, meter, no backend). A model for a browser UI over our `:SYSTem:KEY` and screen reads.
- **Optic00**: host unit tests and CI (#195, #196), menu and FFT fixes. **nbritton**: an engineering review with size
  and static-check figures (#231, closed unmerged after a partial hardware check). **eljjc**, **hadi-syafiq**: DMM
  layout, trend, digits.
- **bve/OpenOSC-RetroGo**: a Retro-Go dual-boot build, unrelated.
- The maintainer offers to port to other devices only with the unit on his bench (README "Other devices").

## Sources

All at https://github.com/bve/OpenOSC (issues and pulls by number: `/issues/<n>`, `/pull/<n>`), read 2026-11-30:
#1-#8, #11-#13, #19, #22-#28, #32-#38, #41-#43, #49, #52, #54-#55, #60, #62, #64, #66, #72, #74, #78, #80, #91-#98,
#101, #104, #106-#107, #110-#111, #113, #115, #117-#119, #121-#123, #126-#129, #132, #134, #136-#137, #140, #142,
#144-#145, #148-#153, #156, #158-#159, #167-#173, #177, #181-#183, #185, #188-#190, #193, #199, #201-#209, #213-#215,
#218-#219, #222, #224, #226-#228, #230-#231, #234, #236, #238-#241, #245; the README ("Features", "Other devices");
the remaining items by title and first comment only.
