#include "dflash_report.h"

#include <string.h>

#include "crc32.h"
#include "dataflash.h"

struct rep {
    char *p;
    size_t n, cap;
};

static void str(struct rep *r, const char *s) {
    while (*s && r->n + 1 < r->cap) r->p[r->n++] = *s++;
}

// Unsigned number in BASE, at least MIN digits
static void num(struct rep *r, uint32_t v, uint32_t base, unsigned min) {
    char t[12];
    unsigned n = 0;
    do {
        t[n++] = "0123456789ABCDEF"[v % base];
        v /= base;
    } while (v || n < min);
    char s[13];
    for (unsigned i = 0; i < n; i++) s[i] = t[n - 1 - i];
    s[n] = 0;
    str(r, s);
}

// "v<version>:<length>:<CRC-32 of the payload>" of the newest valid record, or "none"
static void record(struct rep *r, const struct slog_flash *f, uint8_t *buf) {
    uint16_t ver, len;
    if (!f || !slog_read_newest(f, &ver, buf, SLOG_MAX, &len)) {
        str(r, "none");
        return;
    }
    str(r, "v");
    num(r, ver, 10, 1);
    str(r, ":");
    num(r, len, 10, 1);
    str(r, ":");
    num(r, crc32(0, buf, len < SLOG_MAX ? len : SLOG_MAX), 16, 8);
}

static void pair(struct rep *r, uint32_t a, uint32_t b) {
    num(r, a, 10, 1);
    str(r, "/");
    num(r, b, 10, 1);
}

size_t dflash_report(char *buf, size_t cap, const char *store, const struct slog_flash *internal, uint32_t sck_hz) {
    if (cap < REPORT_MIN) return 0;
    uint8_t *scratch = (uint8_t *)buf + cap - SLOG_MAX;  // a record is read there: no buffer on the stack
    struct rep r = {buf, 0, cap - SLOG_MAX};
    df_status();  // allowed while an erase runs
    const struct df_info *i = df_info();
    str(&r, "jedec=");
    for (int k = 0; k < 3; k++) num(&r, i->jedec[k], 16, 2);
    str(&r, ",state=");
    str(&r, df_state_name(i->state));
    str(&r, ",sr=");
    num(&r, i->sr1, 16, 2);
    str(&r, "/");
    num(&r, i->sr2, 16, 2);
    str(&r, ",store=");
    str(&r, store);
    str(&r, ",sck=");
    num(&r, sck_hz, 10, 1);
    str(&r, ",prog_us=");
    pair(&r, i->last_prog_us, i->max_prog_us);
    str(&r, ",erase_us=");
    pair(&r, i->last_erase_us, i->max_erase_us);
    str(&r, ",progs=");
    num(&r, i->progs, 10, 1);
    str(&r, ",erases=");
    num(&r, i->erases, 10, 1);
    str(&r, ",errors=");
    num(&r, i->errors, 10, 1);
    str(&r, ",refused=");
    num(&r, i->refused, 10, 1);
    str(&r, ",ring=");
    if (i->state == DF_READY) record(&r, df_ring(), scratch);
    else str(&r, "none");
    str(&r, ",internal=");
    record(&r, internal, scratch);
    r.p[r.n] = 0;
    return r.n;
}
