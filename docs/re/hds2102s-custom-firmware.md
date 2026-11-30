# dbscrN's HDS2102S custom firmware: what it tells us

Research only, 2026-11-30. Nothing was sent to the scope. Studied
[dbscrN/OWON-HDS2102S-Custom-Firmware](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware) at commit
`6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87` (2 commits, 2026-11-14 and 2026-11-18; 6 stars, no issues, no
discussions, no links to other repos). Links below are permalinks to that commit. Owon's code and bitstream stay
out of git: this file cites addresses, file paths and behaviour only, and does not repeat the package key.

## Summary

- **What it is.** A one-person, Claude-assisted (its `CLAUDE.md`) patch of Owon's stock **V4.7.1** firmware for the
  **HDS2102S_LS**. It is not a replacement: the stock image stays, 3.5 KB of C is placed over an unused CJK glyph table, five
  `bl` instructions are redirected into it, and the result is packed as a `.upp` and installed by Owon's own bootloader
  ([`tools/build_trend.py`](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/tools/build_trend.py#L23-L34)).
  Features: a meter trend graph (30 s to 30 min), min/max, **frequency on AC volts through the meter chip**, a red palette,
  English only. It does not touch the FPGA (the bitstream section is copied unchanged,
  [`build_trend.py` L126-L127](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/tools/build_trend.py#L126-L127)),
  has no FPGA toolchain and no tests; each build is checked by the script (hook sites, a whitelist of changed bytes)
  and then by the owner on one device.
- **How close.** Very close, the same stock-firmware lineage: same MCU family, same FPGA part, same EXMC register window,
  same register indices for everything used, same SCPI tree shape, same `.upp` container and key, same battery tables,
  same key numbers. The bitstream is a *different design* for the same FPGA part. The front end is probably different
  (500 MS/s class against our 250 MS/s).
- **Licence.** MIT for `src/`, `tools/` and the docs; the Owon firmware under `firmware/` is excluded. MIT is compatible
  with our GPL-3.0, so tool code could be reused with its notice. The add-on code itself is useless to us (it hooks stock
  at absolute addresses); the **facts** in `docs/NOTES.md` are what is valuable.
- **Value for our open items.** Modest. Best: (1) the meter chip's **command byte `05`** (frequency on AC V, relative on
  DC V) and the frequency frame layout, device-tested by them; (2) a **model-string rule for stock's battery threshold
  table**; (3) independent confirmation of the package format, the key, the register indices and the palette
  mapping; (4) a second, different bitstream for the same FPGA part, if we ever want differential bitstream work.
  Nothing on the fast timebases, the frequency counter, Auto Setup, calibration format or power consumption.

## Hardware comparison

| | HDS2102S_LS (their target) | HDS25S (ours) | Evidence |
|---|---|---|---|
| Stock firmware | V4.7.1 | V8.8.0 | their README; our `firmware-analysis.md` |
| MCU | Cortex-M4F, GD32F303/STM32F1-style peripherals, 512 KB flash, 64 KB RAM, app at `0x0800C800`, Keil, no RTOS | GD32F303VET6, app at `0x0800C800`, Keil, no RTOS | their `NOTES.md` section 2; ours `firmware-analysis.md` |
| MCU flash map | bootloader to `0x0800C7FF`; settings pages `0x0807D000` and `0x0807D800` | same; `0x0807D000` upgrade parameters, `0x0807D800` per-unit TXT record | same sources; they call both "settings" and have not identified the calibration record |
| FPGA link | EXMC, 16-bit, register `i` at `0x60000000 + (i << 17)`, indices from a byte table | identical | their `NOTES.md` section 3 and `fpga_regs.txt`; ours `fpga-registers.md` "Access" |
| FPGA part | Anlogic, IDCODE `0x00014C35` (EG4X20 per our `fpga-own-design.md`) | Anlogic EG4X20, IDCODE `0x00014C35` | their `NOTES.md` L18; our local comparison below |
| Bitstream | 742,437 bytes, header starts as ours, **different design** (see Local checks) | 742,437 bytes used in the SPI flash | local comparison |
| ADC, generator DAC | not identified in their repo (no hardware analysis, photos or schematic); public specs say 500 MS/s, 2 ns/div, 100 MHz | MXT2088, MS9714 | [Elektor review](https://www.elektor.com/blogs/review-blog/owon-hds2102s-handheld-2-channel-100-mhz-oscilloscope-multimeter-signal-generator-review) for the specs; the ADC itself is an inference |
| Meter chip | separate controller on USART1, 14-byte receive slots, same frame layout | U15 on USART1 9600 8N1, six 14-byte slots, same layout | their `NOTES.md` section 5; our `protocol.md` and `meter-chip-candidates.md` |
| Battery | one ADC0 inserted group: PC5 (ch15) battery, PC3 (ch13) unknown; PB0 charger; PA1 power hold; PA0 power key | the same pins and roles | their `NOTES.md` section 6; our `bringup-notes.md` section 9 |
| SCPI | Owon's own parser, 122 nodes of 126 (`docs/scpi_tree.txt`) | 122 nodes of 124 | ours `firmware-analysis.md` |
| Keys | 1-4 F1-F4, 6 CH1/2, 7 HOR, 11-14 arrows, 17 Trig | 1-4 F1-F4, 6 CH1/2, 7 HOR, 11-14 arrows, 17 Trig | their `NOTES.md` L77; our `bringup-notes.md` L257 |
| Package | `UpgradePack`, additive 8-byte key, CRC32s, slot 0 FPGA, slot 4 OS, no TXT slot | the same format | their `tools/upp_tool.py`; our `install-recovery.md`; checked locally |
| Install path | USB mass-storage mode (a setting), copy `Scope.upp`, "System > About > Upgrade", reboot | same bootloader; arming by menu or key 9 held | their README; our `install-recovery.md` |
| Recovery | "none known without a programmer" | SWD, plus our loader and stage 0 | their README warning |

Differences that matter: their model string ends in `_LS` (our `HDS2-25-2S_1` does not) and the stock code branches on it
(battery thresholds, and per our `fpga-registers.md` other front-end tables), so a stock path that is live there may be dead
here, and the reverse.

## Licence

[`LICENSE`](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/LICENSE):
MIT, copyright 2026 dbscrN, for `src/`, `tools/` and the documentation. It says `firmware/` (stock and the three modified
`Scope.upp` files) is Owon's and not covered. GitHub reports "NOASSERTION" only because of that custom wording.

- **Reuse.** MIT code may go into our GPL-3.0 tree with the MIT notice kept (as for OpenOSC files). Nothing in `tools/`
  is a fit: `upp_tool.py` packs Owon packages (our rule: never build one), `build_trend.py` patches Owon's binary,
  `hds.py`/`mklisting.py`/`fpga_regs.py` are a Capstone disassembly wrapper for V4.7.1 (our `tools/re/` has the V8.8.0
  equivalents).
- **Learn only.** Their register addresses are in Owon's V4.7.1 image, so they do not transfer to V8.8.0. Facts
  (frame bytes, command bytes, thresholds) are free to use, with a link.
- **Do not fetch or keep `firmware/*.upp` in our repos.** Owon's code and bitstream (AGENTS.md). The local comparison
  below used a copy in the scratchpad only.

## What is verified and what is a guess

Their `NOTES.md` marks unverified items "guess"; `CLAUDE.md` says the author has no device and the owner reports by
words and photos.

| Verified on a device (by them) | Static analysis only |
|---|---|
| Package layout; bootloader accepts a modified same-version package, also with a larger MCU image; the About checksum formula | All of section 6 (battery, power, low-battery shutdown) |
| Meter frames for 228.9 V AC, 50 Hz, 2 kHz and 1.5 MHz; command byte `05`; byte `04` has no visible effect on AC V | Section 3 (draw routines, fonts, string table), key codes other than HOR and F1-F4 |
| Hook-based add-on running; palette index 3 changes the blue UI fill (red build) | `docs/fpga_regs.txt`: access sites only, no meanings |
| 3.5 readings per second from the meter | Everything about `:SECurity`, SCPI node handlers |

## Findings mapped to our open items

Confidence is for "this applies to the HDS25S as stated".

### 1. Meter chip protocol (todo: meter; `protocol.md` "Other command bytes")

- **They found.** Command byte `05` ("second function"): on AC volts it toggles the reading between voltage and
  **frequency**; on DC volts it turns on relative (delta). Byte `04` did nothing visible on AC volts. Stock sends only
  `00`, `01`, `02`, `03`, `06` (their `NOTES.md` L109-L115). Frequency frames, bytes 1-7:
  50 Hz `30 13 85 20 04 30 00` (count 4997, byte 4 `20` = divide by 100), 2 kHz `30 4E 1D 08 04 20 01`,
  1.5 MHz `30 3A 96 08 04 30 04`. Frequency flag is byte 5 bit 2; "kilo" is byte 7 bit 0 and "mega" byte 7 bit 2,
  the same prefix bits our resistance decode uses (`protocol.md` L285). Function nibble stays 3 (volts). Frequency
  only appears if the signal is strong enough for the meter input; the scope's own cal output is too weak
  ([`NOTES.md` L117-L126](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/docs/NOTES.md#L109-L126),
  [`src/trend.c` L115-L118, L517-L518](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/src/trend.c#L115-L118)).
- **Use.** Our `meter.c` has no frequency mode and does relative in software (`meterfmt_session_rel`). A "Hz" soft key on
  AC V is cheap: send `05`, decode byte 5 bit 2 and the prefix bits in `meterfmt.c`, label Hz/kHz/MHz. First
  check on the owner's unit whether `05` does the same there, with the owner's approval, since our rule is to send
  unknown bytes to U15 only when asked (`0xCC` upset it until power-off). Also an open question for us: stock's Trig key
  sends `02` (we guessed "relative"); they say `05` is relative on DC, so `02` is something else, or both exist.
- **Confidence.** `05` on their unit: high (device-tested, three frames quoted). Same on HDS25S: medium (same sender
  code, same frame bits, same chip family; the "-25" board may differ in firmware). `02`: unknown.

### 2. Battery (todo: "Battery off USB", linearity, thresholds)

- **They found (static).** Stock picks one of three 7-entry threshold tables from the **model string**: contains `_LS` and
  characters 4-5 are `10` gives table 1 (2880...3300); `_LS` without `10` gives table 2 (2820...3146); no `_LS` gives
  table 0 (2963...3401). The tables are the same three our `bringup-notes.md` L315-L317 found at `0x08047640`, where we
  could not say what chooses between them. Also: 200-sample average; level forced to 0 while charging, with **PB0 low =
  charger connected** (`0x08042B70`); a reading that rises past the next threshold plus 20 jumps straight to level 5
  (stock quirk); below level 0 the level is -1, a message, then about 400 calls and a save and power-off. Icon fill width
  0-14 ([`NOTES.md` L128-L176](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/docs/NOTES.md#L128-L176)).
- **Use.** Our unit's record says `HDS2-25-2S_1` (no `_LS`), so stock here likely uses **table 0** (3.54-4.06 V at our
  1.194 mV/count). Check `08016BC0`/`08016A64` in our dump for the same string tests; if they match, record it in
  `bringup-notes.md`. PB0 as a charge or USB detect would answer the PB0 polarity row in `bringup-notes.md` section 10
  and let `powermgr` stop inferring "on USB" from the ADC step.
- **Confidence.** Table choice: medium (static in both images, tables identical, the string tests not yet seen in ours).
  PB0 polarity: low-medium (static; one more SWD read settles it).

### 3. Package format, bootloader, install and recovery (`install-recovery.md`)

- **They found.** The container, key, CRCs and slots, and that the stock bootloader installs a modified package of the same
  version, with a bigger image and a changed checksum (the app only rewrites the stored sum and re-initialises settings)
  ([`upp_tool.py` L1-L24](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/tools/upp_tool.py#L1-L24),
  [`NOTES.md` L5-L35](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/docs/NOTES.md#L5-L35)).
  Their About checksum covers `45 * 0x2800` bytes of MCU flash from `0x0800C800` and `150 * 0x2800` of SPI flash, the same
  spans as our `install-recovery.md` L109-L110. Their doc calls the section entries `0x40` bytes; they are 16-byte
  slots 0 and 4 (our reading). A V4.7.1 package has no TXT section, so FPGA plus OS alone is accepted.
  Flashing goes through a USB "MSC" setting that makes the scope a disk.
- **Use.** Independent confirmation, nothing new to build; our decision (no Owon-format packages, loader plus SWD) stands.
  The "MSC" setting answers our "how the app switches USB between SCPI and mass storage"
  (`firmware-analysis.md` "Not determined"): look for that menu string in our dump.
- **Confidence.** Format and key: high (checked locally, below). MSC mode on HDS25S: medium.

### 4. FPGA registers, interpolation, fast timebases (todo: fast timebases)

- **They found.** `docs/fpga_regs.txt` lists, per register, the calling functions in V4.7.1 and the access width, with no
  meaning attached, and 34 functions with computed indices unresolved
  ([file](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/docs/fpga_regs.txt)).
  Every register it names is in our map with the same width: `10`, `11`, `12/13` (32-bit), `14`, `15-18`, `1A-1F`, `20-25`,
  `26`, `27`, `29`, `2A`, `2B`, `2D`, `2E`, `2F`, `31`, `33-38`, `39`, `3A`, `3C`, `3E`, `3F`, `49`, `4F`...`54` and `6C-71` (their
  ids `0x4F`-`0x54`), `72-75`, `76`, `80-8E`, `90`, `A0-A6`, `AA`, `AB`, `AD`, `AE`, `7F`, `B8`, `C0-CD`, `D0`, `D1`, `F8`,
  `F9`, `FA`, `FC`, `FE`. Even the id-table numbering matches ours.
- **Use.** Shows the interface is shared by (at least) two models with different bitstreams, so stock's register map is a
  stable target. For our own-FPGA plan it argues for keeping the same register interface. They never analysed
  timebase, interpolation or the counter, so nothing here helps the fast timebases. That item is also closed on our
  side: the screen was right and only our split of the reply into pairs was wrong (AGENTS.md learning, 2026-11-30).
  A 500 MS/s model probably uses the `14` = 4 mode (our map notes 4 and 8 for the faster models); that is an inference, and their repo does not examine it.
- **Confidence.** Register compatibility: high. Anything on timebases: none.

### 5. Own FPGA bitstream (`fpga-own-design.md`)

- **They found.** Nothing: no FPGA edits, no toolchain, no TangDynasty, no nextpnr, no Yosys. Only the facts that the
  package carries the bitstream as slot 0 with sync word `CC 55 AA 33` and IDCODE `0x00014C35`.
- **Use.** Their stock bitstream is a second design for the same part and the same MCU interface. If we do differential
  work in the prjtang style (`fpga-own-design.md`, option A), two real designs could help. Keep any such copy local and out
  of git, per our rule. This needs the owner's decision (Owon's file, redistributed by a third party).
- **Confidence.** That two designs exist: high (compared). Their usefulness: low until we start the I/O-tile work.

### 6. Palette (todo: owner check of colours; open row in `bringup-notes.md` section 10)

- **They found.** Colours 0, 1, 2 are fixed; 3-15 go to regs `C0-CC`; `CD` is not a framebuffer colour; a 16-entry RGB565
  copy at `0x08048910` is used for screenshots ([`NOTES.md` L45-L61](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/docs/NOTES.md#L45-L61)).
  Their red build changed index 3 and the blue UI fill turned red on the device.
- **Use.** Matches what we measured with `lcdtest.py` and the `internals.md` palette table. Two of our lines are stale:
  `fpga-registers.md` still says `C0-CD` are "for pixel values 0-13", and `bringup-notes.md` section 10 lists "pixel value
  n -> reg `0xC0 + n`" as open. Their note that stock draws near colours that are indistinguishable on this panel
  fits our palette-by-eye item.
- **Confidence.** High.

### 7. Meter display ideas (feature wishlist)

- **They found, from their own mistakes** (`CLAUDE.md` L114-L123): use a clock, not sample arrival, to cut trend points
  (the meter gives a reading about every 286 ms); drop three readings after a range change, because auto-range gives false
  zeros; freeze the trend on Hold, on OL and while the range changes; a held key repeats events continuously; guessed key
  codes were wrong twice.
- **Use.** Check `meterfmt.c`/`meter_screen.c` for the range-change settling and the
  clock-based trend. We already have hold, relative, a trend and our own key layer, so this is a cross-check only.
- **Confidence.** Medium (their observation on one meter).

### 8. Build safety (development tooling)

- **They do.** After building, re-open the image and fail if any byte outside the hook sites and the add-on changed
  ([`build_trend.py` L131-L139](https://github.com/dbscrN/OWON-HDS2102S-Custom-Firmware/blob/6f4cb0c97f8a6a62efde4c4a9e86221d815a4d87/tools/build_trend.py#L131-L139)),
  and predict the About checksum before flashing. We have `regtrace.py` and layout checks that cover more; nothing to adopt.

### Nothing found for

The FPGA counter reading 8 MHz at 40 MHz, Auto Setup (only the `:AUToseton` SCPI name, same as ours), calibration record
format (they never identified it; `0x0807D800` is a "settings page" to them), trigger logic, generator, meter chip identity
(their chip is "a separate controller", no part name), power consumption and its split, and test infrastructure.

## Local checks (done for this note, scratchpad only, nothing stored)

1. **Package key.** The key their `upp_tool.py` (L32) uses is the byte-wise negation of the 8-byte string at `0x08007B80` in
   our bootloader dump; `install-recovery.md` L75 describes our side as "plain = enc + key". One key serves both models.
2. **Package layout.** Decoding their stock `Scope.upp` with that key (our own script, not theirs): file CRC passes, the
   header has `UpgradePack` at `+0x14` and the model `HDS2102S_LS` at `+0xA0`; slot 0 (FPGA) at `0xC8`, 742,437 bytes, and slot 4
   (OS), 458,684 bytes, both CRCs pass; slots 1-3 and 5-7 empty. This matches `install-recovery.md` L79-L100.
3. **Bitstream.** After the sync word, the header's first words match our unit's FPGA flash (`CC55AA33`, IDCODE `0x00014C35`).
   The used length is identical, 742,437 bytes (a full-device image, so fixed for the part). 61.7 % of the bytes after the sync
   word differ, and 1,281 of 1,521 488-byte frames, so the **designs differ**. The frame comparison was not aligned with
   the file header, so it is only a rough measure.
4. **Registers.** Their `fpga_regs.txt` ids and registers equal our table (`fpga-registers.md`) wherever both exist.
5. **Battery tables.** The three 7-entry tables in their `NOTES.md` L160-L164 equal ours (`bringup-notes.md` L315-L317).

## Checked in our dump (2026-11-30, static only; nothing sent to the scope)

| Their claim | Result here | Evidence |
|---|---|---|
| Stock picks one of three battery tables from the model string | **Confirmed.** `08016BC0` tests for `_LS` after index 3 (`5F 4C 53`), `08016A64` for `1`,`0` at characters 4-5; `0802F5D4`-`0802F5E8` takes table 1 (`_LS` and `10`), 2 (`_LS`) or 0. **This unit, `HDS2-25-2S_1`, uses table 0** (counts 2963...3401). Stock warns below count 3141 and switches off below 2963: 3.73 V and 3.51 V on our cell scale, 3.87 V and 3.65 V on the PPK2 run | `bringup-notes.md` section 9 |
| PB0 low = charger connected | **Confirmed statically**, and refined: `08041AFC` is the only read; low forces level 0, draws a bolt and wakes the backlight. *Likely* the charger's status output (stock saw "not charging" with USB plugged in and the charge finished), not VBUS | `bringup-notes.md` section 9 |
| USB "MSC" setting | **Found.** Setting byte `20001C70+0x135`, menu row USB: `MSC` / `HID`, live re-enumeration; the System key held 3.5 s sets MSC and the upgrade flag | `firmware-analysis.md` "USB mode" |
| Command `05` is frequency on AC V | **Not in stock V8.8.0**, as in their V4.7.1: stock sends only `00`, `01`, `02`, `03`, `06` (`08021D30` has three callers: the selector's cases 8-14 at `08014204`, `CC` at `08014E2E`, `EE` at `08019C28`, and no call of `08014174` passes 13). So nothing in stock confirms it on this unit | scan of the callers |
| Frequency flag is byte 5 bit 2; k and M are byte 7 bits 0 and 2 | Their "byte N" is our `raw[N-1]` and stock's slot byte N. **Stock never reads byte 5 bit 2** (`080194E8` stores it at `sp+0x1E` and never loads it): it has no frequency display. It does read byte 7 bits 0 and 2 (`080198DA`, `080198E4`): k and M for resistance, the prefix our decode uses | `080194E8` |
| Stock's Trig key sends `02` | **Yes, and not in AC V or AC A**: the handler for key 17 (`080351FE`) does nothing while hold is on or in functions 1 (AC V) and 6 (AC A), else sends `02`. Stock also sends `02` when leaving the meter, but only if byte 7 bit 6 of the frames was set (flag `2000194C+0x29`, `0803CD18`, `0803CDD0`). So `02` is U15's relative toggle and **byte 7 bit 6 is U15's "relative on"** (strong evidence; before this it was a guess). Tools-Bench `protocol.md` found `:DMM:REL` ignored over SCPI, which the handler's conditions at `080364B2` leave unexplained | `080350A8`, `0803CCC0` |

**Checked on the scope, 2026-11-30 (open leads, USB connected):** `05` works as dbscrN says. From AC V (after `00`
steps from AC mV) `05` gave `30 00 00 20 04 20/30 00 AA 55` frames (function 3, byte 5 = 04, two decimals, no prefix:
0.00 Hz), and a second `05` returned to `31 00 00 0C 02 ..` AC V frames; each took under a second and the
firmware's one-shot logic never needed a retry. Real frequencies with a signal were not tried. PB0: low = charging
confirmed (`bringup-notes.md` section 9).

What follows from it: `05` was the open one; it is now on by default. `meterfmt.c` decodes the three frames from the notes (volts function with
byte 5 bit 2: Hz, kHz or MHz from the byte 7 prefix bits, function `METER_FREQ`), host-tested. The command goes out
unless the build has `-DMETER_FREQ=OFF` (`METER_FREQ_ENABLE`). **F2 on the meter screen cycles AC V, AC mV, AC Hz**: leaving AC Hz
(or entering AC V from it) sends `05` once more, only when the frames show the frequency bit. Trig keeps its software relative in AC Hz too. A U15 that ignores `05` ends in a
"FAILED" note after 3 s instead of retrying (`05` toggles, so a second send could undo the first).

## Next steps

1. **Meter `05` (owner approval first; the code is in, behind `-DMETER_FREQ=ON`).** Add a Hz mode on AC V to `meter.c` and `meterfmt.c`; decode byte 5 bit 2
   and the byte 7 prefix. Test `05` on DC V (their claim: relative) and note what `02` does on stock.
2. **Battery.** Check `08016BC0` and `08016A64` in our dump for the `_LS` and `10` string tests; record which table this
   unit uses. Read PB0 on USB and on battery over SWD (or from a log image) to confirm the charger polarity.
3. **Docs.** Fix the two stale palette lines (`fpga-registers.md` "pixel values 0-13", `bringup-notes.md` section 10 row);
   add the `05` and PB0 findings to Tools-Bench `hds25s/docs/protocol.md` once checked.
4. **MSC mode.** Find the USB mode menu string in our stock dump; answers the "Not determined" line in `firmware-analysis.md`.
5. **Owner decision.** Whether to keep a local copy of their stock package for differential FPGA work. Until then, nothing
   from `firmware/` is stored anywhere.
6. **Watch the repo.** Its two commits are 4 days apart and the owner is active; their open ideas (`CLAUDE.md` L125-L135) include
   frequency on AC and relative mode, so a later commit may hold more meter-protocol facts.
