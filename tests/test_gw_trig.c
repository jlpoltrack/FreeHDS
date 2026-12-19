// Our gateware's trigger kinds through scope.c and scope_hw_fh.c on the Verilated core (gw_model.h): each kind fires
// on a stream that should fire it and not on one that shouldn't, the pulse width's record meets its condition, holdoff
// spaces the triggers it counts, and T1, T2 and HOLD follow the trigger's sample when the timebase changes.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deepread.h"
#include "gw_model.h"
#include "scope.h"
#include "scope_hw.h"
#include "scope_priv.h"

uint8_t rec_image[0x674];  // zeroed: scope.c's fallbacks
static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

uint16_t fpga_read(uint8_t index) { return gw_read(index); }
void fpga_write(uint8_t index, uint16_t value) { gw_write(index, value); }
uint32_t board_millis(void) { return (uint32_t)(gw_time_ns() / 1000000U); }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) {
    if (!getenv("GW_DEBUG")) return;
    va_list ap;
    va_start(ap, fmt);
    printf("  log: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

// ---- CH1's stream: a period of PER clocks, LOW outside the shape, from clock GO on (low before) ----

enum shape { S_FLAT, S_PULSE, S_TRIANGLE, S_BURST, S_CODED };
static struct stim {
    enum shape shape;
    int per, width, low, high;  // clocks; ADC counts
    int every, wide;            // S_PULSE: every EVERY-th pulse WIDE clocks (0: none); S_BURST: EVERY edges per period
    int skew;                   // clocks the stream starts later
    uint64_t go;
} st;

static int value(uint64_t clock) {
    if (clock < st.go || st.shape == S_FLAT) return st.low;
    uint64_t t = clock - st.go, k = t / (uint64_t)st.per;
    int ph = (int)(t % (uint64_t)st.per);
    switch (st.shape) {
    case S_PULSE: return ph < (st.every && k % (uint64_t)st.every == 0 ? st.wide : st.width) ? st.high : st.low;
    case S_TRIANGLE: {  // up over WIDTH clocks, down over as many, LOW for the rest
        int up = ph < st.width ? ph : ph < 2 * st.width ? 2 * st.width - ph : 0;
        return st.low + (st.high - st.low) * up / st.width;
    }
    case S_BURST: return ph < st.every * st.width * 2 && (ph / st.width) % 2 == 0 ? st.high : st.low;
    default: return ph < 4 + (int)(k % 64) ? st.high : st.low;  // S_CODED: pulse k's width tells k (mod 64)
    }
}

static void adc(void *user, uint64_t clock, struct gw_adc *s) {
    (void)user;
    s->a_rise = s->a_fall = (uint8_t)(int8_t)value(clock);
    s->b_rise = s->b_fall = 0;
}

// ---- helpers ----

static bool stopped(void) {
    struct scope_info i;
    scope_info(&i);
    return i.state == SCOPE_STOP && !i.running;
}

// A Single on the stream ST (pulses from the capture's start on); true if it triggered within US microseconds
static bool single(struct stim s, uint32_t us) {
    st = s;
    st.go = UINT64_MAX;  // quiet until the capture has started
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    uint64_t end = gw_time_ns() + 5000000U;
    while ((fpga_read(0x1A) & 7) < 2 && gw_time_ns() < end) gw_run_clocks(8);
    st.go = gw_clocks() + 16 + (uint64_t)s.skew;
    end = gw_time_ns() + (uint64_t)us * 1000U;
    while (!stopped() && gw_time_ns() < end) scope_poll();
    return stopped();
}

static int8_t rec1[DEEP_LEN];
static struct scope_window win;

// The record of the Single that fired: the high run that ends (FROM_END) or starts at the trigger, in samples
static int run_at(bool from_end) {
    CHECK(deep_read(1, rec1, DEEP_LEN) == (int)DEEP_LEN);
    scope_window(&win);
    int i = (int)win.trig, n = 0;
    if (from_end) {
        while (i > 0 && rec1[i] <= 0) i--;  // the last high sample before the closing crossing
        while (i > 0 && rec1[i] > 0) i--, n++;
    } else {
        while (i < (int)DEEP_LEN - 1 && rec1[i] <= 0) i++;
        while (i < (int)DEEP_LEN - 1 && rec1[i] > 0) i++, n++;
    }
    return n;
}

static int32_t uv(int counts) { return counts * 8000; }  // 200 mV/div: 25 counts a division, 8 mV a count

static uint32_t reg32(uint8_t lo) { return fpga_read(lo) | (uint32_t)fpga_read((uint8_t)(lo + 1)) << 16; }

static void boot(void) {
    CHECK(gw_open(NULL));
    while (fpga_read(0x49) != 1) {}  // fpga_wait_ready
    scope_init();
    CHECK(scope_hw == &scope_hw_fh && scope_can_trig_kinds());
    scope_set_range_ch(1, 4);  // 200 mV/div
    scope_set_range_ch(2, 4);
    scope_settled();
    scope_set_probe(1, 1);
    scope_set_probe(2, 1);
    gw_adc_source(adc, NULL);
    scope_set_display(2, true);  // two channels at 5 us/div: a sample a clock, 8 ns
    scope_set_timebase(9);
    scope_set_trigger_uv(0);
}

// ---- tests ----

static void edge_and_pulse(void) {
    const struct stim flat = {.shape = S_FLAT, .low = -60};
    const struct stim square = {.shape = S_PULSE, .per = 200, .width = 100, .low = -60, .high = 60};
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE));
    CHECK((fpga_read(0x30) >> 4 & 7) == 0);
    CHECK(single(square, 300));
    CHECK(!single(flat, 300));

    // Pulse width over 1 us (126 samples or more): 50-clock pulses don't; every fourth 200 clocks wide fires,
    // the record's pulse before the trigger as wide
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE) && scope_set_trig_when(SCOPE_WHEN_GREATER));
    CHECK(scope_set_trig_time(false, 1000));
    CHECK((fpga_read(0x30) >> 4 & 7) == 1 && fpga_read(0x34) == 1 && reg32(0x35) == 126);
    struct stim narrow = {.shape = S_PULSE, .per = 400, .width = 50, .low = -60, .high = 60};
    CHECK(!single(narrow, 300));
    struct stim some_wide = narrow;
    some_wide.every = 4, some_wide.wide = 200;
    CHECK(single(some_wide, 300));
    int w = run_at(true);
    printf("pulse > 1 us: fired, the pulse before the trigger %d samples\n", w);
    CHECK(w >= 195 && w <= 205);

    // Less than 300 ns (under 38 samples): 50-clock pulses don't, 20-clock ones do
    CHECK(scope_set_trig_when(SCOPE_WHEN_LESS) && scope_set_trig_time(true, 300));
    CHECK(fpga_read(0x34) == 0 && reg32(0x35) == 38);
    CHECK(!single(narrow, 300));
    struct stim short_p = narrow;
    short_p.width = 20;
    CHECK(single(short_p, 300));
    w = run_at(true);
    printf("pulse < 300 ns: fired, the pulse %d samples\n", w);
    CHECK(w >= 18 && w <= 22);

    // Inside 400 ns to 1 us (51 to 125 samples): 20 and 200 clocks don't, 80 among them does
    CHECK(scope_set_trig_when(SCOPE_WHEN_INSIDE) && scope_set_trig_time(false, 400) && scope_set_trig_time(true, 1000));
    CHECK(fpga_read(0x34) == 2 && reg32(0x35) == 51 && reg32(0x37) == 125);
    struct stim outside = {.shape = S_PULSE, .per = 400, .width = 20, .low = -60, .high = 60, .every = 2, .wide = 200};
    CHECK(!single(outside, 300));
    struct stim mixed = outside;
    mixed.every = 3, mixed.wide = 80;
    CHECK(single(mixed, 300));
    w = run_at(true);
    printf("pulse inside 400 ns-1 us: fired, the pulse %d samples\n", w);
    CHECK(w >= 78 && w <= 82);
}

