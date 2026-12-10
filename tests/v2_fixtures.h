// A flash image of layout V2 (docs/plan-layout-v3.md): loaders in V2's 48 KB slots A' and B' (headers judged by
// slots_v2.c), for the migration tests. The main image and its commit record are where they are in V3 (put_app).
#ifndef V2_FIXTURES_H
#define V2_FIXTURES_H

#include "crc32.h"
#include "migrate/slots_v2.h"
#include "slot_fixtures.h"

#define V2_SLOT_BASE(i) ((i) ? V2_SLOT_B_BASE : V2_SLOT_A_BASE)

static inline void v2_put_slot(uint8_t *mem, int slot, uint32_t version, uint32_t len) {
    uint8_t *base = mem + (V2_SLOT_BASE(slot) - STAGE0_BASE);
    memset(base, 0xFF, V2_SLOT_SIZE);
    for (uint32_t i = 0; i < len; i++) base[i] = (uint8_t)rnd();
    put32(base, MAILBOX_ADDR);
    put32(base + 4, V2_SLOT_BASE(slot) + 0x41U);
    put32(base + LOADER_TAG_OFF, LOADER_TAG_MAGIC);
    put32(base + LOADER_TAG_OFF + 4, version);
    struct slot_header h;
    v2_slots_make_header(&h, version, len, crc32(0, base, len));
    memcpy(base + V2_SLOT_SIZE - FLASH_PAGE, &h, sizeof h);
}

#endif
