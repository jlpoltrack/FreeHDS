# Code reviews

Each full review of the repo's changes, newest last. A new review covers the commits after the last one's **Up to**
commit (`git log <up to>..HEAD`), and its row is added when its fixes are committed. Upstream (OpenOSC) reviews are
separate: [openosc-compare.md](openosc-compare.md) records the commit the next one starts at.

| Date | Reviewer | From (exclusive) | Up to | Fixes in | Notes |
|---|---|---|---|---|---|
| 2026-12-03 | Fable | not recorded | `a199dcb` | `a199dcb` | "two days' work": the meter logs, waveform CSVs, date and time, meter keys; its start was not written down (this file began 2026-12-04) |
| 2026-12-04 | Fable | `a199dcb` | `ddef7fa` | `c6cbdb3` | 4 bugs fixed (self calibration at a 50 Ω load, downgrade and back in the settings ring, the voltage warning on frames the meter leaves out, Amplitude of a flat record); Arb preview skips bands; docs; tests |

The hashes above are from before v0.15.0's squash; tag `pre-squash-20261204b` keeps them. The next review starts at
`c6cbdb3` (`git diff c6cbdb3 HEAD`): v0.15.0 holds the scope and generator screen work and the key light after it,
not reviewed yet.
