// The settings record loaded through settings.c's real block table (settings_record.c): records of every length that
// earlier builds wrote load whole blocks with their trims, thermocouple settings and trend span intact, a bad block
// takes its defaults alone, and a bad core refuses the record. Only the scope's list sizes are stubbed.
#include <stdio.h>
#include <string.h>

#include "ilv.h"
#include "meterfmt.h"
#include "scope.h"
#include "settings_level.h"
#include "settings_log.h"
#include "settings_record.h"

static int failures, checks;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

unsigned scope_timebase_count(void) { return 29; }
unsigned scope_range_count(void) { return 10; }
bool scope_range_settable(int r) { return r >= 0 && r < 10; }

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

// The modules' boot state: a valid core, zero trims and thermocouple settings, the default trend span and probes
static struct settings boot_defaults(void) {
    struct settings s;
    memset(&s, 0, sizeof s);
    s.timebase = 16;
    s.ch1_range = 6;
    s.ch2_range = 3;
    s.trig_source = 1;
    s.trig_mv = SL_ZERO + 12;
    s.meas_ch = 1;
    s.brightness = 5;
    s.gen_duty = 50;
    s.gen_symmetry = 50;
    s.gen_freq_hz = 1000;
    s.gen_amp_mv = 1000;
    s.dec_source = 1;
    s.trend_span = METER_SPAN_DEFAULT;
    return s;
}

// What a user set: every block differs from the defaults
static struct settings user_record(void) {
    struct settings s = boot_defaults();
    s.boot_mode = 1;
    s.timebase = 9;
    s.ch1_range = 4;
    s.ch2_range = 7;
    s.ch2_on = 1;
    s.trig_source = 2;
    s.trig_falling = 1;
    s.trig_sweep = SCOPE_SWEEP_NORMAL;
    s.trig_ac = 1;
    s.hoff = -300;
    s.trig_mv = SL_ZERO - 31;
    s.meas_on = 0x1F;
    s.meas_ch = 2;
    s.readouts = 1;
    s.brightness = 8;
    s.dim = 2;
    s.autooff = 1;
    s.meter_func = 2;
    s.gen_shape = 1;
    s.gen_duty = 30;
    s.gen_symmetry = 70;
    s.gen_freq_hz = 2500;
    s.gen_amp_mv = 700;
    s.gen_offset_mv = -300;
    s.dec_proto = 1;
    s.dec_source = 2;
    s.dec_baud = 115200;
    s.ilv = trims();
    s.meas_both = 1;
    memcpy(s.spare_tc, (const uint8_t[4]){0xF7, 40, 0, 1}, 4);  // a thermocouple block's tail from before 2026-12-01
    s.refs_more = 1, s.refs = 1, s.refs_check = 1;
    s.trend_span = METER_SPAN_1H;
    s.probe[0] = 2;
    s.probe[1] = 4;
    s.input[0] = SCOPE_IN_AC;
    s.input[1] = SCOPE_IN_GND;
    s.flags = SETTINGS_F_BWL2 | SETTINGS_F_NO_GRID | SETTINGS_F_BEEP;
    s.disp = SETTINGS_D_SPAN_RECORD | 2;  // Wake on: Scope
    return s;
}

static int load(const struct slog_flash *fl, struct settings *out, const struct settings *defaults) {
    uint8_t raw[SLOG_MAX];
    uint16_t len = 0;
    if (!slog_read_any(fl, SETTINGS_VERSION, raw, sizeof raw, &len)) return -2;
    return slog_merge(out, defaults, sizeof *out, settings_blocks, settings_block_count, raw, len);
}

static bool store(const struct slog_flash *fl, const struct settings *w, size_t len) {
    memset(mem, 0xFF, sizeof mem);
    return slog_write(fl, SETTINGS_VERSION, w, (uint16_t)len);
}

