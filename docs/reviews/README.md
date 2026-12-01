# Reviews

One row per review. Each review file states at its top which commit(s) it read.

**Rule:** every review records the commit(s) it read, and the next review of that kind covers only
`git diff <recorded commit>..HEAD` plus a re-check of the findings still open in the previous one.

| Date | Kind | Commit reviewed | File |
|---|---|---|---|
| 2026-11-30 | Codebase (architecture, size, tests, bugs, docs) | Hardware-OpenScopemeter `9f322f26d8b36a286fd03bc7d306578b82c3da0e`; Tools-Bench `9130a89b20fb5e5bb751be8e4f044636e3199108` (host side) | [2026-11-30-codebase.md](2026-11-30-codebase.md) |
| 2026-11-30 | OpenOSC pull requests and issues | OpenOSC main `b6f90b3`, then the delta to `2ada125` (the file's "Read at" lines) | [../openosc-prs-issues.md](../openosc-prs-issues.md) |
| 2026-11-30 | OpenOSC user interface comparison | OpenOSC main `83af8b8` (the file's "Read at" line) | [../ui-openosc-compare.md](../ui-openosc-compare.md) |
