// settings_import.c: the first boot of C1 copies the internal pages' newest record into the data flash's ring. Records of
// every length and version arrive byte for byte; the internal pages are never written; a missing, foreign, read-only or
// lying chip leaves the internal pages in use; and a power cut at every step of the whole first boot (chip probe,
// superblock, import) leaves a unit that boots again with its record, from the ring or from the internal pages.
// Argument "full": the scatter tear model with more seeds, and a second cut in the reboot after the first.
#include <stdio.h>
#include <string.h>

#include "crc32.h"
#include "dataflash.h"
#include "dflash_report.h"
#include "ring_util.h"
#include "settings_import.h"

static int fails;
#define CHECK(c)                                              \
    do {                                                      \
        if (!(c)) {                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                          \
        }                                                     \
    } while (0)

static bool full;

// ---- The internal pages: two 2 KB pages as flash.c would give them; any write to them is counted ----
#define IBASE 0x0807B800U
static uint8_t imem[4096];
static unsigned iwrites;

static bool ierase(uint32_t addr) {
    iwrites++;
    memset(imem + (addr - IBASE), 0xFF, 2048);
    return true;
}

static bool iprog(uint32_t addr, const void *data, size_t n) {
    iwrites++;
    const uint8_t *d = data;
    for (size_t i = 0; i < n; i++) imem[addr - IBASE + i] &= d[i];
    return memcmp(imem + (addr - IBASE), data, n) == 0;
}

static const struct slog_flash internal = {.mem = imem, .addr = IBASE, .page = 2048, .erase = ierase, .program = iprog};

// A record as settings_log.c writes it, placed by hand at OFF of page PG (for a page that holds a higher sequence)
static void put_record(unsigned pg, uint32_t off, uint32_t seq, uint16_t ver, const uint8_t *pay, uint16_t len) {
    uint8_t r[144];
    uint32_t size = 12 + ((len + 3U) & ~3U) + 4;
    memset(r, 0, sizeof r);
    memcpy(r, "OSST", 4);
    r[4] = (uint8_t)seq, r[5] = (uint8_t)(seq >> 8), r[6] = (uint8_t)(seq >> 16), r[7] = (uint8_t)(seq >> 24);
    r[8] = (uint8_t)ver, r[9] = (uint8_t)(ver >> 8), r[10] = (uint8_t)len, r[11] = (uint8_t)(len >> 8);
    memcpy(r + 12, pay, len);
    uint32_t crc = crc32(0, r, size - 4);
    for (int i = 0; i < 4; i++) r[size - 4 + i] = (uint8_t)(crc >> (8 * i));
    memcpy(imem + pg * 2048 + off, r, size);
}

static void internal_blank(void) {
    memset(imem, 0xFF, sizeof imem);
    iwrites = 0;
}

static uint8_t orig[SLOG_MAX];
static uint16_t orig_len, orig_ver;

// This unit's record: the first 48 bytes the core, 48-111 the trims, 112-119 the MCU offset, 120 the trend span
static void internal_with(uint16_t ver, uint16_t len, uint32_t seed) {
    internal_blank();
    mkpay(orig, len, seed);
    orig_len = len;
    orig_ver = ver;
    CHECK(slog_write(&internal, ver, orig, len));
    iwrites = 0;
}

static uint8_t isnap[sizeof imem];
static void snap_internal(void) { memcpy(isnap, imem, sizeof imem); }
static bool internal_unchanged(void) { return memcmp(isnap, imem, sizeof imem) == 0 && iwrites == 0; }

// One boot's choice: probe the chip, then pick the store
static enum df_state boot(struct settings_store *st) {
    df_init(&fd_bus);
    enum df_state s = df_open();
    settings_pick_store(s == DF_READY ? df_ring() : NULL, &internal, st);
    return s;
}

static bool store_has_orig(const struct settings_store *st) {
    uint8_t p[SLOG_MAX];
    uint16_t ver, len;
    return slog_read_newest(st->log, &ver, p, sizeof p, &len) && ver == orig_ver && len == orig_len &&
           memcmp(p, orig, len) == 0;
}

