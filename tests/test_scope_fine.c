// :DEBug:FINE's side of scope.c and timebase.c (FINE_TEST, docs/fine-scale.md) on a fake FPGA with a zeroed record:
// the planner, the registers of a fine timebase, CH2 switching, the trims and display gain, and OFF putting all back.
#include <stdio.h>
#include <string.h>

#include "cal.h"
#include "scope.h"
#include "timebase.h"

uint8_t rec_image[0x674];
static uint16_t regs[256];
static int failures, checks;

void fpga_write(uint8_t index, uint16_t value) { regs[index] = value; }
uint16_t fpga_read(uint8_t index) { return index == 0x3B || index == 0x4E ? 1 : 0; }
uint32_t board_millis(void) {
    static uint32_t t;
    return t++;
}
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

#define CHECK(cond, ...)                           \
    do {                                           \
        checks++;                                  \
        if (!(cond)) {                             \
            failures++;                            \
            printf("%s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                   \
            printf("\n");                          \
        }                                          \
    } while (0)

static uint32_t r32(uint8_t r) { return regs[r] | (uint32_t)regs[r + 1] << 16; }

enum { TB_200NS = 5, TB_1MS = 16, RANGE_200MV = 4, RANGE_500MV = 5 };

static void test_plan(void) {
    struct timebase_fine f;
    for (int one = 0; one < 2; one++) {
        uint64_t least = one ? 100000 : 200000;
        for (uint64_t ps = least; ps < 99000000000ULL; ps += ps / 97 + 1) {
            CHECK(timebase_fine_plan(ps, one, &f), "%llu ps refused", (unsigned long long)ps);
            double want = (double)ps, err = ((double)f.ps - want) / want;
            double unit = (one && ps <= 2600000 ? 100000.0 : 200000.0) / want / 2;  // half a step of one sample a column
            CHECK(err <= unit + 0.02 && err >= -unit - 0.02, "%g ps: off by %g", want, err);
            if (ps > 100000000) CHECK(err < 0.006 && err > -0.006, "%g ps: off by %g from 100 us up", want, err);
            CHECK(f.step >= 1 && f.step <= 26 && f.interp == 1 && (one || f.mul == 1), "step %u mul %u", f.step, f.mul);
            CHECK(f.div == 1 || (f.step >= 13 && f.mul == 1), "%g ps: div %u step %u mul %u", want, (unsigned)f.div, f.step,
                  f.mul);
        }
        CHECK(!timebase_fine_plan(least - 1, one, &f) && !timebase_fine_plan(100000000000ULL, one, &f), "out of range");
    }
    // Every list step the planner covers comes out exactly (500 ns with two channels is 2.5 samples a column)
    for (unsigned i = 4; i < 22; i++) {
        CHECK(timebase_fine_plan(timebase_ns(i) * 1000U, true, &f), "%s", timebase_name(i));
        double r = (double)f.ps / 1000.0 / (double)timebase_ns(i);
        CHECK(r > 0.9997 && r < 1.0003, "%s: %g", timebase_name(i), r);
    }
    CHECK(!timebase_fine_raw(1, 2, 2, 5, &f) && !timebase_fine_raw(1, 2, 27, 1, &f) && !timebase_fine_raw(0, 1, 1, 1, &f) &&
              !timebase_fine_raw(1, 3, 1, 1, &f), "raw limits");
    CHECK(timebase_fine_raw(1, 2, 1, 3, &f) && f.ps == 33333, "100 ns / 3: %llu ps", (unsigned long long)f.ps);

    static const struct {
        uint32_t div;
        unsigned mul, step, interp;
        const char *name;
        unsigned base;
    } n[] = {{1, 2, 3, 1, "300ns", 5}, {1, 2, 13, 1, "1.30us", 7},   {1, 2, 1, 3, "33.3ns", 3},
             {1, 2, 1, 1, "100ns", 4}, {250, 1, 26, 1, "1.30ms", 16}, {2500, 1, 26, 1, "13.0ms", 19}, {19000, 1, 25, 1, "95.0ms", 22}};
    for (unsigned i = 0; i < sizeof n / sizeof n[0]; i++) {
        CHECK(timebase_fine_raw(n[i].div, n[i].mul, n[i].step, n[i].interp, &f), "%s refused", n[i].name);
        timebase_fine_set(&f);
        CHECK(!strcmp(timebase_name(TIMEBASE_FINE), n[i].name), "%s, not %s", timebase_name(TIMEBASE_FINE), n[i].name);
        CHECK(timebase_fine_base() == n[i].base, "%s: nearest %s", n[i].name, timebase_name(timebase_fine_base()));
    }
}

static void test_time(void) {
    struct scope_info si;
    struct scope_fine s;
    struct scope_window w;
    uint16_t before[256];
    scope_init();
    memcpy(before, regs, sizeof regs);
    CHECK(scope_fine_timebase(300000), "300 ns");
    CHECK(r32(0x12) == 1 && regs[0x14] == 2 && r32(0x1E) == 3 && r32(0x20) == 600 && regs[0x25] == 1 && regs[0x26] == 0,
          "300 ns: 12 %u 14 %u 1E %u 20 %u 25 %u", (unsigned)r32(0x12), regs[0x14], (unsigned)r32(0x1E), (unsigned)r32(0x20),
          regs[0x25]);
    CHECK(r32(0x1C) == 3549, "300 ns: 1C %u", (unsigned)r32(0x1C));
    CHECK(r32(0x15) == 0xFBE && r32(0x17) == 0xFC2, "300 ns: 15 %u 17 %u", (unsigned)r32(0x15), (unsigned)r32(0x17));
    CHECK((int32_t)r32(0x22) == -45 && regs[0x24] == 0, "300 ns: 22 %d 24 %u", (int)r32(0x22), regs[0x24]);
    CHECK(!strcmp(scope_timebase_name(), "300ns"), "shown as %s", scope_timebase_name());
    scope_info(&si);
    CHECK(si.timebase == TB_200NS && si.timebase < scope_timebase_count(), "the menus see %u", si.timebase);
    scope_window(&w);
    CHECK(w.rate_hz == 250e6 && w.step == 3, "window rate %g step %u", w.rate_hz, (unsigned)w.step);
    CHECK(scope_fine_shift(7) && (int32_t)r32(0x22) == -38, "shift +7: %d", (int)r32(0x22));
    scope_fine_shift(0);

    // 1.3 ms: a divider stock never writes, the exact rate, the trigger a division left of the centre
    CHECK(scope_fine_timebase(1300000000ULL) && r32(0x12) == 250 && regs[0x14] == 1 && r32(0x1E) == 26, "1.3 ms: 12 %u 1E %u",
          (unsigned)r32(0x12), (unsigned)r32(0x1E));
    scope_set_hoff(25);
    CHECK(r32(0x15) == 4031 - 25 * 26 && r32(0x17) == 4033 + 25 * 26, "+1 div: 15 %u 17 %u", (unsigned)r32(0x15),
          (unsigned)r32(0x17));
    CHECK(scope_hoff_setting() == 32, "the record keeps 1.3 ms as columns of 1 ms: %d", (int)scope_hoff_setting());
    scope_set_hoff(0);

    // The second channel takes 250 MS/s away and gives it back
    scope_fine_timebase(700000);
    scope_set_display(2, true);
    scope_fine_state(&s);
    CHECK(regs[0x14] == 1 && s.mul == 1 && s.ps == 800000 && r32(0x1E) == 4, "two channels: %llu ps, 14 %u 1E %u",
          (unsigned long long)s.ps, regs[0x14], (unsigned)r32(0x1E));
    CHECK(!scope_fine_raw(1, 2, 7, 1), "no 250 MS/s with two channels");
    scope_set_display(2, false);
    scope_fine_state(&s);
    CHECK(regs[0x14] == 2 && s.ps == 700000 && r32(0x1E) == 7, "one again: %llu ps", (unsigned long long)s.ps);

    // Stopped: pans at its own setup, refuses a new one
    scope_run(false);
    CHECK(!scope_fine_timebase(300000) && r32(0x1E) == 7, "stopped: refused");
    scope_set_hoff(10);
    CHECK(r32(0x1E) == 7 && r32(0x1C) == (8000 - 2100) / 2 - 1 + 70, "stopped pan: 1C %u", (unsigned)r32(0x1C));
    scope_run(true);
    scope_set_hoff(0);

    scope_set_roll(SCOPE_ROLL_ON);
    scope_fine_timebase(70000000000ULL);
    CHECK(regs[0x26] == 0, "a fine timebase never rolls");
    scope_set_roll(SCOPE_ROLL_AUTO);

    CHECK(scope_set_timebase(TB_1MS), "back to the list");
    scope_fine_off();
    for (unsigned i = 0; i < 256; i++) CHECK(regs[i] == before[i] || i == 0x11 || i == 0x2D, "reg %02X %04X, was %04X", i, regs[i], before[i]);
}

static void test_vertical(void) {
    uint16_t before[256];
    struct scope_fine s;
    scope_set_range(RANGE_500MV);
    scope_set_pos(1, 25);
    memcpy(before, regs, sizeof regs);
    uint16_t t59 = regs[0x59], t5a = regs[0x5A];
    CHECK(scope_fine_trim(-300, -290) && regs[0x59] == t59 - 300 && regs[0x5A] == t5a - 290, "trims %u %u", regs[0x59], regs[0x5A]);
    scope_fine_state(&s);
    CHECK(s.d59 == -300 && s.r59 == regs[0x59] && s.r5a == regs[0x5A], "state %d %u %u", s.d59, s.r59, s.r5a);
    CHECK(!scope_fine_trim(-1000, 0) && !scope_fine_trim(0, 3500) && regs[0x59] == t59 - 300, "out of 0-4095: refused, kept");
    regs[0xAE] = 0x55;
    scope_set_timebase(TB_1MS);
    CHECK(regs[0x59] == t59 - 300 && regs[0xAE] == 0x55, "a full setup keeps the trims, no relay pulse");

    CHECK(scope_fine_gain(1, 0x600) && regs[0x6C] == 0x600 && regs[0x6E] == 25 && regs[0x70] == (uint16_t)-25 &&
              regs[0x6D] == 0x400 && regs[0x6F] == 0, "gain while running: 6C %X 6E %d 70 %d", regs[0x6C], regs[0x6E],
          (int16_t)regs[0x70]);
    CHECK(!scope_fine_gain(1, 0xFF) && !scope_fine_gain(1, 0x1001) && !scope_fine_gain(3, 0x400), "gain limits");
    scope_run(false);
    scope_set_range(RANGE_200MV);
    CHECK(regs[0x6C] == 0x600 * 5 / 2, "stopped, 500 -> 200 mV: on top of the fine gain, 6C %X", regs[0x6C]);
    scope_set_range(RANGE_500MV);
    scope_run(true);

    scope_fine_off();
    for (unsigned i = 0; i < 256; i++) {
        if (i == 0x11 || i == 0x2D || i == 0xAE || i == 0x7F) continue;
        CHECK(regs[i] == before[i], "after OFF: reg %02X %04X, was %04X", i, regs[i], before[i]);
    }
}

// The trigger delay between the record's entries: a line through them, and those entries themselves
static void test_delay(void) {
    static uint8_t rec[0x674];
    static const struct { unsigned row, idx; int16_t coarse; } e[] = {{0, 5, 9}, {0, 7, 29}, {0, 8, 39}, {2, 5, 3}, {2, 7, 22}};
    for (unsigned i = 0; i < sizeof e / sizeof e[0]; i++) {
        unsigned off = 0x2BA + 0x90 * e[i].row + 4 * e[i].idx;
        rec[off] = (uint8_t)e[i].coarse;
        rec[off + 1] = (uint8_t)((uint16_t)e[i].coarse >> 8);
    }
    static const struct { double rate; unsigned zip; int want; } c[] = {
        {0.5, 10, -87}, {0.5, 20, -147}, {0.5, 25, -177}, {0.5, 15, -117}, {0.5, 22, -159}, {0.5, 26, -183}, {250, 10, -93}, {250, 20, -154}, {250, 15, -124}};
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        int got = (int)cal_tdelay_fine(rec, true, c[i].rate, c[i].zip, 1);
        CHECK(got == c[i].want, "%g MS/s, %u a column: %d, not %d", c[i].rate, c[i].zip, got, c[i].want);
    }
}

int main(void) {
    test_plan();
    test_time();
    test_vertical();
    test_delay();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
