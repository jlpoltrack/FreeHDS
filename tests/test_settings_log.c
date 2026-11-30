// settings_log.c on a fake NOR flash: programming only clears bits, half-word by half-word; an erase takes two
// steps (half a page each), and a power cut can land on any step, leaving a torn record or a half-erased page.
#include <stdio.h>
#include <string.h>

#include "settings_log.h"

static int fails;
#define CHECK(c)                                              \
    do {                                                      \
        if (!(c)) {                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                          \
        }                                                     \
    } while (0)

#define BASE 0x0807B800U
#define MAXPAGE 2048U
static uint8_t mem[2 * MAXPAGE];
static long budget = -1;  // steps left before the power cut; -1 unlimited
static bool cut;
static unsigned seed = 1;
static int erases, erase_fail;

static bool step(void) {
    if (cut) return false;
    if (budget == 0) {
        cut = true;
        return false;
    }
    if (budget > 0) budget--;
    return true;
}

static unsigned rnd(void) {
    seed = seed * 1103515245U + 12345U;
    return seed >> 16;
}

static struct slog_flash fl;

static bool fake_erase(uint32_t addr) {
    uint32_t off = addr - BASE, half = fl.page / 2;
    if (off % fl.page || off >= 2 * fl.page) return false;
    erases++;
    if (erase_fail) return false;
    for (uint32_t h = 0; h < 2; h++) {
        uint8_t *p = mem + off + h * half;
        if (!step()) {  // cut mid-erase: these bits only partly set
            for (uint32_t i = 0; i < half; i++) p[i] |= (uint8_t)rnd();
            return false;
        }
        memset(p, 0xFF, half);
    }
    return true;
}

static bool fake_program(uint32_t addr, const void *data, size_t n) {
    uint32_t off = addr - BASE;
    const uint8_t *d = data;
    if (off % 2 || n % 2 || off + n > 2 * fl.page) return false;
    for (size_t i = 0; i < n; i += 2) {
        if (!step()) return false;
        mem[off + i] &= d[i];
        mem[off + i + 1] &= d[i + 1];
    }
    return memcmp(mem + off, data, n) == 0;
}

static void reset(uint32_t page) {
    memset(mem, 0xFF, sizeof mem);
    fl = (struct slog_flash){mem, BASE, page, fake_erase, fake_program};
    budget = -1;
    cut = false;
    erase_fail = 0;
}

struct payload {
    uint32_t n;
    uint8_t fill[36];
};

static struct payload make(uint32_t n) {
    struct payload p;
    p.n = n;
    for (unsigned i = 0; i < sizeof p.fill; i++) p.fill[i] = (uint8_t)(n * 7U + i);
    return p;
}

static bool write_n(uint32_t n) {
    struct payload p = make(n);
    return slog_write(&fl, 1, &p, sizeof p);
}

// 0: none; else the payload's n (and the rest checked)
static uint32_t read_n(void) {
    struct payload p;
    if (!slog_read(&fl, 1, &p, sizeof p)) return 0;
    struct payload want = make(p.n);
    CHECK(memcmp(&p, &want, sizeof p) == 0);
    return p.n;
}

static void basics(void) {
    reset(MAXPAGE);
    CHECK(read_n() == 0);
    CHECK(!slog_write_erases(&fl, sizeof(struct payload)));
    CHECK(write_n(1));
    CHECK(read_n() == 1);
    CHECK(write_n(2));
    CHECK(read_n() == 2);
    struct payload p;
    CHECK(!slog_read(&fl, 2, &p, sizeof p));      // another version: defaults
    CHECK(!slog_read(&fl, 1, &p, sizeof p - 4));  // another size: defaults
    uint8_t big[SLOG_MAX + 1] = {0};
    CHECK(!slog_write(&fl, 1, big, sizeof big));
    CHECK(read_n() == 2);
}

// Many writes: the pages alternate, the newest always reads back, erases only at a page change
static void rollover(uint32_t page) {
    reset(page);
    uint32_t per_page = page / 56U;  // 12 + 40 + 4 bytes a record
    erases = 0;
    for (uint32_t n = 1; n <= 10 * per_page + 3; n++) {
        bool will_erase = slog_write_erases(&fl, sizeof(struct payload));
        int before = erases;
        CHECK(write_n(n));
        CHECK(read_n() == n);
        CHECK(will_erase == (erases != before));
        if (n <= per_page) CHECK(erases == 0);
    }
    CHECK(erases >= 9 && erases <= 11);  // one per page change: the target page is already blank
}