// Runt, window and slope between -20 and +40 counts (the second level set below the first, as either may be)
static void two_levels(void) {
    scope_set_trigger_uv(uv(40));
    CHECK(scope_set_trig_kind(SCOPE_TK_RUNT));
    CHECK(scope_set_trigger2_uv(uv(-20)));
    CHECK((int8_t)fpga_read(0x31) == 40 && (int8_t)fpga_read(0x33) == -20);
    CHECK((fpga_read(0x30) >> 4 & 7) == 2);
    struct stim full = {.shape = S_PULSE, .per = 200, .width = 80, .low = -60, .high = 70};
    struct stim runt = full;
    runt.high = 10;
    CHECK(!single(full, 300));
    CHECK(single(runt, 300));

    CHECK(scope_set_trig_kind(SCOPE_TK_WINDOW));
    struct stim below = full;  // between -60 and -40: never in the band
    below.high = -40;
    struct stim enters = full;
    enters.high = 0;
    CHECK(!single(below, 300));
    CHECK(single(enters, 300));

    // Slope from -20 to +40 taking 400 ns or more (51 samples): over 15 clocks no, over 150 yes
    CHECK(scope_set_trig_kind(SCOPE_TK_SLOPE) && scope_set_trig_when(SCOPE_WHEN_GREATER));
    CHECK(scope_set_trig_time(false, 400));
    CHECK(fpga_read(0x34) == 1 && reg32(0x35) == 51);
    struct stim fast = {.shape = S_TRIANGLE, .per = 600, .width = 30, .low = -70, .high = 70};
    struct stim slow = fast;
    slow.width = 300;
    CHECK(!single(fast, 300));
    CHECK(single(slow, 300));
    scope_set_trigger_uv(0);
}

