# Code reviews

Each full review of the repo's changes, newest last. A new review covers the commits after the last one's **Up to**
commit (`git log <up to>..HEAD`), and its row is added when its fixes are committed. Upstream (OpenOSC) reviews are
separate: [openosc-compare.md](openosc-compare.md) records the commit the next one starts at.

| Date | Reviewer | From (exclusive) | Up to | Fixes in | Notes |
|---|---|---|---|---|---|
| 2026-12-03 | Fable | not recorded | `a199dcb` | `a199dcb` | "two days' work": the meter logs, waveform CSVs, date and time, meter keys; its start was not written down (this file began 2026-12-04) |
| 2026-12-04 | Fable | `a199dcb` | `ddef7fa` | `c6cbdb3` | 4 bugs fixed (self calibration at a 50 Ω load, downgrade and back in the settings ring, the voltage warning on frames the meter leaves out, Amplitude of a flat record); Arb preview skips bands; docs; tests |
| 2026-12-04 | Fable | `c6cbdb3` | `v0.15.0` | `f4ad6ac` | top-bar readouts clipped; the strips doubled the scope's draw cost; the meter's key light stale while the screen may not draw; strips under menus; stale docs; nits (cursor tags, unused widgets, fractional generator frequency) |
| 2026-12-04 | Fable | `f4ad6ac` | `c74c2e0` | `926e717` | Nothing serious. `gfx_hdots` by words drew one dot past the range when it started on an odd column and ended on an even one (not reached by the strips or the generator preview; fixed, `test_hdots_reference`); the drive's label still `OPENHDS`; the hosted panel to be rebuilt before a scope says FreeHDS; `drawprof.py --heavy both` profiled the one-channel case; a panel check of the three names; docs. `gfx_text_halo` identical to the old code over 567k cases. Not done: respcheck nits, a reference test for `gfx_text_halo` |
| 2026-12-04 | Fable | `c74c2e0` | `0bde62a` | `v0.16.0` | Nothing serious. `table.bin` is 0x83C bytes (a doc fix had made it 0x838, the content without its checksum); `test_hdots_reference` skipped columns 285-319 and one diode check asserted nothing; `drawprof.py --heavy both` counted a wait as drawing; doc nits. Confirmed: IDATA1 is rank 1 = ch13 (PC3); the dotted-line test fails on the old code (1,056 cases); OL in V and mV still warns; loaders byte-identical to c74c2e0's |

The first two rows' hashes are from before v0.15.0's squash; tag `pre-squash-20261204b` keeps them. The next four (`c6cbdb3` is kept by that tag too) are from before v0.16.0's squash: tag `pre-squash-20261204c` keeps them.