static void import_lengths(void) {
    uint16_t lens[] = {48, 112, 120, 128, 8, 4};
    uint16_t vers[] = {1, 3};
    for (unsigned li = 0; li < sizeof lens / sizeof lens[0]; li++) {
        for (unsigned vi = 0; vi < 2; vi++) {
            fd_reset();
            internal_with(vers[vi], lens[li], li * 10 + vi + 1);
            snap_internal();
            struct settings_store st;
            CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED && st.log == df_ring());
            CHECK(store_has_orig(&st) && internal_unchanged());
            // a second boot uses the ring, writes nothing, and the internal pages stay frozen
            unsigned long progs = fd.progs, erases = fd.erases;
            CHECK(boot(&st) == DF_READY && st.src == STORE_RING && store_has_orig(&st));
            CHECK(fd.progs == progs && fd.erases == erases && internal_unchanged());
            // saves go to the ring; the internal pages keep the old record
            uint8_t np[SLOG_MAX];
            mkpay(np, 128, 99);
            CHECK(slog_write(st.log, 1, np, 128));
            CHECK(boot(&st) == DF_READY && st.src == STORE_RING);
            uint16_t v, l;
            uint8_t q[SLOG_MAX];
            CHECK(slog_read_newest(st.log, &v, q, sizeof q, &l) && l == 128 && memcmp(np, q, 128) == 0);
            CHECK(internal_unchanged() && fd_clean());
        }
    }
}

// Both internal pages hold records: the higher sequence is the newest and the one copied
static void both_pages(void) {
    fd_reset();
    internal_blank();
    uint8_t a[SLOG_MAX], b[SLOG_MAX];
    mkpay(a, 120, 5);
    mkpay(b, 128, 6);
    put_record(0, 0, 9, 1, a, 120);   // page 0: sequence 9
    put_record(1, 0, 4, 1, b, 128);   // page 1: sequence 4
    snap_internal();
    memcpy(orig, a, 120), orig_len = 120, orig_ver = 1;
    struct settings_store st;
    CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED && store_has_orig(&st) && internal_unchanged());
    fd_reset();
    internal_blank();
    put_record(0, 0, 3, 1, a, 120);
    put_record(1, 0, 8, 1, b, 128);   // now page 1 is newer
    snap_internal();
    memcpy(orig, b, 128), orig_len = 128, orig_ver = 1;
    CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED && store_has_orig(&st) && internal_unchanged());
    // the newest record torn: the older valid one is what the unit has had, and is imported
    fd_reset();
    internal_blank();
    put_record(0, 0, 3, 1, a, 120);
    put_record(1, 0, 8, 1, b, 128);
    imem[2048 + 40] ^= 0x01;
    snap_internal();
    memcpy(orig, a, 120), orig_len = 120, orig_ver = 1;
    CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED && store_has_orig(&st) && internal_unchanged());
}

static void nothing_to_import(void) {
    struct settings_store st;
    fd_reset();
    internal_blank();
    snap_internal();
    CHECK(boot(&st) == DF_READY && st.src == STORE_RING_EMPTY && st.log == df_ring());
    CHECK(slog_write(st.log, 1, orig, 0 + 4));  // the first save lands in the ring
    CHECK(internal_unchanged() && fd_clean());
    fd_reset();
    internal_with(1, 128, 3);
    imem[100] ^= 0x04;  // a damaged record is no record
    snap_internal();
    CHECK(boot(&st) == DF_READY && st.src == STORE_RING_EMPTY && internal_unchanged());
}

// No usable chip: the internal pages as before, readable and writable, and the chip is not written
static void fallback(void) {
    for (int kind = 0; kind < 4; kind++) {
        fd_reset();
        internal_with(1, 128, 40 + (uint32_t)kind);
        snap_internal();
        if (kind == 0) fd.id[0] = fd.id[1] = fd.id[2] = 0xFF;
        if (kind == 1) fd.id[0] = 0xEF;                       // another maker
        if (kind == 2) fd.protect = true;                     // write protected: the superblock does not take
        if (kind == 3) fd_poke(DF_RING_BASE + 0x1000, 0x00);  // someone else's data in the region
        struct settings_store st;
        enum df_state s = boot(&st);
        CHECK(s != DF_READY && st.src == STORE_INTERNAL_NO_SPI && st.log == &internal && store_has_orig(&st));
        CHECK(internal_unchanged());
        uint8_t np[SLOG_MAX];
        mkpay(np, 128, 77);
        CHECK(slog_write(st.log, 1, np, 128));  // saves still work, as before C1
        uint8_t q[SLOG_MAX];
        uint16_t v, l;
        CHECK(slog_read_newest(st.log, &v, q, sizeof q, &l) && l == 128 && memcmp(np, q, 128) == 0);
        CHECK(fd.progs == 0 && fd.erases == 0 && fd_clean());  // the chip was only read
    }
}

