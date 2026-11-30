#include "settings_log.h"

#include <string.h>

#include "crc32.h"

static uint32_t rd32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t rec_size(uint32_t len) { return SLOG_HEADER + ((len + 3U) & ~3U) + 4U; }

static bool erased(const uint8_t *p, uint32_t n) {
    while (n--) {
        if (*p++ != 0xFFU) return false;
    }
    return true;
}

struct scan {
    int best;             // page of the newest valid record, -1 none
    uint32_t best_off, best_seq;
    uint32_t free_at[2];  // where the next record goes; the page size when full or damaged
};

static void scan(const struct slog_flash *f, struct scan *s) {
    s->best = -1;
    s->best_off = s->best_seq = 0;
    for (int pg = 0; pg < 2; pg++) {
        const uint8_t *base = f->mem + (uint32_t)pg * f->page;
        s->free_at[pg] = f->page;
        for (uint32_t off = 0; off + SLOG_HEADER + 4U <= f->page;) {
            const uint8_t *r = base + off;
            uint32_t magic = rd32(r);
            if (magic == 0xFFFFFFFFU) {
                if (erased(r, f->page - off)) s->free_at[pg] = off;  // else damaged: written to only after an erase
                break;
            }
            uint32_t len = r[10] | (uint32_t)r[11] << 8, size = rec_size(len);
            if (magic != SLOG_MAGIC || len > SLOG_MAX || size > f->page - off) break;  // damaged: nothing past it
            uint32_t seq = rd32(r + 4);
            if (crc32(0, r, size - 4U) == rd32(r + size - 4U) && (s->best < 0 || (int32_t)(seq - s->best_seq) > 0)) {
                s->best = pg;
                s->best_off = off;
                s->best_seq = seq;
            }
            off += size;  // a torn record with an intact header is skipped
        }
    }
}

bool slog_read(const struct slog_flash *f, uint16_t version, void *out, uint16_t len) {
    struct scan s;
    scan(f, &s);
    if (s.best < 0) return false;
    const uint8_t *r = f->mem + (uint32_t)s.best * f->page + s.best_off;
    if ((r[8] | r[9] << 8) != version || (r[10] | r[11] << 8) != len) return false;
    memcpy(out, r + SLOG_HEADER, len);
    return true;
}

uint16_t slog_newest_len(const struct slog_flash *f, uint16_t version) {
    struct scan s;
    scan(f, &s);
    if (s.best < 0) return 0;
    const uint8_t *r = f->mem + (uint32_t)s.best * f->page + s.best_off;
    return (r[8] | r[9] << 8) == version ? (uint16_t)(r[10] | r[11] << 8) : 0;
}

bool slog_read_any(const struct slog_flash *f, uint16_t version, void *out, uint16_t cap, uint16_t *len) {
    struct scan s;
    scan(f, &s);
    if (s.best < 0) return false;
    const uint8_t *r = f->mem + (uint32_t)s.best * f->page + s.best_off;
    uint16_t n = (uint16_t)(r[10] | r[11] << 8);
    if ((r[8] | r[9] << 8) != version) return false;
    memcpy(out, r + SLOG_HEADER, n < cap ? n : cap);
    *len = n;
    return true;
}

int slog_merge(void *dst, const void *defaults, uint16_t total, const struct slog_block *blocks, int n, const void *rec,
               uint16_t len) {
    uint8_t *d = dst;
    const uint8_t *r = rec;
    memcpy(d, defaults, total);
    int taken = 0;
    uint16_t start = 0;
    for (int i = 0; i < n; i++) {
        uint16_t end = blocks[i].end;
        if (end > len || end > total) break;  // a block is taken whole or not at all
        memcpy(d + start, r + start, (size_t)(end - start));
        if (blocks[i].valid && !blocks[i].valid(d + start)) {
            if (i == 0) return -1;
            memcpy(d + start, (const uint8_t *)defaults + start, (size_t)(end - start));
        } else {
            taken++;
        }
        start = end;
    }
    return taken ? taken : -1;
}

bool slog_write_erases(const struct slog_flash *f, uint16_t len) {
    struct scan s;
    scan(f, &s);
    int act = s.best < 0 ? 0 : s.best;
    return s.free_at[act] > f->page - rec_size(len);
}

bool slog_write(const struct slog_flash *f, uint16_t version, const void *data, uint16_t len) {
    if (len > SLOG_MAX) return false;
    struct scan s;
    scan(f, &s);
    uint8_t rec[SLOG_HEADER + SLOG_MAX + 4U];
    uint32_t size = rec_size(len);
    memset(rec, 0, sizeof rec);
    wr32(rec, SLOG_MAGIC);
    wr32(rec + 4, s.best < 0 ? 1U : s.best_seq + 1U);
    rec[8] = (uint8_t)version;
    rec[9] = (uint8_t)(version >> 8);
    rec[10] = (uint8_t)len;
    rec[11] = (uint8_t)(len >> 8);
    memcpy(rec + SLOG_HEADER, data, len);
    wr32(rec + size - 4U, crc32(0, rec, size - 4U));

    int act = s.best < 0 ? 0 : s.best, other = 1 - act;
    uint32_t act_addr = f->addr + (uint32_t)act * f->page, other_addr = f->addr + (uint32_t)other * f->page;
    if (s.free_at[act] <= f->page - size && f->program(act_addr + s.free_at[act], rec, size)) return true;
    // Full or damaged: the other page, erased first unless blank; the old page goes only after the new record
    if (s.free_at[other] != 0 && !f->erase(other_addr)) return false;
    if (!f->program(other_addr, rec, size)) return false;
    f->erase(act_addr);  // a failure here costs only room: its records are older
    return true;
}
