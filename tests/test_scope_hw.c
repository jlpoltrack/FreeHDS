// Host test of the scope backend's choice (scope_hw.c): ours only for ID0 FH, ID1 DS and READY 1, read in that order
// first in scope_init; anything else gets stock's backend and its boot setup. Stock's scope_display and scope_fresh_ms
// against the arithmetic scope_ui.c and zoyi_scpi.c had before they moved into the backend (98750be8). Ours on a fake
// ACQ_STATUS: a Stop during a capture of more than 1 s waits for it without blocking, a second Stop drops it; record
// reads (deepread.c) during it refused without a restart; a mode change stops at once; a Stop in Normal waits for the
// trigger, and after a late trigger for the post-trigger time.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "deepread.h"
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
static uint32_t nreads, nwrites, first_writes[2], starts;  // starts: ours' CMD_START (10 = 1)
static bool logged_ours;

static uint32_t clock_ms;  // a millisecond a call; a test may jump it
static uint16_t acq_status;  // ours: ACQ_STATUS (1A)
uint32_t board_millis(void) { return clock_ms++; }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { logged_ours = logged_ours || strstr(fmt, "FreeHDS gateware") != NULL; }

void fpga_write(uint8_t r, uint16_t v) {
    if (nwrites < 2) first_writes[nwrites] = (uint32_t)r << 16 | v;
    nwrites++;
    starts += ids[2] == 1 && r == 0x10 && v == 1;
}

