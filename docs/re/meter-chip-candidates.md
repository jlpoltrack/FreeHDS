# Meter chip U15: candidates

U15 on the main board (HDS200-MAIN-V3.3.2) is the multimeter chip. Its top is blank, so it is identified here from
the photos, the stock firmware (`out/firmware/gd32f303-flash-a.bin`, app V8.8.0) and public sources. Research only,
2026-11-29: no hardware was touched. Inferences are marked *likely*.

**Summary.** U15 is *likely* a microcontroller-class DMM chip running its own firmware, not a plain front end such
as the HY3131. It talks to the GD32 over a custom binary UART protocol with command bytes and acknowledgements, and
it sends readings already scaled to display counts. No public part matches every clue. Best leads:
1. **"DM1106EN"**: the chip an EEVblog user read in 2021 on the multimeter section of an HDS272, the same board
   family (MCU GD32F303, FPGA EG4X20BG256). No datasheet can be found under that name; it is *likely* a house or
   private-label marking, and U15 is *likely* the same part with its marking removed.
2. **A DMM microcontroller with a ΣΔ ADC and a UART** (Hycon HY16F or HY12P, SDIC SD750x), or a general MCU plus ADC
   on the same die, programmed by or for Owon.

## Evidence

### Package (photos)

- Counted on an enlarged crop of `hardware/photos/meter-section.png`: **16 leads on the top side and 16 on the
  right side**, so **LQFP-64**. Confidence: high for 64, since both counted sides agree. LQFP-48 (12 per side) and
  LQFP-80 (20 per side) don't fit.
- **Lead pitch and body size**, scaled from U13 next to it (SOIC-8, 1.27 mm pitch, 3.9 mm body; both measure about
  32-33 px/mm in the photo): about 12.7 px between leads, so **0.4 mm pitch**, and a body of about 230 px, so
  **about 7 x 7 mm**. That is the less common LQFP-64 7x7 package, not the 10x10/0.5 mm one. Confidence: medium
  (single photo, possible small perspective error); calipers would settle it.
- **No crystal or resonator** near U15 in either photo. Only small passives on its left (C13, C242-C249, R221,
  R38) and two resistors below (R193, R180). So *likely* an internal RC oscillator. Chips that need a crystal (for
  example ES51966 at 4 MHz) are unlikely unless the crystal is on the back of the board.

### Neighbours

| Ref | Part | Bearing on U15 |
|---|---|---|
| U13 | LM385-1.2 (1.235 V) | External reference for U15's ADC: so U15 has an ADC that takes an external reference |
| U36, U9, U43, U44, U46, U56 | UMW "1018 / 402", 4-pin SOP | *Likely* CPC1018-type photo-MOS relays. Isolated drive fits: Tools-Bench `hds25s/docs/protocol.md` found the meter COM **isolated** from the BNC ground |
| U12 | SOIC-8, unreadable | *Likely* the UART's isolator (two-channel digital isolator or dual optocoupler), since the meter is isolated. Unchecked |
| U19 | SOT-23-6 | Unknown; *likely* power for the isolated side (regulator or isolated-supply driver). Unchecked |

The firmware drives the relay patterns itself: per meter function it sets 8 GD32 GPIOs (routines around
`0x08014070`-`0x08014280`, called from the function selector `0x08014174`). So U15 does not need to drive the
range relays itself, though it may still switch its own internal ranges.

### Protocol (stock firmware, USART1, 9600 8N1)

**Correction to the earlier notes:** `MEAS?\n` and the `$%s,%s,` frames are **not** the U15 link. Both go out
through the helper at `0x0802F890`, which writes 64-byte chunks to USB IN endpoint `0x81`:
- The two `MEAS?` routines (`0x08010BC4`, `0x08010F80`) are factory calibration loops. They ask the USB host for a
  reading (`MEAS?`), print `measure=`, `delta=` and `Adjust param=`, and step a parameter clamped to 500-60000 or
  4000-10000. *Likely* this is generator amplitude/offset calibration against a bench meter read by the PC.
- `$<name>,<value>,<checksum>#` (builder at `0x08011400`) has generator vocabulary only: names `Freq`, `Period`,
  `Amp`, `Offset`, `Wave`, `Duty`, `Sym`, `Fall`, `DC`, `Output`, `Buzzing`; units `GHz`...`uHz`,
  `Msec`...`psec`, `Vpp`/`mVpp`/`uVpp`, `V`/`mV`/`uV`. The expected reply is `$<name>,0,<checksum>#`.

The real U15 link is a small binary protocol, entirely on USART1:

