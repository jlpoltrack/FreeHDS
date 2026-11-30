// Flash and RAM layout (V2) shared by stage 0, the loader slots, the main image and the tools (docs/loader-and-updates.md).
// The single source of truth: the linker scripts (ld/*.ld, preprocessed with this file) and tools/mkinstall.py
// read it; tools/check_layout.py compares tools/re/mcuflash.py and Tools-Bench oscupdate.py.
#ifndef LAYOUT_H
#define LAYOUT_H

#ifdef LINKER_SCRIPT  // the linker has no U suffix
#define UL(x) x
#else
#define UL(x) x##U
#endif

#define FLASH_PAGE UL(2048)
#define RAM_BASE UL(0x20000000)
#define MAILBOX_ADDR UL(0x2000FFF0)  // 16 bytes above every stack, kept across a jump

#include "layout_v1.h"

// Layout V2 (docs/plan-layout.md section 2): stage 0, then the main image in the zero-wait flash, then the two loader
// slots below the commit page. Owon's bootloader jumps to STAGE0_BASE; page-aligned, in this order:
#ifndef LAYOUT_V1
#define STAGE0_BASE UL(0x0800C800)  // stage 0: rewritten once by the migration image, else only over SWD (one page)
#define STAGE0_SIZE FLASH_PAGE
#define COMMIT_PAGE UL(0x0807C800)  // commit record, written last by an update (the same page as in V1)
#define SLOT_SIZE UL(0xC000)        // a loader slot (48 KB): image pages, then the header page
#define SLOT_B_BASE (COMMIT_PAGE - SLOT_SIZE)
#define SLOT_A_BASE (SLOT_B_BASE - SLOT_SIZE)
#define APP_BASE (STAGE0_BASE + STAGE0_SIZE)  // main image: vector table first
#define APP_MAX (SLOT_A_BASE - APP_BASE)
#else  // the frozen V1 layout under the same names: the host tests' old stage 0 and the old loaders' view
#define STAGE0_BASE V1_STAGE0_BASE
#define STAGE0_SIZE FLASH_PAGE
#define COMMIT_PAGE V1_COMMIT_PAGE
#define SLOT_SIZE V1_SLOT_SIZE
#define SLOT_A_BASE V1_SLOT_A_BASE
#define SLOT_B_BASE V1_SLOT_B_BASE
#define APP_BASE V1_APP_BASE
#define APP_MAX V1_APP_MAX
#define SETTINGS_BASE V1_SETTINGS_BASE
#define SETTINGS_PAGES V1_SETTINGS_PAGES
#endif
#define SLOT_IMAGE_MAX (SLOT_SIZE - FLASH_PAGE)  // the header page is the slot's last
#define SLOT_HEADER_OFF SLOT_IMAGE_MAX
#define LOADER_TAG_OFF UL(0x100)    // a loader image's tag sits here, after its vector table (ld/loader.ld)
#define FLASH_END (COMMIT_PAGE + FLASH_PAGE)  // Owon's per-unit pages follow: never ours
// GD32F30x: only the first 256 KB of flash run without wait states, reads beyond cost a long delay (manual 2.1)
#define FLASH_ZERO_WAIT_END UL(0x08040000)

// Where the main image is linked: the V2 firmware as the migration image M sits at the V1 address (docs/plan-layout.md
// 3.1). Both end below slot A.
#ifndef MIGRATE_FROM_V1
#define APP_LINK_BASE APP_BASE
#else
#define APP_LINK_BASE V1_APP_BASE
#endif
#define APP_LINK_END SLOT_A_BASE

// Stage 0 carries a version tag at a fixed page offset (ld/stage0.ld.in); a stage 0 without it counts as version 1
#define STAGE0_TAG_OFF UL(0x7F0)
#define STAGE0_VERSION 2
#define LAYOUT_NUMBER 2  // :LOADer:LAYout? tells which layout a loader serves

#define LOADER_VERSION_DEFAULT 7  // cmake -DLOADER_VERSION=n overrides; bump with every loader change

#ifndef LINKER_SCRIPT

#include <stdint.h>

#ifndef LOADER_VERSION
#define LOADER_VERSION LOADER_VERSION_DEFAULT
#endif

#ifdef LAYOUT_V1
_Static_assert(SETTINGS_BASE + SETTINGS_PAGES * FLASH_PAGE == COMMIT_PAGE, "settings sit just below the commit page");
#endif
_Static_assert(STAGE0_BASE % FLASH_PAGE == 0 && SLOT_SIZE % FLASH_PAGE == 0 && APP_BASE % FLASH_PAGE == 0, "pages");

// 16 bytes above both stacks, kept across a jump: [0] MAILBOX_LOADER or _UART, [1] its complement
#define MAILBOX ((volatile uint32_t *)MAILBOX_ADDR)
#define MAILBOX_LOADER 0x4C4F4144U       // "LOAD": stay in the loader (asked over USB)
#define MAILBOX_LOADER_UART 0x4C4F4155U  // "LOAU": the same, asked over USART0; an older loader ignores it
#define MAILBOX_LOADER_DRY 0x4C4F4154U   // "LOAT": the migration image's rehearsal: the loader writes no flash at all

#define COMMIT_MAGIC 0x4F53434CU  // "OSCL"

struct commit {  // at COMMIT_PAGE
    uint32_t magic;
    uint32_t length;  // bytes from APP_BASE
    uint32_t crc;     // CRC-32 (zlib) of those bytes
    uint32_t check;   // ~(magic ^ length ^ crc)
};

#define SLOT_MAGIC 0x4F534C53U  // "OSLS"

struct slot_header {  // at SLOT_x_BASE + SLOT_HEADER_OFF: erased first, programmed last by a slot write
    uint32_t magic;
    uint32_t version;  // the loader's LOADER_VERSION (1 or more); the higher valid slot boots, A on a tie
    uint32_t length;   // bytes of the loader image from the slot's base
    uint32_t crc;      // CRC-32 (zlib) of those bytes
    uint32_t check;    // ~(magic ^ version ^ length ^ crc)
};

#define STAGE0_TAG_MAGIC 0x4F535330U  // "OSS0"

struct stage0_tag {  // at STAGE0_BASE + STAGE0_TAG_OFF in a stage 0 of version 2 or later
    uint32_t magic;
    uint32_t version;
};

#define LOADER_TAG_MAGIC 0x4F534C54U  // "OSLT"

struct loader_tag {  // at LOADER_TAG_OFF in every loader image (loader.c): its own version, as the slot header's
    uint32_t magic;
    uint32_t version;
};

#endif
#endif
