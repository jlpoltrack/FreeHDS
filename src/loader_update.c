#include "loader_update.h"

#include "crc32.h"

void lu_plan(const struct lu_flash *f, const struct lu_blob *b, struct lu_plan *p) {
    p->status = LU_BAD_BLOB;
    p->blob_version = 0;
    p->target = 0;
    slots_scan(f->mem, &p->slots);
    uint32_t v[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        if (!b->img[i] || !slots_image_ok(b->img[i], b->length[i], i, &v[i])) return;
    }
    if (v[0] != v[1]) return;  // the two links of one build
    p->blob_version = v[0];
    int act = p->slots.active;
    p->status = LU_CURRENT;
    if (act < 0) {  // neither slot boots: A first, as stage 0 prefers it
        p->status = LU_NEEDED;
        return;
    }
    p->target = 1 - act;
    uint32_t have = p->slots.slot[act].version;
    // Newer than what boots, or the same with the other slot gone (restores the spare)
    if (v[0] > have || (v[0] == have && !p->slots.slot[p->target].valid)) p->status = LU_NEEDED;
}

static bool program_chunk(const struct lu_flash *f, uint32_t addr, const uint8_t *p, uint32_t n) {
    uint32_t even = n & ~1U;
    if (even && !f->program(addr, p, even)) return false;
    if (n & 1U) {
        const uint8_t last[2] = {p[n - 1U], 0xFF};
        return f->program(addr + even, last, 2);
    }
    return true;
}

bool lu_write(const struct lu_flash *f, const struct lu_blob *b, const struct lu_plan *p) {
    if (p->status != LU_NEEDED) return false;
    // The one slot that doesn't boot (or A when none does): never the active one
    int slot = p->target;
    if (p->slots.active >= 0 && slot == p->slots.active) return false;
    const uint8_t *img = b->img[slot];
    uint32_t len = b->length[slot], base = SLOT_BASE(slot), crc = crc32(0, img, len);
    if (f->arm) f->arm(slot);
    bool ok = true;
    f->feed();
    ok = f->erase(base + SLOT_HEADER_OFF);  // invalid from here on
    for (uint32_t off = 0; ok && off < len; off += FLASH_PAGE) {
        f->feed();
        ok = f->erase(base + off);
        f->feed();
        ok = ok && program_chunk(f, base + off, img + off, len - off < FLASH_PAGE ? len - off : FLASH_PAGE);
    }
    f->feed();
    ok = ok && crc32(0, f->mem + (base - STAGE0_BASE), len) == crc;  // what the CPU reads back
    if (ok) {
        struct slot_header h;
        slots_make_header(&h, p->blob_version, len, crc);
        ok = f->program(base + SLOT_HEADER_OFF, &h, sizeof h);
    }
    if (f->arm) f->arm(-1);
    if (!ok) return false;
    struct slots after;
    slots_scan(f->mem, &after);
    return after.slot[slot].valid && after.slot[slot].version == p->blob_version;
}