- **MCU to U15: single command bytes**, sent by `0x08021D30`:
  - `0xCC` when the meter starts (`0x08014DF0`, after enabling the USART1 interrupt) *(superseded: measured later, it comes from stock's DMM-calibration path; the start is `0xAA` bit 0, 500 ms, `0xEE` as in `0x08019C08`, and our firmware never sends `0xCC`, AGENTS.md)*;
  - `0xEE` from `0x08019C08`;
  - one byte from 0 to 6 per meter function (selector `0x08014174`, cases 8-14 send case minus 8). *Likely* the
    function or mode code.
- **U15 to MCU, receive interrupt `0x08021AD8`:**
  - a single `0xBB` or `0xEE` byte sets a status flag; the poller `0x08019B8C` treats `0xBB` as "ready / done" and
    `0xEE` as an error, which shows a message. *Likely* acknowledgements.
  - **measurement frames:** start marker `0x66 0x20` (`f `), then binary data, ending with CR LF. Six 14-byte
    receive slots. From the two-byte detection window the payload is *likely* 8 bytes, so 12 bytes on the wire.
    A debug print in the parser reads `dmm frame=%d, Func=%d`.
  - **frame contents** (parser `0x080194E8`):
    - byte 1: high nibble = function (0-14), low nibble stored separately (*likely* range);
    - bytes 2-3: **unsigned 16-bit count, big-endian**;
    - byte 4: bit 0 = sign, bits 3/4/5 = decimal-point position (divide by 10^3, 10^2, 10^1, else 10^0);
    - bytes 4-7: the other bits are flags the parser maps to the screen's units and state (*likely* AC/DC,
      m/µ/k/M, auto, OL, diode/beep).

What this says about U15:
- It sends a **finished display reading**: a count of at most 65535 with a decimal point and annunciator flags.
  That is the output of a DMM SoC or of firmware, not raw 24-bit ADC codes. The 16-bit count fits a 20,000-count
  meter.
- It **accepts commands and acknowledges them** (`0xCC`, `0xEE`, function codes; `0xBB`/`0xEE` replies). Classic
  fixed-function DMM SoCs (FS9922, ES51922, DTM0660) only transmit and are configured by pins. A custom
  bidirectional protocol means U15 runs firmware that Owon (or the chip vendor for Owon) wrote.
- No text vocabulary, version query or ID query was found on this link. `0xCC` may be a start or reset command.

### The scope's meter spec

