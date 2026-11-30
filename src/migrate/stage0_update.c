#include "stage0_update.h"

#include <string.h>

#include "crc32.h"

static bool page_blank(const uint8_t *p) {
    for (uint32_t i = 0; i < STAGE0_SIZE; i++) {
        if (p[i] != 0xFFU) return false;
    }
    return true;
}

static uint32_t rd32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// The version a page's tag gives; 1 without one (the first build)
static uint32_t tag_version(const uint8_t *page) {
    return rd32(page + STAGE0_TAG_OFF) == STAGE0_TAG_MAGIC ? rd32(page + STAGE0_TAG_OFF + 4) : 1U;
}

enum s0_class s0_classify(const uint8_t *page, const struct s0_blobs *b, int *old_idx) {
    if (old_idx) *old_idx = -1;
    if (page_blank(page)) return S0_BLANK;
    uint32_t crc = crc32(0, page, STAGE0_SIZE);
    if (crc == b->crc && memcmp(page, b->page, STAGE0_SIZE) == 0) return S0_NEW;
    if (tag_version(page) >= b->version) return S0_NEWER;
    if (tag_version(page) == 1U) {  // untagged: only a build that was ever installed
        for (int i = 0; i < b->n_old; i++) {
            if (b->old[i].crc == crc && memcmp(page, b->old[i].page, STAGE0_SIZE) == 0) {
                if (old_idx) *old_idx = i;
                return S0_KNOWN_OLD;
            }
        }
    }
    return S0_UNKNOWN;
}

const char *s0_class_name(enum s0_class c) {
    static const char *const n[] = {"unknown", "blank", "known-old", "new", "newer"};
    return n[c];
}

const char *s0_reason_text(int bit) {
    static const char *const t[S0R_COUNT] = {
        "confirmation CRC wrong", "stage 0 blob damaged", "the page is not a known old stage 0",
        "loader slots A' and B' are not both valid", "settings not safe in the data flash", "cell below 3900 mV",
        "not quiet: key or reply or calibration busy"};
    return bit >= 0 && bit < S0R_COUNT ? t[bit] : "?";
}

// The blob is a stage 0 of this layout: its own CRC, vectors inside its page, the tag, a version above the old
static bool blob_ok(const struct s0_blobs *b) {
    if (!b->page || crc32(0, b->page, STAGE0_SIZE) != b->crc) return false;
    if (!slots_vectors_ok(b->page, STAGE0_BASE, STAGE0_SIZE) || b->page[0] == 0xFFU) return false;
    if (rd32(b->page + 4) - 1U >= STAGE0_BASE + STAGE0_TAG_OFF) return false;  // the code lies below the tag
    return tag_version(b->page) == b->version && b->version >= 2U;
}

uint32_t s0_check(const struct s0_ops *o, const struct s0_blobs *b, const struct s0_gate *g, enum s0_class *cls,
                  int *old_idx) {
    uint32_t m = 0;
    int idx = -1;
    enum s0_class c = s0_classify(o->flash, b, &idx);
    if (cls) *cls = c;
    if (old_idx) *old_idx = idx;
    if (g->check_confirm && g->confirm_crc != b->crc) m |= 1U << S0R_CONFIRM;
    if (!blob_ok(b)) m |= 1U << S0R_BLOB;
    if (c != S0_KNOWN_OLD) m |= 1U << S0R_PAGE;
    struct slots s;
    slots_scan(o->flash, &s);
    if (!(s.slot[0].valid && s.slot[1].valid) || slots_boot_target(o->flash, false, o->feed) == BOOT_NONE) {
        m |= 1U << S0R_SLOTS;
    }
    if (!g->import_done) m |= 1U << S0R_IMPORT;
    if (!g->power_ok) m |= 1U << S0R_POWER;
    if (!g->quiet) m |= 1U << S0R_QUIET;
    return m;
}

// Programs IMG[off, off + n) when it is not all FF, in runs of non-FF half-words
static bool put_range(const struct s0_ops *o, const uint8_t *img, uint32_t off, uint32_t end) {
    while (off < end) {
        if (img[off] == 0xFFU && img[off + 1] == 0xFFU) {
            off += 2;
            continue;
        }
        uint32_t run = off;
        while (run < end && !(img[run] == 0xFFU && img[run + 1] == 0xFFU)) run += 2;
        o->feed();
        if (!o->program(STAGE0_BASE + off, img + off, run - off)) return false;
        off = run;
    }
    return true;
}

// One pass of the window: erase, body, reset vector, then the stack word (low half, high half: the commit)
static bool write_page(const struct s0_ops *o, const uint8_t *img) {
    o->feed();
    if (!o->erase(STAGE0_BASE)) return false;
    if (!put_range(o, img, 8, STAGE0_SIZE)) return false;
    if (!put_range(o, img, 4, 8)) return false;
    if (!put_range(o, img, 0, 2)) return false;
    if (!put_range(o, img, 2, 4)) return false;
    o->feed();
    return memcmp(o->flash, img, STAGE0_SIZE) == 0;
}

void s0_rewrite(const struct s0_ops *o, const struct s0_blobs *b, const struct s0_gate *g, struct s0_report *r) {
    memset(r, 0, sizeof *r);
    int idx;
    enum s0_class c;
    r->refused = s0_check(o, b, g, &c, &idx);
    if (r->refused) {
        r->result = S0_REFUSED;
        return;
    }
    uint32_t t0 = o->cycles();
    o->irq(false);
    o->arm(true);
    bool ok = false;
    for (int i = 0; i < S0_TRIES && !ok; i++) {
        r->attempts++;
        ok = write_page(o, b->page);
    }
    if (ok) {
        r->result = S0_OK;
    } else {
        for (int i = 0; i < S0_TRIES && !ok; i++) {
            r->restore_attempts++;
            ok = write_page(o, b->old[idx].page);
        }
        r->result = ok ? S0_RESTORED : S0_DEAD;
    }
    o->arm(false);
    r->window_us = (o->cycles() - t0) / (o->cycles_per_us ? o->cycles_per_us : 1U);
    if (r->result == S0_DEAD) o->halt();
    o->irq(true);
}
