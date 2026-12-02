// Layout of the SPI0 data flash (GigaDevice GD25Q64E, 8 MB, 4 KB sectors; docs/internals.md "Settings storage").
// 0x000000-0x6FFFFF is stock's FAT volume: never touched. Our raw region is the last 1 MB: superblock, settings ring, one
// test sector, the screenshot slots and the reference waveforms; its last 80 KB stay erased.
#ifndef DFLASH_LAYOUT_H
#define DFLASH_LAYOUT_H

#define DF_SECTOR 0x1000U
#define DF_PAGE 0x100U
#define DF_SIZE 0x800000U
#define DF_RAW_BASE 0x700000U     // start of our region
#define DF_RAW_SIZE 0x100000U
#define DF_SUPER_BASE DF_RAW_BASE  // superblock: one sector, written once
#define DF_RING_BASE 0x701000U     // settings ring: 16 sectors
#define DF_RING_UNITS 16U
#define DF_RING_END (DF_RING_BASE + DF_RING_UNITS * DF_SECTOR)  // 0x711000; the rest of the raw region is reserved
#define DF_TEST_BASE DF_RING_END   // one spare sector for :DEBug:DFLASH:ETEST (erase, program, read back, erase)
#define DF_TEST_END (DF_TEST_BASE + DF_SECTOR)

// Screenshot slots (src/shots.c): 21 of 10 sectors, the 21st always the one being recycled, so 20 stay readable
#define DF_SHOT_BASE DF_TEST_END
#define DF_SHOT_SLOT_SECTORS 10U
#define DF_SHOT_SLOT_BYTES (DF_SHOT_SLOT_SECTORS * DF_SECTOR)
#define DF_SHOT_SLOTS 21U
#define DF_SHOT_END (DF_SHOT_BASE + DF_SHOT_SLOTS * DF_SHOT_SLOT_BYTES)  // 0x7E4000

// Reference waveforms (src/refs.c): 4, each in two sectors used in turn; 0x7EC000-0x7FFFFF stays reserved
#define DF_REF_BASE DF_SHOT_END
#define DF_REF_SLOTS 4U
#define DF_REF_END (DF_REF_BASE + 2U * DF_REF_SLOTS * DF_SECTOR)  // 0x7EC000

#define DF_JEDEC_ID 0xC84017U      // GigaDevice, SPI NOR, 8 MB: the gate for every use

#define DF_SUPER_MAGIC 0x4644534FU  // "OSDF"
#define DF_SUPER_VERSION 1U
#define DF_FAT_STOCK 0U             // fat_state: 0 stock's volume, left as it is; 1 blank, 2 formatted (later)

#endif