// A version change: the newest record has the old version, so defaults apply until the next write
static void version_change(void) {
    reset(MAXPAGE);
    uint8_t v1[8] = {1, 2, 3, 4, 5, 6, 7, 8}, v2[12] = {9}, out[12];
    CHECK(slog_write(&fl, 1, v1, sizeof v1));
    CHECK(!slog_read(&fl, 2, out, sizeof v2));
    CHECK(slog_write(&fl, 2, v2, sizeof v2));
    CHECK(slog_read(&fl, 2, out, sizeof v2) && memcmp(out, v2, sizeof v2) == 0);
    CHECK(!slog_read(&fl, 1, out, sizeof v1));  // never an older record of the old version
}

static void corrupt(void) {
    reset(MAXPAGE);
    CHECK(write_n(1));
    CHECK(write_n(2));
    mem[56 + 20] ^= 0x10;  // a bit of record 2's payload
    CHECK(read_n() == 1);
    CHECK(write_n(3));
    CHECK(read_n() == 3);

    reset(MAXPAGE);
    CHECK(write_n(1));
    CHECK(write_n(2));
    mem[56] = 0x12;  // record 2's magic: the rest of the page can't be walked
    CHECK(read_n() == 1);
    erases = 0;
    CHECK(slog_write_erases(&fl, sizeof(struct payload)));
    CHECK(write_n(3));  // to the other page, then the damaged one erased
    CHECK(read_n() == 3);
    CHECK(erases == 1);
    CHECK(mem[0] == 0xFF);
    CHECK(write_n(4));
    CHECK(read_n() == 4);

    reset(MAXPAGE);  // both pages garbage: defaults, and the log starts over
    for (unsigned i = 0; i < sizeof mem; i++) mem[i] = (uint8_t)rnd();
    CHECK(read_n() == 0);
    CHECK(write_n(7));
    CHECK(read_n() == 7);
    CHECK(write_n(8));
    CHECK(read_n() == 8);

    reset(MAXPAGE);  // a length beyond the page in the header
    CHECK(write_n(1));
    mem[56 + 0] = 0x4F, mem[56 + 1] = 0x53, mem[56 + 2] = 0x53, mem[56 + 3] = 0x54;
    mem[56 + 10] = 0xFF, mem[56 + 11] = 0x7F;
    CHECK(read_n() == 1);
    CHECK(write_n(2));
    CHECK(read_n() == 2);

    reset(256);  // an erase that fails: nothing written, the old record stands
    for (uint32_t n = 1; n <= 4; n++) CHECK(write_n(n));
    mem[256] = 0;  // the other page not blank, so it needs an erase first
    erase_fail = 1;
    CHECK(!write_n(5));
    CHECK(read_n() == 4);
    erase_fail = 0;
    CHECK(write_n(6));
    CHECK(read_n() == 6);
}

// A power cut at every step of a write, from several starting states (empty, part full, one record short of
// full, after a page change): afterwards the old or the new record reads back, and the log keeps working.
static void power_cuts(uint32_t page) {
    uint32_t per_page = page / 56U;
    uint32_t starts[] = {0, 1, per_page - 1, per_page, per_page + 1, 2 * per_page, 3 * per_page - 1};
    int cases = 0;
    for (unsigned s = 0; s < sizeof starts / sizeof starts[0]; s++) {
        for (long k = 0;; k++) {
            reset(page);
            for (uint32_t n = 1; n <= starts[s]; n++) CHECK(write_n(n));
            uint32_t old = starts[s], now = old + 1;
            budget = k;
            bool ok = write_n(now);
            bool was_cut = cut;
            budget = -1;  // power back
            cut = false;
            uint32_t got = read_n();
            if (ok) CHECK(got == now);
            else CHECK(got == old || got == now);
            if (!(got == old || got == now)) printf("  start %u, cut after %ld steps: read %u\n", old, k, got);
            CHECK(write_n(now + 1));
            CHECK(read_n() == now + 1);
            CHECK(write_n(now + 2));
            CHECK(read_n() == now + 2);
            cases++;
            if (!was_cut) break;  // the write finished inside the budget: every step has been cut once
        }
    }
    CHECK(cases > 100);
}

// --- records of any length: blocks appended by later builds (settings.c's scheme, on a three-block struct) ---

struct rec3 {
    uint8_t core[12];  // block 0: must be 1..9 each; a bad one refuses the record
    uint8_t mid[8];    // block 1: bytes below 100
    uint8_t tail[4];   // block 2: bytes below 100
};

static bool core_ok(const void *b) {
    const uint8_t *p = b;
    for (int i = 0; i < 12; i++) {
        if (p[i] < 1 || p[i] > 9) return false;
    }
    return true;
}

