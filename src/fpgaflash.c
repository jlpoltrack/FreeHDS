#include "fpgaflash.h"

#include <string.h>

#include "crc32.h"

#define PIECE 256U            // bytes held at a time, on the stack
#define PIECES 4U             // of them in one ff_poll: about 1.5 ms of SPI
#define PROG_MAX_US 20000U    // datasheet worst case 2.4 ms
#define ERASE_MAX_US 2000000U // datasheet worst case 300 ms

enum phase { P_SUM, P_COMPARE, P_ERASE, P_ERASING, P_FILL, P_CHECK, P_KILL, P_KILLING };

static struct {
    const struct df_bus *bus;
    void (*hold)(bool on);
    struct ff_status st;
    enum phase phase;
    uint32_t base, len, at;   // the range being summed
    uint32_t sum, want;
    uint32_t src, dst;        // a copy's slots
    uint32_t sector, t0;      // the sector in hand
    bool same;                // a copy: both slots are equal so far
    uint32_t image_len, image_crc;
} F;

bool ff_may_write(enum ff_job job, uint32_t addr, uint32_t len) {
    uint32_t base = job == FF_KEEP ? FF_GOLDEN : FF_PRIMARY;
    if (job != FF_KEEP && job != FF_RESTORE && job != FF_WRITE) return false;
    return len && len <= FF_SLOT && addr >= base && addr - base <= FF_SLOT - len;
}

// --- the chip ---

static void command(uint8_t cmd, uint32_t addr) {
    F.bus->select(true);
    F.bus->xfer(cmd);
    F.bus->xfer((uint8_t)(addr >> 16));
    F.bus->xfer((uint8_t)(addr >> 8));
    F.bus->xfer((uint8_t)addr);
}

static uint8_t status_reg(void) {
    F.bus->select(true);
    F.bus->xfer(0x05);
    uint8_t v = F.bus->xfer(0);
    F.bus->select(false);
    return v;
}

static uint32_t jedec(void) {
    F.bus->select(true);
    F.bus->xfer(0x9F);
    uint32_t v = 0;
    for (int i = 0; i < 3; i++) v = v << 8 | F.bus->xfer(0);
    F.bus->select(false);
    return v;
}

static void read_bytes(uint32_t addr, uint8_t *d, size_t n) {
    command(0x03, addr);
    for (size_t i = 0; i < n; i++) d[i] = F.bus->xfer(0);
    F.bus->select(false);
}

static bool write_enable(void) {
    F.bus->select(true);
    F.bus->xfer(0x06);
    F.bus->select(false);
    return (status_reg() & 2U) != 0U;
}

static bool erase_start(uint32_t addr) {
    if (!ff_may_write(F.st.job, addr, FF_SECTOR) || !write_enable()) return false;
    command(0x20, addr);
    F.bus->select(false);
    F.t0 = F.bus->us();
    return true;
}

// Within one page; read back and compared
static bool program(uint32_t addr, const uint8_t *d, size_t n) {
    uint8_t back[PIECE];
    if (n == 0 || (addr % FF_PAGE) + n > FF_PAGE || !ff_may_write(F.st.job, addr, (uint32_t)n) || !write_enable()) return false;
    command(0x02, addr);
    for (size_t i = 0; i < n; i++) F.bus->xfer(d[i]);
    F.bus->select(false);
    uint32_t t = F.bus->us();
    while (status_reg() & 1U) {
        F.bus->feed();
        if (F.bus->us() - t > PROG_MAX_US) return false;
    }
    read_bytes(addr, back, n);
    return memcmp(back, d, n) == 0;
}

static bool blank(const uint8_t *d, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (d[i] != 0xFFU) return false;
    }
    return true;
}

// --- jobs ---

static void finish(const char *why) {
    F.st.state = why ? FF_FAILED : FF_DONE;
    F.st.why = why;
    F.hold(false);
}

static bool start(enum ff_job job) {
    if (!F.bus || F.st.state == FF_BUSY) return false;
    F.hold(true);
    // An erase that an earlier, cut-short job started may still run: the chip answers nothing but its status then
    uint32_t t = F.bus->us();
    while (status_reg() & 1U) {
        F.bus->feed();
        if (F.bus->us() - t > ERASE_MAX_US) break;
    }
    if (jedec() != FF_JEDEC) {
        F.hold(false);
        return false;
    }
    memset(&F.st, 0, sizeof F.st);
    F.st.state = FF_BUSY;
    F.st.job = job;
    return true;
}

static void sum_range(uint32_t base, uint32_t len) {
    F.phase = P_SUM;
    F.base = base;
    F.len = len;
    F.at = F.sum = 0;
}

static bool copy(enum ff_job job, uint32_t src, uint32_t dst, uint32_t crc) {
    if (!start(job)) return false;
    F.src = src;
    F.dst = dst;
    F.want = crc;
    F.same = true;
    F.sector = 0;
    F.st.total = 4U * FF_SLOT;  // summed, compared, copied, compared again
    sum_range(src, FF_SLOT);
    return true;
}