int main(void) {
    const struct slog_flash fl = {.mem = mem, .addr = BASE, .page = 2048, .erase = fake_erase, .program = fake_program};
    const struct settings defaults = boot_defaults();
    const struct settings w = user_record();
    struct settings r;
    CHECK(ilv_valid(&defaults.ilv) && ilv_valid(&w.ilv));
    CHECK(settings_block_count == 4 && settings_blocks[0].end == 48 && settings_blocks[1].end == 112 &&
          settings_blocks[2].end == 120 && settings_blocks[3].end == sizeof(struct settings));

    // This build's own record: all four blocks
    CHECK(store(&fl, &w, sizeof w));
    CHECK(load(&fl, &r, &defaults) == 4 && memcmp(&r, &w, sizeof r) == 0);
    CHECK(r.ilv.r[2].d5a == 16 && r.ilv.r[8].zero[0] == 8 * 7 - 20 && r.ilv.unit[0] == 0x5A);
    CHECK(r.meas_both == 1 && r.spare_tc[1] == 40 && r.trend_span == METER_SPAN_1H && r.probe[0] == 2 && r.probe[1] == 4);
    CHECK(r.input[0] == SCOPE_IN_AC && r.input[1] == SCOPE_IN_GND && r.flags == (SETTINGS_F_BWL2 | SETTINGS_F_NO_GRID | SETTINGS_F_BEEP));

    // The 120-byte record of the build before the trend span and the probes: they stay at their defaults
    CHECK(store(&fl, &w, 120));
    CHECK(load(&fl, &r, &defaults) == 3 && memcmp(&r, &w, 120) == 0);
    CHECK(r.trend_span == defaults.trend_span && r.probe[0] == 0 && r.probe[1] == 0 && r.input[0] == 0 && r.flags == 0);

    // A 112-byte record (the trims before the thermocouple settings): the trims intact, the settings at their defaults
    CHECK(store(&fl, &w, 112));
    CHECK(load(&fl, &r, &defaults) == 2);
    CHECK(memcmp(&r, &w, 112) == 0 && r.meas_both == 0 && memcmp(r.spare_tc, defaults.spare_tc, sizeof r.spare_tc) == 0 &&
          r.trend_span == defaults.trend_span);

    // A 48-byte record from before the trims: the trims at their defaults (zero, stock's registers)
    CHECK(store(&fl, &w, 48));
    CHECK(load(&fl, &r, &defaults) == 1 && memcmp(&r, &w, 48) == 0);
    CHECK(ilv_is_zero(&r.ilv) && ilv_valid(&r.ilv) && memcmp(r.spare_tc, defaults.spare_tc, sizeof r.spare_tc) == 0);

    // A length that ends inside a block: that block is not taken, the whole ones before it are
    CHECK(store(&fl, &w, 100));
    CHECK(load(&fl, &r, &defaults) == 1 && memcmp(&r, &w, 48) == 0 && ilv_is_zero(&r.ilv));

    // A bad block takes its defaults alone: trims past their limit, thermocouple bytes, trend span
    struct settings bad = w;
    bad.ilv.r[4].d5a = ILV_D5A_MAX + 1;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3);
    CHECK(memcmp(&r.ilv, &defaults.ilv, sizeof r.ilv) == 0 && memcmp(r.spare_tc, w.spare_tc, sizeof r.spare_tc) == 0 &&
          memcmp(&r, &w, 48) == 0 && r.trend_span == METER_SPAN_1H);
    bad = w;  // the old thermocouple block: any content in its spare bytes is taken (nothing reads them)
    memset(bad.spare_tc, 0xFF, sizeof bad.spare_tc);
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 4 && r.meas_both == 1);
    bad.meas_both = 2;  // Both past 1 (an old thermocouple byte): that block's defaults alone, one panel
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.meas_both == 0 && r.trend_span == METER_SPAN_1H);
    // The references' bytes in the old thermocouple tail: old bytes, zeros or a failed check read as none shown
    CHECK(settings_refs(&w) == 0 && settings_refs(&defaults) == 0);
    bad = w;
    settings_set_refs(&bad, 0x125);  // R1 and R3 shown, R2 follows, source CH2
    CHECK(bad.refs == 0x25 && bad.refs_more == 1 && settings_refs(&bad) == 0x125);
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 4 && settings_refs(&r) == 0x125);
    bad.refs_check ^= 1;
    CHECK(settings_refs(&bad) == 0);
    settings_set_refs(&bad, 0x25);
    CHECK(settings_refs(&bad) == 0x25);
    bad.refs_more = 1;  // the source bit alone flipped: the check fails
    CHECK(settings_refs(&bad) == 0);
    bad.refs_more = 2;
    CHECK(settings_refs(&bad) == 0);
    settings_set_refs(&bad, 0);
    CHECK(bad.refs == 0 && bad.refs_more == 0 && bad.refs_check == 0 && settings_refs(&bad) == 0);
    bad = w;  // a record left in the removed thermocouple function still loads (settings.c starts it in DC V)
    bad.meter_func = SETTINGS_METER_FUNC_TEMP;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 4 && r.meter_func == SETTINGS_METER_FUNC_TEMP);
    bad.meter_func = SETTINGS_METER_FUNC_TEMP + 1;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == -1);  // past it: the core fails, every setting takes its default
    bad = w;
    bad.trend_span = METER_SPANS;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.trend_span == defaults.trend_span && memcmp(r.spare_tc, w.spare_tc, sizeof r.spare_tc) == 0);
    bad = w;  // a coupling or flag this build doesn't know: the last block takes its defaults
    bad.input[1] = SCOPE_IN_GND + 1;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.input[1] == defaults.input[1] && r.flags == defaults.flags);
    bad = w;
    bad.flags = 0x80;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.trend_span == defaults.trend_span);
    bad = w;  // display bits this build doesn't know
    bad.disp = 0x10;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.disp == defaults.disp);
    bad.disp = 6;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.disp == defaults.disp);
    bad = w;  // roll mode 3 is no mode
    bad.flags = (uint8_t)(3U << SETTINGS_F_ROLL_SHIFT);
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.flags == defaults.flags);
    bad = w;  // Normal (never roll) is kept
    bad.flags = (uint8_t)(SCOPE_ROLL_OFF << SETTINGS_F_ROLL_SHIFT);
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 4 && r.flags == bad.flags);
    bad = w;  // Ctr and Duty in the tail's byte (kept); a row past the panel's takes the tail's defaults
    bad.meas_more = 3;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 4 && r.meas_more == 3);
    bad.meas_more = 4;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 3 && r.meas_more == defaults.meas_more);
    bad = w;  // a 0.7 record with Ctr in meas_on still loads whole
    bad.meas_on = 1U << 9 | 1U;
    CHECK(store(&fl, &bad, sizeof bad));
    CHECK(load(&fl, &r, &defaults) == 4 && r.meas_on == bad.meas_on);

    // A bad core refuses the record: -1, the defaults for everything
    bad = w;
    bad.timebase = 35;
    CHECK(store(&fl, &bad, sizeof bad) && load(&fl, &r, &defaults) == -1);
    bad = w;
    bad.timebase = 34;  // 1000 s from 0.10: kept (settings.c loads it as 10 s)
    CHECK(store(&fl, &bad, sizeof bad) && load(&fl, &r, &defaults) >= 0 && r.timebase == 34);
    bad = w;
    bad.ch2_on = 0;  // the trigger on CH2 with CH2 off
    CHECK(store(&fl, &bad, sizeof bad) && load(&fl, &r, &defaults) == -1);
    bad = w;
    bad.gen_freq_hz = __builtin_nan("");
    CHECK(store(&fl, &bad, sizeof bad) && load(&fl, &r, &defaults) == -1);
    bad = w;
    bad.brightness = 0;
    CHECK(store(&fl, &bad, sizeof bad) && load(&fl, &r, &defaults) == -1);

    // An older record's trigger level in mV still loads
    struct settings old = w;
    old.trig_mv = -250;
    CHECK(store(&fl, &old, sizeof old) && load(&fl, &r, &defaults) == 4 && r.trig_mv == -250);

    // Nothing stored, or another version: the defaults for everything
    memset(mem, 0xFF, sizeof mem);
    CHECK(load(&fl, &r, &defaults) == -2);
    CHECK(slog_write(&fl, SETTINGS_VERSION + 1, &w, 120));
    CHECK(load(&fl, &r, &defaults) == -2);
    printf("record: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
