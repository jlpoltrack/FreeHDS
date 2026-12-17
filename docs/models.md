# The HDS200 family: which models FreeHDS can run on

What Owon's firmware packages, their emulation and the EEVblog HDS200 thread say about the HDS25's sister models
(2026-12-12). **Nothing here has been tried on a scope other than the owner's HDS25S.** The packages (V1.4.1 to V8.8.2)
are in `out/firmware/upp/` on the Mac they were fetched on; Owon code and bitstreams stay out of git.

## Summary

| | HDS25, 242, 252, 272 (with or without S) | 100 MHz, early (`HDS2102x_1`) | 100 MHz (`HDS2102x_LS`) | 200 MHz (`HDS2202x_LS`) |
|---|---|---|---|---|
| ADC | MXT2088 | HMCAD1511 | LS08D1500 | LS08D1500, clocked by an IDT 8V97051 (OpenHDS) |
| Top rate, one channel | 250 MS/s | 500 MS/s | 500 MS/s | 1 GS/s |
| ADC and clock setup at boot (`FE`/`FF` writes) | none | 34 | 44 | 44 |
| FPGA | EG4X20, the same image on all with V8 firmware | same chip ID, another image | same chip ID, another image | same chip ID (OpenHDS), not seen by us |
| FreeHDS | HDS25S; the others prepared, untested | no | no | no |

The S is the generator. Every package carries the same FPGA IDCODE (`00014C35`), so the chip type is one; the images are
not interchangeable, as the pins may be wired differently.

## Why the 242/272 should work

- The FPGA image of the HDS272S V8.8.2 package, padded with `FF` to 2 MB, has the SHA-256 of the owner's FPGA flash
  (`hardware/README.md`).
- Owon's CPU program is one for all models of a release and tells them apart by the record's model string (+0x3C). Run in
  the emulator as HDS25S, 242S and 272S with a made-up calibration record (boot and 65 steps: timebases, V/div,
  coupling, trigger, depth, generator, meter), its FPGA writes differ in two places: the bandwidth limit (`2E`), which
  it never writes on the HDS25, and a 20 MHz sine, which it refuses there.
- Stock's limits by model: counter 1.2 times the bandwidth (30, 48, 60, 84 MHz; halved with both channels on, but not on
  the HDS25), sine 10 MHz on the HDS25 and 25 on the others, square 2 and 5 MHz.
- Firmware V3.3.3 to V6.1.0 writes and reads the same registers at boot as V8.8.2, with one first value different (`29`:
  0, not 5), but has other FPGA images: FreeHDS never writes the FPGA flash, so these units are likely candidates too.
  V1.7.0 lacks 13 of the registers.