// A chip whose program does not read back (a bit flipped after the record): the import fails, the internal pages stay
// in use, and the next boot with a healthy chip imports again
static void lying_chip(void) {
    fd_reset();
    internal_with(1, 128, 55);
    snap_internal();
    fd.corrupt_prog = 2;  // the first program is the superblock, the second the record
    struct settings_store st;
    CHECK(boot(&st) == DF_READY && st.src == STORE_INTERNAL_IMPORT && st.log == &internal && store_has_orig(&st));
    CHECK(internal_unchanged());
    fd.corrupt_prog = 0;
    CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED && store_has_orig(&st) && internal_unchanged());
}

// :DEBug:DFLASH?: the chip, the store, and one CRC for the ring's newest record and for the frozen internal copy: equal
// right after the import, which is what the owner compares on the scope
static void report(void) {
    fd_reset();
    internal_with(1, 120, 3);
    struct settings_store st;
    CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED);
    static char buf[REPORT_MIN];
    size_t n = dflash_report(buf, sizeof buf, settings_store_text(st.src), &internal, 15000000U);
    CHECK(n > 100 && n == strlen(buf) && n < REPORT_MIN - SLOG_MAX);
    char want[32];
    snprintf(want, sizeof want, "v1:120:%08X", (unsigned)crc32(0, orig, 120));
    char ring[48], intl[48];
    snprintf(ring, sizeof ring, "ring=%s,", want);
    snprintf(intl, sizeof intl, "internal=%s", want);
    CHECK(strstr(buf, "jedec=C84017,state=ready,sr=00/00,store=data flash ring (imported from the internal pages),sck=15000000,"));
    CHECK(strstr(buf, ring) && strstr(buf, intl) && strstr(buf, "errors=0,refused=0"));
    CHECK(strstr(buf, "progs=2,erases=0"));  // the superblock and the record
    // a chip that is not there: the state and no ring
    fd_reset();
    fd.id[0] = fd.id[1] = fd.id[2] = 0xFF;
    internal_with(1, 120, 3);
    CHECK(boot(&st) == DF_ABSENT);
    n = dflash_report(buf, sizeof buf, settings_store_text(st.src), &internal, 15000000U);
    CHECK(strstr(buf, "state=absent") && strstr(buf, "ring=none,") && strstr(buf, intl) && n < REPORT_MIN - SLOG_MAX);
}

// The ring holds garbage in every sector (the superblock is ours): the import erases one and goes on
static void dirty_ring(void) {
    fd_reset();
    struct settings_store st;
    internal_blank();
    CHECK(boot(&st) == DF_READY);  // superblock written
    for (uint32_t u = 0; u < DF_RING_UNITS; u++) {
        for (int i = 0; i < 64; i++) fd_poke(DF_RING_BASE + u * DF_SECTOR + 7 * (uint32_t)i, (uint8_t)(0x55 + i));
    }
    internal_with(1, 128, 66);
    snap_internal();
    CHECK(boot(&st) == DF_READY && st.src == STORE_IMPORTED && store_has_orig(&st) && internal_unchanged());
    CHECK(fd.erases == 1 && fd_clean());
}

// A power cut at every step of the first boot, then the unit starts again (the rest of the first boot's work is
// redone) and must have its record: from the ring (whole or never started) or from the internal pages
static long first_boot_steps;

