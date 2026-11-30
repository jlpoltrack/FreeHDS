// Host test of src/timebase.c against stock's register writes per timebase (Tools-Bench
// out/firmware/sweep-timebase.txt, emulated, CH1 only, 8K), its names and rate strings, and the menu's list.
#include <stdio.h>
#include <string.h>

#include "cal.h"
#include "oscfmt.h"
#include "timebase.h"
#include "ui/menu_scope.h"

static int failures, checks;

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

static const struct {
    const char *name, *rate;  // header SCALE, SAMPLERATE
    uint32_t div;             // 12/13
    uint16_t mul;             // 14
    uint32_t start, step, count;  // 1C, 1E, 20
    uint16_t interp;          // 25
    int r22;
    uint16_t r24;
    bool roll;  // 26
} want[TIMEBASE_COUNT] = {
    {"5.0ns", "250MSa/s", 1, 2, 0xF97, 1, 300, 20, -66, 0xFFFA, false},
    {"10ns", "250MSa/s", 1, 2, 0xF90, 1, 300, 10, -55, 0x0005, false},
    {"20ns", "250MSa/s", 1, 2, 0xF81, 1, 300, 5, -76, 0, false},
    {"50ns", "250MSa/s", 1, 2, 0xF54, 1, 300, 2, -137, 0, false},
    {"100ns", "250MSa/s", 1, 2, 0xF09, 1, 300, 1, -46, 0, false},
    {"200ns", "250MSa/s", 1, 2, 0xE73, 2, 600, 1, -49, 0, false},
    {"500ns", "250MSa/s", 1, 2, 0xCB1, 5, 600, 1, -64, 0, false},
    {"1.0us", "250MSa/s", 1, 2, 0x9C3, 10, 600, 1, -93, 0, false},
    {"2.0us", "250MSa/s", 1, 2, 0x3E7, 20, 600, 1, -154, 0, false},
    {"5.0us", "125MSa/s", 1, 1, 0x0F9, 25, 600, 1, -177, 0, false},
    {"10us", "62.5MSa/s", 2, 1, 0x0F9, 25, 600, 1, -177, 0, false},
    {"20us", "25MSa/s", 5, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"50us", "12.5MSa/s", 10, 1, 0x0F9, 25, 600, 1, -177, 0, false},
    {"100us", "5MSa/s", 25, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"200us", "2.5MSa/s", 50, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"500us", "1MSa/s", 125, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"1.0ms", "500KSa/s", 250, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"2.0ms", "250KSa/s", 500, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"5.0ms", "100KSa/s", 1250, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"10ms", "50KSa/s", 2500, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"20ms", "25KSa/s", 5000, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"50ms", "10KSa/s", 12500, 1, 0x3E7, 20, 600, 1, -147, 0, false},
    {"100ms", "5KSa/s", 25000, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"200ms", "2.5KSa/s", 50000, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"500ms", "1KSa/s", 0x1E847, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"1.0s", "500Sa/s", 0x3D08F, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"2.0s", "250Sa/s", 0x7A11F, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"5.0s", "100Sa/s", 0x1312D0, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"10s", "50Sa/s", 0x2625A0, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"20s", "25Sa/s", 0x4C4B40, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"50s", "10Sa/s", 0xBEBC20, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"100s", "5Sa/s", 0x17D7840, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"200s", "2.5Sa/s", 0x2FAF080, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"500s", "1Sa/s", 0x7735940, 1, 0x7CF, 20, 600, 1, -147, 0, true},
    {"1000s", "0.5Sa/s", 0xEE6B280, 1, 0x7CF, 20, 600, 1, -147, 0, true},
};

static char outbuf[64];
static const char *rate_str(double r) {
    scpi_out_t o = {.buf = outbuf, .cap = sizeof outbuf - 1};
    oscfmt_rate(&o, r);
    outbuf[o.len] = 0;
    return outbuf;
}

// Stock's name in the menu's style: no ".0", micro sign for u
static void menu_style(const char *s, char *d, size_t n) {
    size_t o = 0;
    for (; *s && o + 3 < n; s++) {
        if (s[0] == '.' && s[1] == '0') {
            s++;
        } else if (*s == 'u') {
            for (const char *m = UI_MICRO; *m; m++) d[o++] = *m;
        } else {
            d[o++] = *s;
        }
    }
    d[o] = 0;
}