The front end differs: the HDS25S is -3 dB at 30-34 MHz (the owner's bench notes, `hds25s/results/generator.md`), while an HDS242
owner measured a rise time of 5 ns or less (70 MHz). The parts are under the shield; firmware can't tell.

## What FreeHDS does with the model

`src/model.c` reads the model string; a string it doesn't know leaves everything as on the HDS25S.

- `*IDN?` and `INFO.TXT` name the model (`FreeHDS,HDS272S,...`). The loader and the USB product string still say HDS25S,
  and `SYST:CAP?` keeps `MODEL=HDS25S`: there it names the panel's board profile. The panel fork takes
  any `FreeHDS,...` as an HDS25S board; on a model without the S its Generator view stays, and turning the output on fails.
- Without the S the generator's output never goes on: no Generator row in Settings, Mode held says "No generator",
  `OUTP ON` and `SOUR:UART` are -241, and Self calibration's image step, which needs the generator, is refused.
- The data flash may be GigaDevice (`C84017`) or Macronix (`C22017`, the ID stock's driver names). Command `35h` goes to
  GigaDevice only: it is another command on other makers' chips.
- Both SWD installers refuse a unit whose record names another board (`MODEL_RE`), before anything is written.

## To check on the first 242/272

The first unit is an HDS242S (branch `test/hds242s`): no BLE bridge, and on the bench only a 1X/10X probe, no BNC
cable. No baselines are taken on stock; everything is judged under FreeHDS against absolute references and the
owner's HDS25S. Stock stays recoverable from the unit's own dump (`mcuflash.py restore-app`) should a reading need one.

**Before it is opened**

1. Note stock's version (About or `*IDN?`). V8.x has our FPGA image; V3.3-V6.1 another image (likely fine: we never
   write the FPGA flash); V1.7 lacks 13 registers: stop there.

**Probe on, backups (read only)**

2. Find the SWD header (it may sit elsewhere on this board); 500 kHz for long reads (`hardware/README.md`).
3. MCU flash twice (512 KB, compared), option bytes, both SPI flashes (`tools/re/spiflash.py dump spi0|spi1`). Keep them
   beside the HDS25S's dumps under the unit's name, with their SHA-256.
4. From the dump: the model string at `0x0807D83C` matches `MODEL_RE` (`HDS242S_1` expected); the data flash's JEDEC ID
   (Macronix: compare its datasheet's timings and commands first); no user files in stock's FAT above `0x100000`.

**Offline, on the dump (no risk to the unit)**

5. The record through `cal.c`'s checks (`test_cal`, `tools/re/calformulas.py`): its plausibility ranges come from the
   owner's HDS25S, and a part that fails takes that unit's values, wrong here.
6. Stock in the emulator with this record, its FPGA writes against ours (`scope_boot_check.py` on this dump). Expected
   differences: `2E` (bandwidth limit) and the 20 MHz sine; any other is new.

**Install and check under FreeHDS** (USB only: updates and scripts; the host tools set the clock)

7. `mcuflash.py write-app build/install.bin` (or the browser flasher). `*IDN?` gives `FreeHDS,HDS242S,...`.
8. `:DEBug:DFLASH?`: the chip's ID and `state=ready` (`region not ours` means stock's files reach into our region).
9. The boot log: the panel type (record +0x7C, +0x7D) and which calibration parts passed.
10. USB with no bridge: USART0's RX is pulled up (main image), so no replies should hang. The loaders leave PA10
    floating: watch a USB update for stalls.
11. DC: a battery (AA, 9 V) measured on the meter, then probed on each channel at several V/div, 10X and 1X, both relay
    ranges (200 mV <-> 500 mV/div) and positions.
12. Generator into the inputs: probe tip in Gen Out's centre pin, ground clip on its shell, 10X for anything fast (1X
    cuts off near 6-10 MHz). Sine sweep to 25 MHz for flatness; the bandwidth limit on each channel (a 25 MHz sine
    drops about 5 dB; bit 1 for CH2 is still assumed); the counter on the same signal. 70 MHz can't be measured here.
13. Cross-check with the HDS25S, one scope at a time on USB (`hds25s.py` can't pick one by serial yet): each as the
    other's source, driven from the keys.
14. Self calibration: the zero step with each probe tip on its ground clip. The image step wants a BNC cable; through
    the 10X probe the input sees at most 0.5 Vpp, so the large ranges may be refused. Store nothing from a partial run.
15. The meter: DC V at boot, current only by a deliberate key.

## Installing without a probe

Updates go over USB (or BLE) on every unit once FreeHDS is on it. Only the first install needs the probe, by the owner's
decision of 2026-11-29 (`install-recovery.md`), not because the bootloader prevents another way: it takes unsigned
packages. That path erases stock before our code runs, rewrites the unit's only copy of its calibration on every
install, and erases for about 10 s without feeding the watchdog; a failure there needs the probe.

The 242/272 differ from the HDS25S in one point of that decision: Owon's download page lists stock packages for them
(V3 to V8), so stock isn't lost for good. Going back over USB would still need FreeHDS to write the upgrade flag at
`0x0807D000` and a file into stock's FAT volume, and our rules forbid both.

## The 100 and 200 MHz models

One port for the LS08D1500 boards, with the 200 MHz model as a step on top: the same CPU program (V4.7.1 for the
HDS2102S_LS is byte-identical to V8.8.2) drives both. It would need:

- the ADC and clock setup over `FE`/`FF`, and gain set in the ADC instead of by `59`/`5A`/`D0`
- its own V/div codes in `2A`/`58` with the channels swapped, `2E` inverted, the ADC re-aligned when the scope screen opens
- window, trigger-delay and rate tables for 4 samples per FPGA clock, and for 8 on the 200 MHz model
- on the 200 MHz model, its clock chip and its faster front end (BUF802)

The early HMCAD1511 board is a third variant: the HDS25's V/div codes, but its own ADC setup. Each needs a unit to test on.