uint16_t fpga_read(uint8_t r) {
    if (nreads < sizeof reads) reads[nreads] = r;
    nreads++;
    if (ids[2] == 1 && (r == 0x05 || r == 0x1A)) return r == 0x05 ? 1 : acq_status;  // ours: map 1, the capture's state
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

static bool stopped(void) {
    struct scope_info i;
    scope_info(&i);
    return !i.running && i.state == SCOPE_STOP && !i.stopping;
}

// Ours, one channel's 64K at 10 ms/div: a capture of over a second writes over the shown record. A Stop during it
// returns at once and waits for it (state READY, as a Single armed shows) however long it runs; a second Stop drops it.
static void long_stop(void) {
    scope_init();
    scope_settled();
    unsigned tb = 0;
    while (tb < scope_timebase_count() && strcmp(scope_timebase_name_of(tb), "10ms") != 0) tb++;
    scope_set_display(2, false);
    CHECK(scope_set_roll(SCOPE_ROLL_OFF) && scope_set_timebase(tb) && scope_set_depth(65536));
    CHECK(scope_fresh_ms() > 1000);
    acq_status = 3;  // armed, then filling: no record yet
    for (int k = 0; k < 10 && !scope_busy_ms(); k++) {  // an attenuator change settles first (100 ms)
        clock_ms += 200;
        scope_poll();
    }
    CHECK(scope_busy_ms() > 1000 && !scope_has_record());
    uint32_t t0 = clock_ms;
    scope_run(false);
    struct scope_info i;
    scope_info(&i);
    printf("ours, Stop during a 64K capture at 10 ms/div: %lu ms in the call, stopping %d\n",
           (unsigned long)(clock_ms - t0), i.stopping);
    CHECK(clock_ms - t0 < 20 && i.running && i.stopping && !scope_pause(true));
    clock_ms += 1500;  // the capture runs on past a second
    for (int k = 0; k < 5; k++) scope_poll();
    scope_info(&i);
    CHECK(i.running && i.stopping && i.state == SCOPE_READY);
    unsigned stops = i.stops;
    acq_status = 0x1D;  // done, ready, triggered: its record
    scope_poll();
    scope_info(&i);
    CHECK(stopped() && scope_has_record() && i.stops == stops + 1 && scope_busy_ms() == 0);
    // Run again: the next capture writes over that record; a second Stop drops it at once, with no record left
    scope_run(true);
    acq_status = 3;
    scope_poll();
    scope_run(false);
    scope_info(&i);
    CHECK(i.running && i.stopping && !scope_has_record());
    t0 = clock_ms;
    scope_run(false);
    uint32_t dt = clock_ms - t0;
    scope_poll();
    CHECK(stopped() && !scope_has_record() && dt < 20);
    // A Stop whose record isn't wanted (another screen) never waits either
    scope_run(true);
    scope_poll();
    t0 = clock_ms;
    scope_stop_now();
    dt = clock_ms - t0;
    scope_poll();
    CHECK(stopped() && dt < 20);
    scope_set_depth(8000);
}

// Three record reads 500 ms apart (the decoder's tick), each refused; true if none restarted the capture
static bool three_reads(void) {
    uint32_t s0 = starts;
    int8_t a[64];
    bool refused = true;
    for (int k = 0; k < 3; k++) {
        clock_ms += 500;
        scope_poll();
        refused = refused && deep_read_at(1, a, 0, sizeof a) == -1;
    }
    return refused && starts == s0;
}

// Review of 316c12f7, the same capture: a read refused restarted it (a full setup), so it never completed and a Stop
// waiting for it never ended. A mode change during the wait stops at once (it restarted the run). A Stop waits also
// for a capture past its time, armed (Normal, no trigger: a second Stop drops it) or after a late trigger (review of
// 5bedc87a: both stopped at once; provisional, 2026-12-19: chosen for the owner, to confirm).
static void long_reads(void) {
    scope_set_depth(65536);
    scope_set_sweep(SCOPE_SWEEP_AUTO);  // runs
    acq_status = 3;
    scope_poll();
    uint32_t busy = scope_busy_ms();
    CHECK(busy > 1000 && three_reads() && scope_busy_ms() < busy - 1000);
    uint32_t s0 = starts;
    acq_status = 0x1D;
    scope_poll();
    CHECK(scope_busy_ms() == 0 && starts == s0);  // taken; the next capture waits for the trace pass (at most 50 ms)
    clock_ms += 60;
    scope_poll();
    CHECK(starts == s0 + 1);
    acq_status = 3;  // a Stop waits for that one, through the reads
    scope_poll();
    scope_run(false);
    struct scope_info i;
    scope_info(&i);
    CHECK(i.stopping && three_reads());
    acq_status = 0x1D;
    scope_poll();
    CHECK(stopped() && scope_has_record());
    // Peak chosen while a Stop waits: stopped at once, not running again
    scope_run(true);
    acq_status = 3;
    scope_poll();
    scope_run(false);
    scope_set_acq(SCOPE_ACQ_PEAK);
    scope_poll();
    CHECK(stopped());
    scope_set_acq(SCOPE_ACQ_SAMPLE);
    // Normal armed past its time: the Stop waits (READY), a second drops the capture
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    acq_status = 3;
    scope_poll();
    clock_ms += scope_fresh_ms() + 100;
    CHECK(scope_busy_ms() == UINT32_MAX);
    scope_run(false);
    scope_poll();
    scope_info(&i);
    CHECK(i.running && i.stopping && i.state == SCOPE_READY);
    scope_run(false);
    scope_poll();
    CHECK(stopped() && !scope_has_record());
    // Normal, triggered late (past fresh_ms): the post-trigger time left (half the record at h 0), the Stop waits and
    // ends with the record
    scope_run(true);
    CHECK(scope_set_hoff(0));  // running: a full setup (stopped, the pan's limits)
    acq_status = 3;
    scope_poll();
    clock_ms += scope_fresh_ms() + 100;
    acq_status = 4;  // after the trigger
    scope_poll();
    uint32_t post = scope_busy_ms();
    printf("ours, Normal triggered late: %lu ms left of %lu\n", (unsigned long)post, (unsigned long)scope_fresh_ms());
    CHECK(post > scope_fresh_ms() / 3 && post < scope_fresh_ms() && post != UINT32_MAX);
    scope_run(false);
    scope_poll();
    scope_info(&i);
    CHECK(i.running && i.stopping);
    unsigned stops = i.stops;
    acq_status = 0x1D;
    scope_poll();
    scope_info(&i);
    CHECK(stopped() && scope_has_record() && i.stops == stops + 1);
    // Review of c322ef60: Single armed past its time, a Stop waits; the record arriving then is the Single's (counted,
    // so Save on Single fires), not a plain Stop's
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    acq_status = 3;
    scope_poll();
    clock_ms += scope_fresh_ms() + 100;
    CHECK(scope_busy_ms() == UINT32_MAX);
    scope_run(false);
    scope_poll();
    scope_info(&i);
    CHECK(i.running && i.stopping);
    unsigned singles = i.singles;
    acq_status = 0x1D;
    scope_poll();
    scope_info(&i);
    CHECK(stopped() && scope_has_record() && i.singles == singles + 1);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_set_depth(8000);
}

static unsigned tb_named(const char *name) {
    unsigned tb = 0;
    while (tb < scope_timebase_count() && strcmp(scope_timebase_name_of(tb), name) != 0) tb++;
    return tb;
}

// A Stop that finds the capture complete and stopped, the capture's record kept
static bool stop_waits_for_record(void) {
    struct scope_info i;
    scope_run(false);
    scope_poll();
    scope_info(&i);
    bool waited = i.running && i.stopping;
    acq_status = 0x1D;
    scope_poll();
    return waited && stopped() && scope_has_record();
}

// Review of c322ef60: with no record a short capture counted as not over, so a Stop stopped at once and kept none:
// a restart after a long capture had dropped the record, and the first capture after a kind change out of roll
static void no_record_waits(void) {
    scope_run(true);
    CHECK(scope_set_depth(65536));
    acq_status = 3;
    scope_poll();
    CHECK(!scope_has_record());
    CHECK(scope_set_depth(8000));  // a restart at 8K: the record is already gone
    scope_poll();
    CHECK(!scope_has_record() && scope_busy_ms() > 0 && stop_waits_for_record());
    scope_run(true);
    CHECK(scope_set_roll(SCOPE_ROLL_AUTO) && scope_set_timebase(tb_named("100ms")));  // Edge rolls
    acq_status = 3;
    scope_poll();
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE));  // triggered records: roll's ring is no record of theirs
    scope_poll();
    CHECK(!scope_has_record() && scope_busy_ms() > 0 && stop_waits_for_record());
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE) && scope_set_roll(SCOPE_ROLL_OFF) && scope_set_timebase(tb_named("10ms")));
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
    long_stop();
    long_reads();
    no_record_waits();

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