static bool low_ok(const void *b) {
    const uint8_t *p = b;
    return p[0] < 100 && p[1] < 100 && p[2] < 100 && p[3] < 100;  // the first four bytes of the block
}

static const struct slog_block blk[] = {{12, core_ok}, {20, low_ok}, {24, low_ok}};
static const struct rec3 defs = {{9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9}, {50, 50, 50, 50, 50, 50, 50, 50}, {60, 60, 60, 60}};

// A stored record of LEN bytes (a prefix of a 40-byte pattern, 3 for the core, 4 for the rest), loaded
static int load_len(uint16_t len, struct rec3 *out, bool (*patch)(uint8_t *)) {
    uint8_t pat[40];
    for (int i = 0; i < 40; i++) pat[i] = (uint8_t)(i < 12 ? 3 : 4 + i % 4);
    if (patch) patch(pat);
    reset(MAXPAGE);
    CHECK(slog_write(&fl, 1, pat, len));
    uint8_t raw[SLOG_MAX];
    uint16_t got = 0;
    CHECK(slog_read_any(&fl, 1, raw, sizeof raw, &got) && got == len);
    return slog_merge(out, &defs, sizeof *out, blk, 3, raw, got);
}

static void any_length(void) {
    struct rec3 r;
    // 12 bytes: the core only; the mid and tail blocks keep their defaults
    CHECK(load_len(12, &r, NULL) == 1);
    CHECK(r.core[0] == 3 && r.core[11] == 3 && memcmp(r.mid, defs.mid, 8) == 0 && memcmp(r.tail, defs.tail, 4) == 0);
    // 20 bytes: core and mid
    CHECK(load_len(20, &r, NULL) == 2);
    CHECK(r.core[5] == 3 && r.mid[0] == 4 + 12 % 4 && memcmp(r.tail, defs.tail, 4) == 0);
    // 24 bytes: all of it
    CHECK(load_len(24, &r, NULL) == 3);
    CHECK(r.mid[7] == 4 + 19 % 4 && r.tail[0] == 4 + 20 % 4 && r.tail[3] == 4 + 23 % 4);
    // longer than this build knows (a newer one's 40 bytes): the known prefix, the rest ignored
    CHECK(load_len(40, &r, NULL) == 3);
    CHECK(r.core[0] == 3 && r.tail[3] == 4 + 23 % 4);
    // cut inside a block (16 bytes: the mid block is half there): the half block is not used
    CHECK(load_len(16, &r, NULL) == 1);
    CHECK(memcmp(r.mid, defs.mid, 8) == 0 && memcmp(r.tail, defs.tail, 4) == 0);
    // fewer bytes than the core: refused
    CHECK(load_len(8, &r, NULL) == -1);
}

static bool break_mid(uint8_t *p) { p[13] = 200; return true; }  // inside block 1's checked bytes
static bool break_tail(uint8_t *p) { p[21] = 255; return true; }
static bool break_core(uint8_t *p) { p[3] = 0; return true; }

static void bad_block(void) {
    struct rec3 r;
    // a bad mid block takes its defaults alone; the core and the tail load
    CHECK(load_len(24, &r, break_mid) == 2);
    CHECK(r.core[0] == 3 && memcmp(r.mid, defs.mid, 8) == 0 && r.tail[0] == 4 + 20 % 4);
    // a bad tail takes its defaults alone
    CHECK(load_len(24, &r, break_tail) == 2);
    CHECK(r.core[0] == 3 && r.mid[0] == 4 + 12 % 4 && memcmp(r.tail, defs.tail, 4) == 0);
    // a bad core refuses everything
    CHECK(load_len(24, &r, break_core) == -1);
    // slog_read_any follows the version and the record's checksum like slog_read
    uint8_t raw[SLOG_MAX];
    uint16_t got = 0;
    reset(MAXPAGE);
    CHECK(!slog_read_any(&fl, 1, raw, sizeof raw, &got));
    uint8_t pat[24] = {1};
    CHECK(slog_write(&fl, 2, pat, sizeof pat));
    CHECK(!slog_read_any(&fl, 1, raw, sizeof raw, &got) && slog_read_any(&fl, 2, raw, 10, &got) && got == 24);
    mem[SLOG_HEADER + 3] ^= 0x01;  // a flipped payload bit: the record is invalid, none is read
    CHECK(!slog_read_any(&fl, 2, raw, sizeof raw, &got));
}

int main(void) {
    basics();
    rollover(256);
    rollover(MAXPAGE);
    version_change();
    corrupt();
    any_length();
    bad_block();
    power_cuts(256);
    power_cuts(MAXPAGE);
    printf("%s\n", fails ? "settings_log: FAILED" : "settings_log: OK");
    return fails != 0;
}