static void test_table(void) {
    for (unsigned i = 0; i < TIMEBASE_COUNT; i++) {
        struct timebase_acq a;
        timebase_acq(i, true, &a);
        const char *n = want[i].name;
        CHECK(!strcmp(timebase_name(i), n), "%u name %s", i, timebase_name(i));
        CHECK(a.div == want[i].div, "%s 12 %u", n, a.div);
        CHECK(a.mul == want[i].mul, "%s 14 %u", n, a.mul);
        CHECK(a.start == want[i].start, "%s 1C %X", n, a.start);
        CHECK(a.step == want[i].step, "%s 1E %u", n, a.step);
        CHECK(a.count == want[i].count, "%s 20 %u", n, a.count);
        CHECK(a.interp == want[i].interp, "%s 25 %u", n, a.interp);
        CHECK(a.roll == want[i].roll, "%s 26 %d", n, a.roll);
        CHECK(a.pre == (a.mul == 2 ? 0xFBEU : 0xFBFU) && a.post == (a.mul == 2 ? 0xFC2U : 0xFC1U), "%s 15/17", n);
        CHECK(!strcmp(rate_str(timebase_rate(i, true)), want[i].rate), "%s rate %s", n, outbuf);
        int32_t r22;
        uint16_t r24;
        timebase_fallback_shift(i, &r22, &r24);
        CHECK(r22 == want[i].r22 && r24 == want[i].r24, "%s fallback %d %04X", n, (int)r22, r24);
        CHECK(timebase_find(timebase_seconds(i)) == (int)i, "%s find", n);
        CHECK(timebase_verified(i) == (i == 9 || i == 11 || i == TIMEBASE_BOOT), "%s verified", n);
    }
    CHECK(!strcmp(timebase_name(TIMEBASE_BOOT), "1.0ms"), "boot");
    CHECK(timebase_find(3e-3) == -1 && timebase_find(0) == -1 && timebase_find(2e3) == -1, "no such step");
    CHECK(timebase_find(2e-5) == 11 && timebase_find(1e3) == 34 && timebase_find(5e-9) == 0, "find");
}

// Two channels: no 250 MS/s; the window follows from 125 MS/s (stock at 1 us: 14 = 1, 1E = 5, 1C = CB1)
static void test_two_channels(void) {
    struct timebase_acq a;
    timebase_acq(7, false, &a);
    CHECK(a.mul == 1 && a.step == 5 && a.start == 0xCB1 && a.count == 600 && a.pre == 0xFBF, "1us two");
    CHECK(!strcmp(rate_str(timebase_rate(7, false)), "125MSa/s"), "1us two rate %s", outbuf);
    timebase_acq(0, false, &a);
    CHECK(a.mul == 1 && a.step == 1 && a.interp == 40 && a.count == 300, "5ns two: interp %u", a.interp);
    timebase_acq(16, false, &a);
    CHECK(a.mul == 1 && a.div == 250 && a.start == 0x3E7, "1ms two");
}

static void test_rate_strings(void) {
    CHECK(!strcmp(rate_str(0.025), "0.025Sa/s"), "%s", outbuf);
    CHECK(!strcmp(rate_str(1.25e3), "1.25KSa/s"), "%s", outbuf);
    CHECK(!strcmp(rate_str(1e9), "1GSa/s"), "%s", outbuf);
    CHECK(!strcmp(rate_str(999), "999Sa/s"), "%s", outbuf);
}

static void test_menu(void) {
    unsigned n = 0;
    while (ui_timebase_names[n]) n++;
    CHECK(n == TIMEBASE_COUNT, "menu has %u timebases", n);
    for (unsigned i = 0; i < n && i < TIMEBASE_COUNT; i++) {
        char s[16];
        menu_style(timebase_name(i), s, sizeof s);
        CHECK(!strcmp(s, ui_timebase_names[i]), "menu %u: %s, want %s", i, ui_timebase_names[i], s);
    }
}

// The trigger delay cal.c computes from this unit's record for each window equals stock's (needs the dump)
static void test_tdelay(const char *path) {
    static uint8_t rec[CAL_REC_LEN];
    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, 0x7D800, SEEK_SET) || fread(rec, 1, sizeof rec, f) != sizeof rec) {
        printf("no record at %s: trigger-delay check skipped\n", path);
        if (f) fclose(f);
        return;
    }
    fclose(f);
    for (unsigned i = 0; i < TIMEBASE_COUNT; i++) {
        struct timebase_acq a;
        struct cal_tdelay d;
        timebase_acq(i, true, &a);
        bool ok = cal_tdelay(rec, a.rate_msps, a.step, a.interp, true, 0, &d);
        CHECK(ok && d.shift == want[i].r22 && d.r24 == want[i].r24, "%s cal 22 %d 24 %04X", want[i].name,
              (int)d.shift, d.r24);
    }
}

int main(int argc, char **argv) {
    test_table();
    test_two_channels();
    test_rate_strings();
    test_menu();
    test_tdelay(argc > 1 ? argv[1] : BENCH_FLASH);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