static void cut_sweep(int tear, unsigned seed, long second_cut) {
    for (long k = 0;; k++) {
        fd_reset();
        fd.tear = tear;
        fd.seed = seed + (unsigned)k;
        internal_with(1, 128, 7);
        snap_internal();
        fd.budget = k;
        struct settings_store st;
        boot(&st);
        bool was_cut = fd.cut;
        if (!was_cut) {
            CHECK(st.src == STORE_IMPORTED && store_has_orig(&st));
            first_boot_steps = k;
        }
        fd_power_cycle();
        if (second_cut >= 0 && was_cut) {
            fd.budget = second_cut;  // the second boot is cut as well
            boot(&st);
            fd_power_cycle();
        }
        enum df_state s = boot(&st);
        CHECK(s == DF_READY);
        CHECK(store_has_orig(&st));  // the trims and everything else
        CHECK(st.src == STORE_IMPORTED || st.src == STORE_RING || st.src == STORE_INTERNAL_IMPORT);
        CHECK(internal_unchanged());
        // then it stays: the next boot reads the ring, with nothing more to do
        enum df_state s4 = boot(&st);
        CHECK(s4 == DF_READY && st.src == STORE_RING && store_has_orig(&st));
        if (!(s4 == DF_READY && st.src == STORE_RING)) printf("  tear %d cut %ld second %ld: state %d src %d\n", tear, k, second_cut, s4, st.src);
        CHECK(fd_clean());
        if (!was_cut) break;
    }
}

static void cuts(void) {
    cut_sweep(0, 1, -1);
    long steps = first_boot_steps;
    CHECK(steps > 150 && steps < 400);  // the superblock's 64 bytes and the record's 144
    if (full) {
        for (unsigned seed = 1; seed <= 4; seed++) cut_sweep(1, seed * 1000U, -1);
        long seconds[] = {0, 1, 3, 20, 64, 70, 130, 200, 210, 215};
        for (unsigned i = 0; i < sizeof seconds / sizeof seconds[0]; i++) {
            cut_sweep(0, 5, seconds[i]);
            cut_sweep(1, 9, seconds[i]);
        }
    } else {
        cut_sweep(1, 3, -1);
    }
}

// Layout V2 has no internal pages (internal NULL): the ring alone, and nothing is kept without the chip
static void no_internal_pages(void) {
    struct settings_store st;
    fd_reset();
    df_init(&fd_bus);
    CHECK(df_open() == DF_READY);
    settings_pick_store(df_ring(), NULL, &st);
    CHECK(st.src == STORE_RING_EMPTY && st.log == df_ring());
    uint8_t p[SLOG_MAX];
    mkpay(p, 112, 5);
    CHECK(slog_write(st.log, 1, p, 112));
    settings_pick_store(df_ring(), NULL, &st);
    CHECK(st.src == STORE_RING && settings_store_import_done(st.src));
    fd_reset();
    df_init(&fd_bus);
    fd.id[0] = 0xFF, fd.id[1] = 0xFF, fd.id[2] = 0xFF;
    enum df_state s = df_open();
    settings_pick_store(s == DF_READY ? df_ring() : NULL, NULL, &st);
    CHECK(s != DF_READY && st.src == STORE_NONE && st.log == NULL && !settings_store_is_ring(st.src));
    CHECK(!settings_store_import_done(st.src) && strstr(settings_store_text(st.src), "nothing is kept"));
    char buf[512];
    fd_reset();
    df_init(&fd_bus);
    CHECK(df_open() == DF_READY);
    size_t n = dflash_report(buf, sizeof buf, "none", NULL, 15000000U);  // the report with no internal log
    CHECK(n > 0 && strstr(buf, ",internal=none"));
    // the import gate of the migration image: only a ring that holds (or can hold) the record
    CHECK(settings_store_import_done(STORE_RING) && settings_store_import_done(STORE_IMPORTED) &&
          settings_store_import_done(STORE_RING_EMPTY));
    CHECK(!settings_store_import_done(STORE_INTERNAL_NO_SPI) && !settings_store_import_done(STORE_INTERNAL_IMPORT));
}

int main(int argc, char **argv) {
    full = argc > 1 && strcmp(argv[1], "full") == 0;
    import_lengths();
    both_pages();
    nothing_to_import();
    fallback();
    lying_chip();
    report();
    dirty_ring();
    no_internal_pages();
    cuts();
    printf("%s\n", fails ? "settings_import: FAILED" : "settings_import: OK");
    return fails != 0;
}
