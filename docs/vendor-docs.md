# Vendor documents

Kept in `vendor/` (git-ignored). Downloaded by hand; record the source of each here.

| File | Source | Status |
|---|---|---|
| HDS25/HDS25S user manual | owon.com.hk downloads (also manualslib.com/manual/3635906) | not yet in `vendor/` |
| HDS200-family SCPI programming manual | owon.com.hk downloads | not yet in `vendor/`; needed for the meter commands |
| `DS300_Eagle_Datasheet_en.pdf` | Anlogic, provided by the owner 2026-11-29 (PDF dated 2024-08-28, 136 pages) | in `vendor/`. Covers the EG4X20BG256 on the main board: ball map (section 4.3, p.106), configuration modes incl. SPI flash and JTAG |
| `DS301_EG4S20_Datasheet_en.pdf`, `DS302_EG4D20_Datasheet_en.pdf` | Anlogic, owner 2026-11-29 | in `vendor/`. Sister parts (EG4S20 adds SDRAM); mostly refer back to DS300 |
| `DS303_EAGEL_FamilyOverview_en.pdf` | Anlogic, owner 2026-11-29 | in `vendor/`. Family table: EG4X20BG256 = 19,600 LUTs, 1088 Kbit block RAM, 193 user I/O |
| `GD32F303xx Datasheet_Rev3.5.pdf` | GigaDevice (gd32mcu.com), owner 2026-11-29 | in `vendor/`. Covers the GD32F303VET6: pinout, electrical limits |
| `GD32F30x_User_Manual_Rev3.4.pdf` | GigaDevice (gd32mcu.com), owner 2026-11-29, dated 2025-03-13 | in `vendor/`. Register reference |
| `GD32F30x_Firmware_Library-feat-imu-test.zip` | A third party's project branch (JJZBQA/GD32F30x_Firmware_Library: IMU/Kalman notes, lwESP), not GigaDevice | in `vendor/`. Its `Firmware/` tree (V3.0.3) matches GigaDevice-GD32-MCU/GD32F30x_Firmware_Library at `c66ff9a` file for file, except `system_gd32f30x.c` (reformatted only: identical ignoring whitespace and line continuations) and the Keil startup file (stack 0x1000 instead of 0x400). Checked 2026-11-29. Not used by our build: no GigaDevice library code goes into this repo (AGENTS.md) |
| `MS9708-MS9714_Datasheet_V1.4.pdf` | Ruimeng (relmon.com), owner 2026-11-29, Chinese, V1.4 2026-03-03, 30 pages (renamed from a hash file name) | in `vendor/`. Generator DAC (U53): 14-bit, 125 MS/s, internal 1.2 V reference, 2-20 mA complementary current outputs, TSSOP-28, AD9764 pinout |
| `MXT2088.pdf` | Mxtronics (北京时代民芯), owner 2026-11-29, Chinese, Ver 1.0 | in `vendor/`. The ADC (U10): dual 8-bit 100 MS/s, 1 Vp-p input, two's complement or offset binary |