// Timeout: high for 2 us (250 samples) after rising; the Nth edge: the third rising edge after 2 us without one
static void timeout_and_nth(void) {
    CHECK(scope_set_trig_kind(SCOPE_TK_TIMEOUT) && scope_set_trig_time(false, 2000));
    CHECK((fpga_read(0x30) >> 4 & 7) == 5 && reg32(0x35) == 250);
    struct stim brief = {.shape = S_PULSE, .per = 200, .width = 100, .low = -60, .high = 60};
    struct stim held = {.shape = S_PULSE, .per = 600, .width = 400, .low = -60, .high = 60};
    CHECK(!single(brief, 300));
    CHECK(single(held, 300));
    int w = run_at(true);
    printf("timeout 2 us: fired, high %d samples up to the trigger\n", w);
    CHECK(w >= 249 && w <= 252);

    CHECK(scope_set_trig_kind(SCOPE_TK_NTH) && scope_set_nth(3));
    CHECK((fpga_read(0x30) >> 4 & 7) == 6 && fpga_read(0x3B) == 3 && reg32(0x35) == 250);
    struct stim two = {.shape = S_BURST, .per = 700, .width = 20, .low = -60, .high = 60, .every = 2};
    struct stim three = two;
    three.every = 3;
    CHECK(!single(two, 300));
    CHECK(single(three, 300));
    CHECK(scope_set_nth(SCOPE_TRIG_NTH_DEFAULT));
}

// Holdoff: an edge every 800 ns, pulse k of 4 + k % 64 clocks. Without it the trigger is the first pulse after the
// arming, k0; with it the triggers counted from the first after the start (pulse 0) are HOLD samples apart at least,
// so the one taken is the first multiple of 13 (10 us) or 4 (3 us) from k0. Three skews move k0.
static void holdoff(void) {
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE));
    static const struct {
        uint32_t ns;
        unsigned hold, every;
    } cases[] = {{10000, 1250, 13}, {3000, 375, 4}};
    for (int skew = 0; skew < 300; skew += 100) {
        const struct stim coded = {.shape = S_CODED, .per = 100, .low = -60, .high = 60, .skew = skew};
        CHECK(scope_set_holdoff(0));
        CHECK(single(coded, 300));
        int k0 = run_at(false) - 4;
        for (unsigned c = 0; c < 2; c++) {
            int every = (int)cases[c].every, want = (k0 + every - 1) / every * every;
            CHECK(scope_set_holdoff(cases[c].ns));
            CHECK(reg32(0x39) == cases[c].hold);
            CHECK(single(coded, 300));
            int k = run_at(false) - 4;
            printf("skew %d: holdoff %u ns, the trigger on pulse %d (without: %d, want %d)\n", skew,
                   (unsigned)cases[c].ns, k, k0, want);
            CHECK(k == want);
        }
    }
    CHECK(scope_set_holdoff(0) && reg32(0x39) == 0);
}

// T1, T2 and HOLD in the trigger's samples: 8 ns with two channels at 5 us/div, 4 ns with one interleaved
static void recomputed(void) {
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE) && scope_set_trig_when(SCOPE_WHEN_INSIDE));
    CHECK(scope_set_trig_time(false, 1000) && scope_set_trig_time(true, 3000) && scope_set_holdoff(2000));
    scope_set_sweep(SCOPE_SWEEP_AUTO);  // running: each capture's start writes the counts
    CHECK(scope_trig_step_ns() == 8 && reg32(0x35) == 126 && reg32(0x37) == 375 && reg32(0x39) == 250);
    scope_set_display(2, false);
    scope_set_timebase(5);  // one channel at 200 ns/div: interleaved
    for (int k = 0; k < 200; k++) scope_poll();
    printf("one channel, 200 ns/div: the trigger's sample %u ns, T1 %u, T2 %u, HOLD %u\n", scope_trig_step_ns(),
           (unsigned)reg32(0x35), (unsigned)reg32(0x37), (unsigned)reg32(0x39));
    CHECK(scope_trig_step_ns() == 4 && (fpga_read(0x11) & 3) == 2);
    CHECK(reg32(0x35) == 251 && reg32(0x37) == 750 && reg32(0x39) == 500);
    scope_set_display(2, true);
    scope_set_timebase(9);
    for (int k = 0; k < 200; k++) scope_poll();
    CHECK(scope_trig_step_ns() == 8 && reg32(0x35) == 126 && reg32(0x37) == 375 && reg32(0x39) == 250);
    CHECK(scope_set_holdoff(0) && scope_set_trig_kind(SCOPE_TK_EDGE));
    CHECK((fpga_read(0x30) >> 4 & 7) == 0);
}

int main(void) {
    boot();
    edge_and_pulse();
    two_levels();
    timeout_and_nth();
    holdoff();
    recomputed();
    gw_close();
    printf("gw_trig: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