void ff_init(const struct df_bus *bus, void (*hold)(bool on)) {
    memset(&F, 0, sizeof F);
    F.bus = bus;
    F.hold = hold;
}

uint32_t ff_jedec(void) {
    if (!F.bus || ff_active()) return F.bus ? FF_JEDEC : 0U;  // a job passed the check
    F.hold(true);
    uint32_t v = jedec();
    F.hold(false);
    return v;
}

void ff_status(struct ff_status *st) { *st = F.st; }
bool ff_active(void) { return F.st.state == FF_BUSY || F.st.state == FF_RECEIVING; }

bool ff_read(uint32_t addr, void *buf, size_t n) {
    if (!F.bus || ff_active() || n > FF_SIZE || addr > FF_SIZE - n) return false;
    F.hold(true);
    bool ok = jedec() == FF_JEDEC;
    if (ok) read_bytes(addr, buf, n);
    F.hold(false);
    return ok;
}

bool ff_crc(uint32_t addr, uint32_t len) {
    if (len == 0 || len > FF_SIZE || addr > FF_SIZE - len || ff_active() || !start(FF_CRC)) return false;
    F.st.total = len;
    sum_range(addr, len);
    return true;
}

bool ff_keep(uint32_t crc) { return !ff_active() && copy(FF_KEEP, FF_PRIMARY, FF_GOLDEN, crc); }
bool ff_restore(uint32_t crc) { return copy(FF_RESTORE, FF_GOLDEN, FF_PRIMARY, crc); }  // also ends a half-received image

bool ff_begin(uint32_t len, uint32_t crc, uint32_t golden_crc) {
    if (len == 0 || len > FF_SLOT || !start(FF_WRITE)) return false;
    F.image_len = len;
    F.image_crc = crc;
    F.want = golden_crc;
    F.dst = FF_PRIMARY;
    F.st.total = 2U * FF_SLOT;  // golden summed, primary erased
    sum_range(FF_GOLDEN, FF_SLOT);
    return true;
}

bool ff_put(uint32_t off, const uint8_t *d, size_t n) {
    if (F.st.state != FF_RECEIVING || off != F.st.next || n == 0 || n > FF_PUT_MAX || F.st.done == F.image_len) return false;
    // The image's end and the first sector's are where the order turns: a piece never goes past either
    uint32_t end = off < FF_SECTOR && F.image_len > FF_SECTOR ? FF_SECTOR : F.image_len;
    if (off >= end || n > end - off) return false;
    for (size_t i = 0; i < n;) {
        size_t part = FF_PAGE - (off + i) % FF_PAGE;
        if (part > n - i) part = n - i;
        if (!program(FF_PRIMARY + off + (uint32_t)i, d + i, part)) {
            finish("program failed");
            return false;
        }
        i += part;
    }
    F.st.done += (uint32_t)n;
    F.st.next = off + (uint32_t)n;
    if (F.st.next == F.image_len && F.image_len > FF_SECTOR) F.st.next = 0;  // now the first sector
    return true;
}

bool ff_end(void) {
    if (F.st.state != FF_RECEIVING || F.st.done != F.image_len) return false;
    F.st.state = FF_BUSY;
    F.phase = P_CHECK;
    F.base = FF_PRIMARY;
    F.len = F.image_len;
    F.at = F.sum = 0;
    F.st.done = 0;
    F.st.total = F.image_len;
    return true;
}

// The next piece of the range into the sum; true at its end
static bool sum_step(void) {
    uint8_t b[PIECE];
    for (unsigned i = 0; i < PIECES && F.at < F.len; i++) {
        uint32_t n = F.len - F.at < PIECE ? F.len - F.at : PIECE;
        read_bytes(F.base + F.at, b, n);
        F.sum = crc32(F.sum, b, n);
        F.at += n;
        F.st.done += n;
    }
    if (F.at < F.len) return false;
    F.st.crc = F.sum;
    return true;
}

// The copy's order of sectors: 1, 2, ... and the first one last
static uint32_t sector_addr(void) { return (F.sector + 1U) * FF_SECTOR % FF_SLOT; }

static void after_sum(void) {
    if (F.st.job == FF_CRC) return finish(NULL);
    if (F.sum != F.want) return finish(F.st.job == FF_KEEP ? "the primary image has another CRC" : "the golden image has another CRC");
    F.at = 0;
    if (F.st.job == FF_WRITE) {
        F.sector = FF_SLOT / FF_SECTOR - 1U;  // the first sector goes first, then the rest
        F.phase = P_ERASE;
    } else {
        F.phase = P_COMPARE;
    }
}