From Owon and retailer listings ([manuals.plus HDS25/HDS25S](https://manuals.plus/asin/B0DP2RKZR2),
[eleshop HDS25](https://eleshop.eu/owon-hds25-handheld-digital-oscilloscope.html)): **20,000 counts (4½
digits), true RMS**, DC V to 1000 V, AC V to 750 V, AC and DC current to 10 A, resistance, capacitance, diode and
continuity, autorange. The ranges seen in `protocol.md` follow the 2·10^n pattern of a 20,000-count meter:
200 mV, 2 V, 20 V; 200 Ω-100 MΩ; 20 nF-2 mF; 200 mA, 10 A. The detailed accuracy table was not read (the
manual PDF was not fetched, per the vendor-document rule).

## Candidates

| Rank | Candidate | Counts | Package | Host interface | Reference | Fit | Source |
|---|---|---|---|---|---|---|---|
| 1 | **"DM1106EN"**, house marking | 20,000 class (HDS2xx spec) | Not stated | Not public | ? | Named on the same board family's meter section (HDS272, 2021). No datasheet anywhere, so *likely* a private-label or relabelled part; U15 *likely* the same part with the marking removed | [EEVblog reply #40](https://eevblog.com/forum/testgear/owon-hds-200-handheld-oscilloscope-w-builtin-dmmawg/msg3507290) |
| 2 | **DMM microcontroller** with ΣΔ ADC and UART, running custom firmware: Hycon HY16F series (e.g. HY16F3981, 64-pin variant listed), Hycon HY12P (8-bit OTP, EUART, 19-bit ΣΔ, LCD driver), SDIC SD7501 (8-bit OTP 16 KB, 24-bit ADC, UART, auto-range DMM SoC) | Set by firmware; 20k feasible | HY16F3981 has an L064 variant (size unverified); HY12P and SD7501 packages not found | UART, bidirectional (firmware) | Internal or external | Matches the custom command/ack protocol, the pre-scaled count frame, the external 1.2 V reference and the lack of a crystal (internal RC). Which one: not settled | [Hycon HY12P guide](https://www.manualslib.com/manual/3380154/Hycon-Hy12p.html), [HY16F3981 datasheet](https://en.sekorm.com/doc/3231642.html), [HY16F188 datasheet](https://en.sekorm.com/doc/3231639.html), [SD7501 (LCSC)](https://atta.szlcsc.com/upload/public/pdf/source/20190821/C414114_D428372ED3769F9A2F15C9E929E9CED5.pdf) |
| 3 | General MCU plus separate ADC | Firmware | U15 would be the MCU | UART | U13 for the ADC | Possible only if the ADC is elsewhere (U12 is SOIC-8, too small for a DMM front end with an analog switch network). Unlikely | - |
| 4 | Dreamtech DTM0661 (DTM0660 without the LCD driver, built to pair with a host MCU) | DTM0660: 4000/6000 | DTM0660: LQFP-64 | DTM0660: TX only, 2400 8N1, FS9721-like | Internal | Package family fits; counts too low for 20,000 and the protocol differs (no `f ` frame, no commands). Low | [sigrok Multimeter ICs](https://sigrok.org/wiki/Multimeter_ICs), [DTM0660 brochure](https://www.improwis.com/projects/reveng_multimeters/chips/dtm0660-brochure.pdf), [EEVblog DTM0661](https://www.eevblog.com/forum/repair/dreamtech-dtm0661/) |
| 5 | Cyrustek ES51966 | 44,000 / 440,000 dual-slope | QFP-64 | EOC, SCLK, STATUS to an MCU (not a UART) | External | Package count fits, but it needs a 4 or 10 MHz crystal (none seen) and has no UART. Low | [ES51966 datasheet mirror](https://www.mikrocontroller.net/attachment/309714/es51966.pdf) |
| - | Hycon HY3131 (HY3130/HY3132) | 50,000 | LQFP-48 | SPI only | External | Excluded: 48 pins, SPI register interface. Used in Owon's HDS160 (Hackaday), so Owon knows the part, but not here | [HY3130/3131 datasheet](https://shaddack.mauriceward.com/projects/reveng_multimeters/chips/HY3131_EN.pdf), [Hackaday HDS160](https://hackaday.com/2025/05/08/the-owon-hds160-reviewed) |
| - | Cyrustek ES51922 | 22,000 | More than 121 pins | TX only, 19230 7O1 | External | Excluded: package and one-way link (UT61E's chip) | [sigrok UT61E](https://sigrok.org/wiki/UNI-T_UT61E) |
| - | Fortune FS9922-DMM4, FS9721 | 4000/6000 | - | TX only, 2400 | - | Excluded: counts, one-way link | [sigrok Multimeter ICs](https://sigrok.org/wiki/Multimeter_ICs) |

Not found: any public 20,000-22,000-count DMM IC in LQFP-64 with a bidirectional UART. Chipsea and other domestic
vendors returned no DMM parts in this size class.

Confidence: the package (LQFP-64) and "U15 runs custom firmware and speaks a binary command/frame protocol" are
high, from the photos and the disassembly. Which silicon it is stays open: the "DM1106EN" lead is a single
unsourced forum post about a 2021 board, and the rank-2 families are fits by category, not by any part-specific
detail.

## What would settle it

In order of effort, all without risk to the meter:
1. **Look for a debug or programming header near U15** on both sides of the board (unlabelled pads, 4-5 in a row).
   A 2-wire SWD that answers a J-Link gives the DPIDR and ROM table, which names the core and vendor at once. HY16F
   (Andes core) and 8-bit HY12P or SDIC chips use their vendor's own ICE pins instead.
2. **Caliper the body**: 7 x 7 mm (0.4 mm pitch) versus 10 x 10 mm narrows the datasheets to check.
3. **Map U15's power, ground, reference and UART pins** with a meter in continuity mode, scope off: VCC/GND, the
   pin that goes to U13 (reference input), and the two pins that go through U12 to PA2/PA3. Matching those pin
   numbers against the LQFP-64 pinouts of the rank-2 candidates (and the DTM0660 pin map) is the most decisive
   static test.
4. **Capture the USART1 traffic** on PA2/PA3 (DSLogic, 9600 8N1) while changing functions. It confirms the
   `0xCC`/function-byte/`0xBB` exchange and the `f ` frame layout. That confirms the protocol, not the chip, unless
   U15 sends a banner or version after `0xCC` or at power-up.
5. **Check whether the GD32 firmware carries an image for U15**: a programming path (bootloader handshake on
   USART1) would show U15 is flash-based, and the image's instruction set would name the core.
