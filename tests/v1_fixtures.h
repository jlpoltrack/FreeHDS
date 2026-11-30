// A flash image of the first layout (docs/plan-layout.md 3.2): the old stage 0, loaders V6 in V1's slots A and B, a main
// image at V1_APP_BASE with its commit record, and a settings record in the old settings pages. For the migration tests.
#ifndef V1_FIXTURES_H
#define V1_FIXTURES_H

#include "crc32.h"
#include "slot_fixtures.h"

#define V1_SLOT_BASE(i) ((i) ? V1_SLOT_B_BASE : V1_SLOT_A_BASE)

static inline void v1_put_slot(uint8_t *mem, int slot, uint32_t version, uint32_t len) {
    uint8_t *base = mem + (V1_SLOT_BASE(slot) - STAGE0_BASE);
    memset(base, 0xFF, V1_SLOT_SIZE);
    for (uint32_t i = 0; i < len; i++) base[i] = (uint8_t)rnd();
    put32(base, MAILBOX_ADDR);
    put32(base + 4, V1_SLOT_BASE(slot) + 0x41U);
    put32(base + LOADER_TAG_OFF, LOADER_TAG_MAGIC);
    put32(base + LOADER_TAG_OFF + 4, version);
    struct slot_header h;
    slots_make_header(&h, version, len, crc32(0, base, len));
    memcpy(base + SLOT_HEADER_OFF, &h, sizeof h);
}

// A main image of LEN bytes at the V1 address and its commit record (the same page as in V2)
static inline void v1_put_app(uint8_t *mem, uint32_t len) {
    uint8_t *app = mem + (V1_APP_BASE - STAGE0_BASE);
    for (uint32_t i = 0; i < len; i++) app[i] = (uint8_t)rnd();
    put32(app, MAILBOX_ADDR);
    put32(app + 4, V1_APP_BASE + 0x101U);
    uint32_t crc = crc32(0, app, len);
    uint8_t *c = mem + (V1_COMMIT_PAGE - STAGE0_BASE);
    put32(c, COMMIT_MAGIC);
    put32(c + 4, len);
    put32(c + 8, crc);
    put32(c + 12, ~(COMMIT_MAGIC ^ len ^ crc));
}

#endif