// Both slots side by side. Golden is replaced only when its first sector holds nothing but a part of this same copy, which
// an earlier one left when it was cut short: programming only clears bits
static void compare_step(void) {
    uint8_t a[PIECE], b[PIECE];
    for (unsigned i = 0; i < PIECES / 2U && F.at < FF_SLOT; i++, F.at += PIECE) {
        read_bytes(F.src + F.at, a, PIECE);
        read_bytes(F.dst + F.at, b, PIECE);
        F.st.done += PIECE;
        for (uint32_t k = 0; k < PIECE; k++) {
            if (a[k] == b[k]) continue;
            F.same = false;
            if (F.st.job == FF_KEEP && F.at < FF_SECTOR && (a[k] & b[k]) != a[k]) return finish("the golden slot holds another image");
        }
    }
    if (F.at < FF_SLOT) return;
    if (F.same) return finish(NULL);
    if (F.sector == FF_SLOT / FF_SECTOR) return finish("the copy differs");
    F.sector = FF_SLOT / FF_SECTOR - 1U;  // the first sector is erased before anything else
    F.at = 0;
    F.phase = P_ERASE;
}

static void next_sector(void) {
    const uint32_t last = FF_SLOT / FF_SECTOR - 1U;
    if (F.at == 0) {  // the first sector, erased ahead of all others
        F.at = 1;
        F.sector = 0;
    } else {
        F.sector++;
        F.st.done += FF_SECTOR;
    }
    F.phase = P_ERASE;
    if (F.st.job == FF_WRITE && F.sector == last) {  // the first sector is blank already
        F.st.state = FF_RECEIVING;
        F.st.done = 0;
        F.st.total = F.image_len;
        F.st.next = F.image_len > FF_SECTOR ? FF_SECTOR : 0U;
    } else if (F.sector > last) {
        F.at = 0;
        F.same = true;
        F.phase = P_COMPARE;  // F.sector past the last one: the final check
    }
}

// Erases only what isn't blank, or what a copy finds different
static void erase_step(void) {
    uint8_t a[PIECE], b[PIECE];
    uint32_t off = sector_addr();
    bool is_blank = true, equal = F.st.job != FF_WRITE;
    for (uint32_t i = 0; i < FF_SECTOR && (is_blank || equal); i += PIECE) {
        read_bytes(F.dst + off + i, b, PIECE);
        is_blank = is_blank && blank(b, PIECE);
        if (equal) {
            read_bytes(F.src + off + i, a, PIECE);
            equal = memcmp(a, b, PIECE) == 0;
        }
    }
    if (equal && F.at) return next_sector();
    if (is_blank) {
        F.phase = P_FILL;
        F.t0 = 0;
        return;
    }
    if (!erase_start(F.dst + off)) return finish("erase refused");
    F.phase = P_ERASING;
}

static void fill_step(void) {  // F.t0: bytes of the sector done
    uint8_t a[PIECE];
    if (F.at == 0 || F.st.job == FF_WRITE) return next_sector();
    uint32_t off = sector_addr();
    for (unsigned i = 0; i < PIECES / 2U && F.t0 < FF_SECTOR; i++, F.t0 += PIECE) {
        read_bytes(F.src + off + F.t0, a, PIECE);
        if (!blank(a, PIECE) && !program(F.dst + off + F.t0, a, PIECE)) return finish("program failed");
    }
    if (F.t0 == FF_SECTOR) next_sector();
}

// An erase is only polled: 1 done, 0 running, -1 stuck
static int erase_done(void) {
    if (!(status_reg() & 1U)) return 1;
    return F.bus->us() - F.t0 > ERASE_MAX_US ? -1 : 0;
}

void ff_poll(void) {
    if (F.st.state != FF_BUSY) return;
    F.bus->feed();
    int e;
    switch (F.phase) {
    case P_SUM:
        if (sum_step()) after_sum();
        return;
    case P_COMPARE: compare_step(); return;
    case P_ERASE: erase_step(); return;
    case P_ERASING:
        e = erase_done();
        if (e < 0) finish("erase timed out");
        if (e > 0) {
            uint8_t b[PIECE];
            read_bytes(F.dst + sector_addr(), b, PIECE);
            if (!blank(b, PIECE)) finish("erase failed");
            F.phase = P_FILL;
            F.t0 = 0;
        }
        return;
    case P_FILL: fill_step(); return;
    case P_CHECK:
        if (!sum_step()) return;
        if (F.sum == F.image_crc) finish(NULL);
        else F.phase = P_KILL;
        return;
    case P_KILL:
        if (!erase_start(FF_PRIMARY)) return finish("wrong CRC, and the erase was refused");
        F.phase = P_KILLING;
        return;
    case P_KILLING:
        e = erase_done();
        if (e) finish(e > 0 ? "wrong CRC: the image is erased" : "wrong CRC, and the erase timed out");
        return;
    default: finish("bad phase"); return;
    }
}
