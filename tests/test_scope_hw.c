// Host test of the scope backend's choice (scope_hw.c): ours only for ID0 FH, ID1 DS and READY 1, read in that order
// first in scope_init; anything else gets stock's backend and its boot setup. Stock's scope_display and scope_fresh_ms
// against the arithmetic scope_ui.c and zoyi_scpi.c had before they moved into the backend (98750be8).
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "scope.h"
#include "scope_hw.h"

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

static uint16_t ids[3];  // what 00, 04 and 49 answer
static uint8_t reads[4];
static uint32_t nreads, nwrites, first_writes[2];
static bool logged_ours;

uint32_t board_millis(void) {
    static uint32_t t;
    return t++;
}
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { logged_ours = logged_ours || strstr(fmt, "FreeHDS gateware") != NULL; }

void fpga_write(uint8_t r, uint16_t v) {
    if (nwrites < 2) first_writes[nwrites] = (uint32_t)r << 16 | v;
    nwrites++;
}

uint16_t fpga_read(uint8_t r) {
    if (nreads < sizeof reads) reads[nreads] = r;
    nreads++;
    return r == 0x00 ? ids[0] : r == 0x04 ? ids[1] : r == 0x49 ? ids[2] : r == 0x3B || r == 0x4E ? 1 : 0;
}

// scope_ui.c's record_view and zoyi_scpi.c's fresh_ms before 98750be8, from scope_window
static bool old_display(struct scope_display *d, float *rate) {
    unsigned tb = scope_timebase_applied();
    *rate = (float)scope_timebase_rate_hz(tb);
    struct scope_window w;
    scope_window(&w);
    if (w.roll || !w.len) return false;
    d->map_len = w.len;
    d->map_trig = w.trig >= 0 ? (int32_t)w.trig : -1;
    if (scope_timebase_ns(tb) >= 100 && w.step >= 1) {
        d->map_start = w.start;
        d->map_span = (int32_t)(w.step * w.columns);
    } else {
        float col = (float)scope_timebase_ns(tb) * 1e-9f / 25.0f * (float)w.rate_hz;  // samples per column
        d->map_start = (int32_t)((float)w.trig - (float)(150 - scope_hoff_shown()) * col);
        d->map_span = (int32_t)(col * 300.0f + 0.5f);
    }
    return true;
}
static uint32_t old_fresh_ms(void) {
    struct scope_window w;
    scope_window(&w);
    if (w.roll || !(w.rate_hz > 0)) return 0;
    float rec_ms = (float)w.len * 1000.0f / (float)w.rate_hz;
    return (uint32_t)(rec_ms * 1.125f) + 5U;
}

// Every timebase, both channel sets, offsets in and past the record, running and stopped
static void stock_display_same(void) {
    static const int32_t hs[] = {0, 37, -120, 2000, -3900};
    unsigned cases = 0, bad = 0;
    for (int two = 0; two < 2; two++) {
        scope_set_display(2, two);
        for (unsigned tb = 0; tb < scope_timebase_count(); tb++) {
            scope_set_timebase(tb);
            for (unsigned k = 0; k < sizeof hs / sizeof hs[0]; k++) {
                for (int run = 1; run >= 0; run--) {
                    scope_run(run);
                    scope_set_hoff(hs[k]);
                    struct scope_display d, o = {0};
                    float rate;
                    scope_display(&d);
                    bool map = old_display(&o, &rate);
                    int32_t h = scope_hoff_shown();
                    bool same = d.trig_x == -h && d.s_per_col == (float)scope_timebase_ns(tb) / 25e9f &&
                                d.rate_hz == rate && (map ? d.map_len == o.map_len && d.map_trig == o.map_trig &&
                                                                d.map_start == o.map_start && d.map_span == o.map_span
                                                          : d.map_len == 0) &&
                                scope_fresh_ms() == old_fresh_ms();
                    bad += !same;
                    cases++;
                }
            }
        }
    }
    scope_run(true);
    printf("stock display: %u cases, %u differ\n", cases, bad);
    CHECK(cases > 500 && bad == 0);
}

int main(void) {
    static const uint16_t others[][3] = {{0, 0, 1}, {0xFFFF, 0xFFFF, 0xFFFF}, {0x4453, 0x4648, 1}, {0x4648, 0, 1},
                                         {0, 0x4453, 1}, {0x4648, 0x4454, 1}, {0x4649, 0x4453, 1},
                                         {0x4648, 0x4648, 1}, {0x4648, 0x4453, 0}, {0x4648, 0x4453, 0x4453}};
    CHECK(scope_hw_ours(0x4648, 0x4453, 1));
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
        CHECK(!scope_hw_ours(others[i][0], others[i][1], others[i][2]));
    }
    CHECK(scope_hw == &scope_hw_stock);  // before the choice too: calls before scope_init

    ids[0] = 0x4648;  // our IDs but READY 0: stock's boot
    ids[1] = 0x4453;
    scope_init();
    CHECK(nreads >= 3 && reads[0] == 0x00 && reads[1] == 0x04 && reads[2] == 0x49);
    CHECK(scope_hw == &scope_hw_stock && !logged_ours);
    uint32_t n;
    scope_trace(&n);
    CHECK(n == 220 && nwrites == 220 && first_writes[0] == 0xB80001 && first_writes[1] == 0xF80001);
    stock_display_same();
    // what only ours offers is refused under stock's: high resolution, record lengths other than 8000
    CHECK(!scope_can_hires() && !scope_set_acq(SCOPE_ACQ_HRES) && scope_acq() == SCOPE_ACQ_SAMPLE);
    CHECK(!scope_can_depth() && !scope_set_depth(65536) && scope_set_depth(8000) && scope_depth_max() == 8000);
    CHECK(scope_set_acq(SCOPE_ACQ_PEAK) && scope_peak() && scope_set_acq(SCOPE_ACQ_SAMPLE));

    ids[2] = 1;  // all three: ours (its boot on the model: test_gw_scope.c)
    nreads = 0;
    scope_hw_choose();
    CHECK(nreads == 3 && reads[0] == 0x00 && reads[1] == 0x04 && reads[2] == 0x49);
    CHECK(scope_hw == &scope_hw_fh && logged_ours);
    CHECK(scope_can_hires() && scope_can_depth() && scope_depth_max() == 65536);

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
