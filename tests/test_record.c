// The settings record's blocks (settings.c's table, mirrored here) with the real checks of the trims and the
// thermocouple settings: records written by earlier builds of either branch load with their trims intact.
#include <stdio.h>
#include <string.h>

#include "ilv.h"
#include "settings_log.h"
#include "tcmeter.h"

static int failures, checks;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

struct record {  // settings.c's struct settings, with the core as bytes
    uint8_t core[48];
    struct ilv_cal ilv;
    struct tcmeter_cfg tc;
};
_Static_assert(sizeof(struct record) == 120, "settings.c's record size");

static bool ilv_ok(const void *b) { return ilv_valid(b); }
static bool tc_ok(const void *b) { return tcmeter_cfg_valid(b); }
static const struct slog_block blocks[] = {{48, NULL}, {112, ilv_ok}, {120, tc_ok}};

#define BASE 0x0807B800U
static uint8_t mem[4096];
static bool fake_erase(uint32_t addr) {
    memset(mem + (addr - BASE), 0xFF, 2048);
    return true;
}
static bool fake_program(uint32_t addr, const void *data, size_t n) {
    for (size_t i = 0; i < n; i++) mem[addr - BASE + i] &= ((const uint8_t *)data)[i];
    return true;
}

// This unit's trims as the self-calibration run left them on the scope (5A, zero steps), tagged
static struct ilv_cal trims(void) {
    static const int8_t d5a[ILV_RANGES] = {12, 15, 16, 16, 14, 15, 13, 12, 12, 12};
    struct ilv_cal c;
    memset(&c, 0, sizeof c);
    for (int i = 0; i < ILV_RANGES; i++) {
        c.r[i].d5a = d5a[i];
        c.r[i].zero[0] = (int16_t)(i * 7 - 20);
        c.r[i].zero[1] = (int16_t)(15 - i * 3);
    }
    c.unit[0] = 0x5A;
    c.unit[1] = 0x3C;
    c.unit[2] = 0x99;
    return c;
}

static int load(const struct slog_flash *fl, struct record *out, const struct record *defaults) {
    uint8_t raw[SLOG_MAX];
    uint16_t len = 0;
    if (!slog_read_any(fl, 1, raw, sizeof raw, &len)) return -2;
    return slog_merge(out, defaults, sizeof *out, blocks, 3, raw, len);
}

int main(void) {
    const struct slog_flash fl = {.mem = mem, .addr = BASE, .page = 2048, .erase = fake_erase, .program = fake_program};
    struct record defaults, w, r;
    memset(&defaults, 0, sizeof defaults);
    memset(defaults.core, 0x11, sizeof defaults.core);
    CHECK(ilv_valid(&defaults.ilv) && tcmeter_cfg_valid(&defaults.tc));

    memset(&w, 0, sizeof w);
    memset(w.core, 0x22, sizeof w.core);
    w.ilv = trims();
    CHECK(ilv_valid(&w.ilv));

    // The self-calibration branch's 120-byte record: core, trims (tagged), 8 thermocouple bytes it carried as zero
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, &w, 120));
    CHECK(load(&fl, &r, &defaults) == 3);
    CHECK(memcmp(&r, &w, sizeof r) == 0);
    CHECK(r.ilv.r[2].d5a == 16 && r.ilv.r[8].zero[0] == 8 * 7 - 20 && r.ilv.unit[0] == 0x5A);
    CHECK(r.tc.type == TC_K && r.tc.cj_source == TC_CJ_MCU && !r.tc.hires && r.tc.unit == 0);

    // The same record with thermocouple settings (this branch's): they come back too
    w.tc = (struct tcmeter_cfg){-2210, 40, TC_J, TC_CJ_FIXED, 1, 1};
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, &w, 120));
    CHECK(load(&fl, &r, &defaults) == 3 && memcmp(&r, &w, sizeof r) == 0);

    // A 112-byte record (the trims before the thermocouple settings): the trims intact, the settings at their defaults
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, &w, 112));
    CHECK(load(&fl, &r, &defaults) == 2);
    CHECK(memcmp(r.core, w.core, 48) == 0 && memcmp(&r.ilv, &w.ilv, sizeof r.ilv) == 0);
    CHECK(memcmp(&r.tc, &defaults.tc, sizeof r.tc) == 0);

    // A 48-byte record from before the trims: the trims at their defaults (zero, stock's registers)
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, &w, 48));
    CHECK(load(&fl, &r, &defaults) == 1 && memcmp(r.core, w.core, 48) == 0);
    CHECK(ilv_is_zero(&r.ilv) && ilv_valid(&r.ilv) && memcmp(&r.tc, &defaults.tc, sizeof r.tc) == 0);

    // A newer build's longer record (SLOG_MAX is 128 bytes): the blocks this build knows
    uint8_t longer[SLOG_MAX];
    memcpy(longer, &w, 120);
    memset(longer + 120, 0xEE, sizeof longer - 120);
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, longer, sizeof longer));
    CHECK(load(&fl, &r, &defaults) == 3 && memcmp(&r, &w, sizeof r) == 0);

    // A bad block takes its defaults alone: trims past their limit, then thermocouple bytes out of range
    struct record bad = w;
    bad.ilv.r[4].d5a = ILV_D5A_MAX + 1;
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, &bad, 120));
    CHECK(load(&fl, &r, &defaults) == 2);
    CHECK(memcmp(&r.ilv, &defaults.ilv, sizeof r.ilv) == 0 && memcmp(&r.tc, &w.tc, sizeof r.tc) == 0 &&
          memcmp(r.core, w.core, 48) == 0);
    bad = w;
    bad.tc.type = 9;
    memset(mem, 0xFF, sizeof mem);
    CHECK(slog_write(&fl, 1, &bad, 120));
    CHECK(load(&fl, &r, &defaults) == 2);
    CHECK(memcmp(&r.ilv, &w.ilv, sizeof r.ilv) == 0 && memcmp(&r.tc, &defaults.tc, sizeof r.tc) == 0);

    // Nothing stored, or another version: the defaults for everything
    memset(mem, 0xFF, sizeof mem);
    CHECK(load(&fl, &r, &defaults) == -2);
    CHECK(slog_write(&fl, 2, &w, 120));
    CHECK(load(&fl, &r, &defaults) == -2);
    printf("record: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
