// scope.c and scope_hw_fh.c through scope.h on our gateware's Verilated core (gw_model.h): boot, every range's pins,
// captures of known ADC streams, Single, the screen readout, the traces on the panel, roll, the attenuator's timing.
#include <math.h>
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

static uint16_t att_writes[16];
static unsigned n_att;

uint16_t fpga_read(uint8_t index) { return gw_read(index); }
void fpga_write(uint8_t index, uint16_t value) {
    if (index == 0x60 && n_att < 16) att_writes[n_att++] = value;
    gw_write(index, value);
}
uint32_t board_millis(void) { return (uint32_t)(gw_time_ns() / 1000000U); }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("  log: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

// ---- the ADC's streams: per channel a sine (or nothing), interleaved B half a clock late ----

static struct {
    double period, amp, phase;  // clocks; counts
    bool on;
} sig[2];

// Whole periods, t taken modulo one: the stream and the search below compute each value alike
static int8_t sample(int k, double t) {
    if (!sig[k].on) return 0;
    double v = sig[k].amp * sin(2 * M_PI * (fmod(t, sig[k].period) + sig[k].phase) / sig[k].period);
    return (int8_t)lround(v);
}

// Half B: CH2, or CH1 half a clock later (interleaved; ignored with one channel at a divider)
static void adc(void *user, uint64_t clock, struct gw_adc *s) {
    (void)user;
    double t = (double)clock;
    s->a_rise = (uint8_t)sample(0, t);
    s->b_rise = (uint8_t)(sig[1].on ? sample(1, t) : sample(0, t + 0.5));
    s->a_fall = s->a_rise;
    s->b_fall = s->b_rise;
}

// vertical_half.v: plus the offset, clipped, times the trim / 1024 rounded down, within 8 bits
static int scaled(int in, int off, int clip, int trim) {
    int s = in + off;
    s = s > clip ? clip : s < -clip ? -clip : s;
    int v = (s * trim) >> 10;
    return v > 127 ? 127 : v < -128 ? -128 : v;
}

struct vert {
    int trim_a, trim_b, off_b, clip_a, clip_b;
};
static void vert_now(struct vert *v) {
    v->trim_a = (int16_t)fpga_read(0x64);
    v->trim_b = (int16_t)fpga_read(0x65);
    v->off_b = (int8_t)(fpga_read(0x66) >> 8);
    v->clip_a = fpga_read(0x67) & 0xFF;
    v->clip_b = fpga_read(0x67) >> 8;
}

// ---- helpers ----

static void poll_until(bool (*done)(void), uint32_t limit_ms) {
    uint64_t end = gw_time_ns() + (uint64_t)limit_ms * 1000000U;
    while (!done() && gw_time_ns() < end) scope_poll();
}

static bool stopped(void) {
    struct scope_info i;
    scope_info(&i);
    return i.state == SCOPE_STOP && !i.running;  // the state alone reads STOP before the first poll
}

static bool idle_att(void) { return (fpga_read(0x60) & 0x100) == 0; }
static bool armed(void) { return (fpga_read(0x1A) & 7) == 3; }

static uint64_t t_change[4];
static unsigned changes;
static uint8_t att_pins;
static void watch_att(void) {
    struct gw_pins p;
    gw_get_pins(&p);
    if (p.fe_att != att_pins && changes < 4) t_change[changes++] = gw_time_ns();
    att_pins = p.fe_att;
}

static int8_t rec1[DEEP_LEN], rec2[DEEP_LEN];

static double interp(const int8_t *r, double t) {
    int a = (int)floor(t);
    if (a < 0 || a + 1 >= (int)DEEP_LEN) return 1e9;
    return r[a] + (r[a + 1] - r[a]) * (t - a);
}

// The record against the scaled stream: the clock of value 0 found by search, then every value equal. *clocks a value
// (interleaved: 0.5, its halves alternating). Returns the values that differ.
static unsigned match(const int8_t *r, int k, double per_value, bool ilv, const struct vert *v, double *t0) {
    unsigned best = DEEP_LEN + 1;
    for (double o = 0; o < sig[k].period && best; o += 0.5) {
        unsigned bad = 0;
        for (unsigned i = 0; i < DEEP_LEN && bad < best; i++) {
            double t = o + i * per_value;
            bool half_b = ilv ? (i & 1) : k == 1;
            int in = sample(k, t);
            int want = half_b ? scaled(in, v->off_b, v->clip_b, v->trim_b) : scaled(in, 0, v->clip_a, v->trim_a);
            bad += r[i] != want;
        }
        if (bad < best) {
            best = bad;
            *t0 = o;
        }
    }
    return best;
}

static int level_now(void) { return (int8_t)(fpga_read(0x31) & 0xFF); }

// A Single capture of the stream; the record read back of channel ch and its trigger checked: the record crosses the
// level there, on the edge asked for
static void single_capture(bool falling, double per_value, bool ilv, const char *what) {
    scope_set_edge(falling);
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    if (getenv("GW_DEBUG")) {
        for (int k = 0; k < 20; k++) {
            uint64_t e = gw_time_ns() + 500000;
            while (gw_time_ns() < e) scope_poll();
            printf("dbg %.1f ms: status %04X live %04X mode %04X pre %u post %u div %u trg %04X lvl %d ctrl %04X\n",
                   gw_time_ns() / 1e6, fpga_read(0x1A), fpga_read(0x52), fpga_read(0x11), fpga_read(0x14),
                   fpga_read(0x15), fpga_read(0x12), fpga_read(0x30), level_now(), fpga_read(0xD0));
        }
    }
    poll_until(stopped, 50);
    struct scope_info i;
    scope_info(&i);
    CHECK(i.state == SCOPE_STOP && !i.running);
    struct vert v;
    vert_now(&v);
    struct scope_window w;
    scope_window(&w);
    CHECK(deep_read(1, rec1, DEEP_LEN) == (int)DEEP_LEN);
    double t0 = 0;
    unsigned bad = match(rec1, 0, per_value, ilv, &v, &t0);
    int lev = level_now();
    double at = interp(rec1, w.trig), slope = interp(rec1, w.trig + 1) - interp(rec1, w.trig - 1);
    printf("%s: %u of %u values differ, trigger at %.2f (pre %lu), record there %.1f, level %d, slope %.1f\n",
           what, bad, DEEP_LEN, w.trig, (unsigned long)w.pre, at, lev, slope);
    if (bad && getenv("GW_DEBUG")) {
        unsigned shown = 0;
        for (unsigned i = 0; i < DEEP_LEN && shown < 12; i++) {
            double t = t0 + i * per_value;
            int want = scaled(sample(0, t), 0, v.clip_a, v.trim_a);
            if (rec1[i] != want) {
                printf("  [%u] %d want %d (in %d)\n", i, rec1[i], want, sample(0, t));
                shown++;
            }
        }
    }
    CHECK(bad == 0);
    CHECK(fabs(at - lev) <= 2.5 && (falling ? slope < 0 : slope > 0));
    CHECK(fabs(w.trig - DEEP_LEN / 2.0) < 4);  // h 0: the record's middle
}

// ---- tests ----

static void boot(void) {
    CHECK(gw_open(NULL));
    while (fpga_read(0x49) != 1) {}  // fpga_wait_ready
    fpga_write(0x0C, 0x5A01);        // the generator's group opened as gen.c would: init keeps it
    fpga_write(0x0D, 0x10);
    sc.ch1.range = 4;  // 200 mV/div: settings as loaded, no attenuator to move at boot
    scope_init();
    CHECK(scope_hw == &scope_hw_fh);
    CHECK(fpga_read(0x0C) == 1 && fpga_read(0x0D) == 0x1E);
    CHECK(fpga_read(0x50) == 1 && fpga_read(0x60) == 0);
    scope_set_probe(1, 1);
    scope_set_probe(2, 1);
    // The MCU's layer clear (pixel value 0): the traces below show; palette as the UI sets it
    fpga_write(0x02, 1);
    for (unsigned k = 0; k < 19200; k++) fpga_write(0x01, 0);
    fpga_write(0x02, 0);
    fpga_write(0xC2, 0xF800);  // CH1
    fpga_write(0xC3, 0x07E0);  // CH2
    fpga_write(0xC7, 0x001F);
    fpga_write(0xCD, 0x0841);
}

static void captures(void) {
    sig[0].period = 277;
    sig[0].amp = 100;
    sig[0].phase = 13;
    sig[1].period = 191;
    sig[1].amp = 60;
    sig[0].on = sig[1].on = true;
    gw_adc_source(adc, NULL);
    scope_set_trigger_uv(162000);  // 20 counts at 200 mV/div
    CHECK(level_now() == 20);

    // Two channels at 5 us/div (125 MS/s, a value a clock); both records against their streams
    scope_set_display(2, true);
    scope_set_timebase(9);
    single_capture(false, 1, false, "two channels, 5 us, rising");
    struct vert v;
    vert_now(&v);
    double t0;
    CHECK(deep_read(2, rec2, DEEP_LEN) == (int)DEEP_LEN);
    CHECK(match(rec2, 1, 1, false, &v, &t0) == 0);
    // Single stops after one: polls go on, the record and the gateware's state stay
    uint16_t st = fpga_read(0x1A);
    for (int k = 0; k < 2000; k++) scope_poll();
    struct scope_info i;
    scope_info(&i);
    CHECK((st & 0xF) == 0xD && fpga_read(0x1A) == st && i.singles == 1 && i.state == SCOPE_STOP);

    // The screen readout: 300 (max, min) pairs over the trace view, the trigger at column 148 (x 160)
    int8_t scr[SCOPE_SCREEN_POINTS];
    CHECK(scope_read_screen(1, scr, SCOPE_SCREEN_POINTS) == (int)SCOPE_SCREEN_POINTS);
    bool pairs = true;
    for (unsigned c = 0; c < 300; c++) pairs = pairs && scr[2 * c] >= scr[2 * c + 1];
    CHECK(pairs && scr[2 * 148] >= level_now() - 3 && scr[2 * 148 + 1] <= level_now() + 3);

    // The traces drawn by the FPGA from the record: CH1's colour in every column, within its values there
    scope_poll();
    uint32_t f0 = gw_panel_frames();
    while (!(fpga_read(0xD0) & 0x40) || gw_panel_frames() < f0 + 2) gw_run_us(200);
    const uint16_t *px = gw_panel_frame();
    struct scope_window w;
    scope_window(&w);
    double per_col = 25, start = w.trig - 148.5 * per_col;  // 5 us/div at 125 MS/s: 25 values a column
    unsigned cols_ok = 0, stray = 0;
    for (unsigned c = 0; c < 300; c++) {
        int mx = -200, mn = 200;
        // the pen is 3 pixels: the columns either side reach in
        int k0 = (int)ceil(start + (c - 1.0) * per_col) - 1, k1 = (int)floor(start + (c + 2.0) * per_col) + 1;
        for (int k = k0; k <= k1; k++) {
            if (k < 0 || k >= (int)DEEP_LEN) continue;
            mx = rec1[k] > mx ? rec1[k] : mx;
            mn = rec1[k] < mn ? rec1[k] : mn;
        }
        bool seen = false;
        for (int y = 20; y < 220; y++) {
            if (px[y * 320 + 12 + c] != 0xF800) continue;
            bool in = y >= 119 - mx - 2 && y <= 119 - mn + 2;
            seen = seen || in;
            stray += !in && (y > 119 - mn + 4 || y < 119 - mx - 4);
        }
        cols_ok += seen;
    }
    printf("traces: CH1 in %u of 300 columns, %u pixels astray\n", cols_ok, stray);
    if (getenv("GW_PPM")) {
        FILE *f = fopen(getenv("GW_PPM"), "wb");
        fprintf(f, "P6 320 240 255\n");
        for (unsigned k = 0; k < 320 * 240; k++) {
            unsigned char rgb[3] = {(unsigned char)((px[k] >> 11) << 3), (unsigned char)(((px[k] >> 5) & 63) << 2),
                                    (unsigned char)((px[k] & 31) << 3)};
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
    }
    CHECK(cols_ok >= 298 && stray == 0);
    unsigned ch2 = 0;
    for (unsigned k = 0; k < 320 * 240; k++) ch2 += px[k] == 0x07E0;
    CHECK(ch2 > 300);

    // One channel at 10 us/div (DIV 2, two samples a word), falling
    scope_set_display(2, false);
    scope_set_timebase(10);
    single_capture(true, 2, false, "one channel, 10 us, falling");
    CHECK(deep_read(2, rec2, 10) == 10 && rec2[0] == 0 && rec2[9] == 0);  // no CH2 in a one-channel record

    // Interleaved at 2 us/div: 250 MS/s, half B a half clock later with its own trim and offset
    sig[1].on = false;
    scope_set_timebase(8);
    single_capture(false, 0.5, true, "interleaved, 2 us, rising");

    // Normal: triggered once a record by a real trigger is in
    scope_set_timebase(9);
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    uint32_t until = board_millis() + 30;
    while (board_millis() < until) scope_poll();
    scope_info(&i);
    CHECK(i.state == SCOPE_TRIG && i.running);

    // Peak at 20 us/div (DIV 5): (max, min) pairs, each over two sample windows
    scope_set_timebase(11);
    scope_set_peak(true);
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    poll_until(stopped, 50);
    CHECK(fpga_read(0x11) == 0x05);
    CHECK(deep_read(1, rec1, DEEP_LEN) == (int)DEEP_LEN);
    vert_now(&v);
    int top = scaled(100, 0, v.clip_a, v.trim_a), bottom = scaled(-100, 0, v.clip_a, v.trim_a), hi = -200, lo = 200;
    bool ordered = true;
    for (unsigned k = 0; k < DEEP_LEN; k += 2) {
        ordered = ordered && rec1[k] >= rec1[k + 1];
        hi = rec1[k] > hi ? rec1[k] : hi;
        lo = rec1[k + 1] < lo ? rec1[k + 1] : lo;
    }
    CHECK(ordered && hi == top && lo == bottom);
    scope_set_peak(false);

    // Force: Single with no signal completes at once, by no real trigger
    sig[0].on = sig[1].on = false;
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    poll_until(armed, 5);
    CHECK(!stopped() && armed());  // waiting
    CHECK(scope_force_trigger());
    poll_until(stopped, 10);
    CHECK(stopped() && (fpga_read(0x1A) & 0x18) == 0x08);

    // Measurements wait for step 5: zeros, no crash
    struct scope_meas m;
    scope_measure(1, &m);
    CHECK(m.on && m.max == 0 && m.periods == 0 && m.rate_hz > 0);
}

static void roll(void) {
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_set_timebase(22);  // 100 ms/div: rolling
    scope_poll();
    CHECK((fpga_read(0x11) & 0x40) && (fpga_read(0x1A) & 7) == 2);
    scope_run(false);
    CHECK((fpga_read(0x1A) & 7) == 0);
    scope_set_timebase(9);
    scope_run(true);
}

// Every range on both channels: the gain and coupling pins as stock's 58 and 29 hold them (stockfront.py), FE_ATT
// written only when a channel's attenuator bit changes; the lines moved at most every 100 ms, no capture meanwhile
static void front_end(void) {
    static const uint8_t gain[10] = {3, 0, 2, 6, 4, 3, 0, 1, 6, 4};  // scope.c's ranges[]
    struct gw_pins p;
    scope_set_display(2, true);
    scope_set_input(2, SCOPE_IN_AC);
    scope_set_bwl(2, true);
    n_att = 0;
    gw_get_pins(&p);
    att_pins = p.fe_att;
    uint64_t t_ask = gw_time_ns();
    bool pins_ok = true;
    for (int ch = 1; ch <= 2; ch++) {
        int was = scope_chan(ch)->range;
        for (int r = 0; r < 10; r++) {
            scope_set_range_ch(ch, r);
            gw_get_pins(&p);
            int g1 = gain[sc.ch1.range], g2 = gain[sc.ch2.range];
            pins_ok = pins_ok && p.fe_gain == (g1 | g2 << 3) && p.fe_dc == 1 && p.fe_bwl == 2;
            watch_att();
        }
        scope_set_range_ch(ch, was);
        watch_att();
    }
    CHECK(pins_ok);
    static const uint16_t want[] = {0x101, 0x100, 0x202, 0x200};  // CH1 up at 500 mV, down; CH2 the same
    CHECK(n_att == 4 && memcmp(att_writes, want, sizeof want) == 0);
    CHECK((fpga_read(0x1A) & 7) == 0);  // the capture stopped for the switch

    // The ladder asked and withdrew within the gateware's rest: the pins never moved. Then CH1 to 500 mV: at once,
    // or 100 ms after configuration; and back at once, which comes 100 ms after that.
    CHECK(changes == 0 && att_pins == 0);
    poll_until(idle_att, 1);
    scope_set_range_ch(1, 5);
    t_ask = gw_time_ns();
    while (changes < 1 && gw_time_ns() < t_ask + 110000000U) {
        gw_run_us(100);
        watch_att();
    }
    scope_set_range_ch(1, 4);
    while (changes < 2 && gw_time_ns() < t_ask + 220000000U) {
        gw_run_us(100);
        watch_att();
    }
    uint64_t first_ok = t_ask > 100000000U ? t_ask : 100000000U;
    printf("attenuator: %u changes, the first %.2f ms after it was asked, %.2f ms apart\n", changes,
           (double)(t_change[0] - t_ask) / 1e6, changes == 2 ? (double)(t_change[1] - t_change[0]) / 1e6 : 0.0);
    CHECK(changes == 2 && t_change[0] < first_ok + 1000000U && t_change[1] - t_change[0] >= 100000000U);
    CHECK(att_pins == 0 && idle_att());
    // No capture until the switch has settled, then they run again
    uint64_t t_settle = 0;
    while (gw_time_ns() < t_change[1] + 150000000U) {
        scope_poll();
        if ((fpga_read(0x1A) & 7) != 0) {
            t_settle = gw_time_ns();
            break;
        }
    }
    printf("captures again %.1f ms after the lines moved\n", (double)(t_settle - t_change[1]) / 1e6);
    CHECK(t_settle >= t_change[1] + 99000000U);  // 100 ms of board_millis, whole ms
}

int main(void) {
    boot();
    captures();
    roll();
    front_end();
    CHECK(gw_bus_errors() == 0);
    printf("%llu clocks (%.2f ms model time)\n", (unsigned long long)gw_clocks(), (double)gw_time_ns() / 1e6);
    gw_close();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
