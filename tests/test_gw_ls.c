// The HDS2202S whole: scope.c, scope_hw_fh.c and adc_ls.c on its gateware's Verilated core (gw_model_ls), eight samples of
// each channel a clock from known streams. The converter's start on the pins; records at every rate, one and two channels,
// Single and running, value by value against the stream with the trigger on its level; the traces on the panel, the
// readings, segments and their times, averages, high resolution's words in every mode, peak's 1 ns glitch, and the ADC's
// clock lost and back. Its milliseconds are the quick model's; while the converter starts, the test's clock runs ahead.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adc_ls.h"
#include "deepread.h"
#include "fake_ls_adc.h"
#include "fpga_bench_scpi.h"
#include "gen.h"
#include "gw_mcu_time.h"
#include "gw_model.h"
#include "ls_stock.h"
#include "oscfmt.h"
#include "refs.h"
#include "refs_app.h"
#include "scope.h"
#include "scope_hw.h"
#include "scope_priv.h"
#include "selfcal.h"
#include "selfcal_hw.h"
#include "timebase.h"
#include "vdiv.h"

uint8_t rec_image[0x674];
static int failures, checks;
#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

static uint32_t skip;  // milliseconds the clock is ahead of the model's
static struct { int to; uint32_t word; } sent[400];
static unsigned n_sent;
static uint16_t low, pos_dac[2];
static unsigned shorter = 1;  // zero(): its 160 ms records taken this many times faster behind the backend
static bool older;  // FEATURES reads as the image before averaging
static bool no_show;  // an image without REF_SHOW's bit 2
static unsigned n_start, n_stop, n_pause;  // ACQ_CMD's
static unsigned n_data;  // values read from the record
static uint64_t wait_at, wait_ns;  // captures waiting since, and the longest wait
uint16_t fpga_read(uint8_t index) {
    n_data += index == 0x71;
    return index == 0x0F && older ? gw_read(index) & (uint16_t)~SCOPE_HW_F_AVERAGE : gw_read(index);
}
void fpga_write(uint8_t index, uint16_t value) {
    if (older) CHECK(index != 0x28 && !(index == 0x11 && (value & 0x200)));
    if (index == 0x58) low = value;
    if (index == 0x59) ls_adc_word((uint32_t)value << 16 | low);
    if ((index == 0x59 || index == 0x5A) && n_sent < 400) {
        sent[n_sent].to = index == 0x5A ? GW_LS_CHIP : value & 0x100 ? GW_LS_CH1 : GW_LS_CH2;
        sent[n_sent++].word = (uint32_t)(index == 0x5A ? value : value & 0xFFU) << 16 | low;
    }
    if (index == 0x62 || index == 0x63) pos_dac[index - 0x62] = value;
    if (index == 0x10) n_start += value & 1, n_stop += value >> 1 & 1, n_pause += value >> 3 & 1;
    if (index == 0x10) {
        uint64_t now = gw_time_ns();
        if (wait_at && now - wait_at > wait_ns) wait_ns = now - wait_at;
        wait_at = value == 8 ? now : 0;
    }
    if (index == 0xD9 && no_show) value &= 3;
    gw_write(index, index == 0x12 && value >= 100 ? (uint16_t)(value / shorter) : value);
}
uint32_t board_millis(void) { return gw_millis() + skip; }
void board_watchdog_feed(void) {}
bool res_replying(void) { return false; }
void log_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("  log: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

// ---- refs.h: the points of the last save ----

static int8_t ref_pts[REF_POINTS];
bool refs_valid(unsigned n) { return n == 5; }
bool refs_info(unsigned n, struct ref_info *i) { return n == 5 && i; }
enum ref_result refs_save(unsigned n, const struct ref_info *i, const int8_t *pts) {
    memcpy(ref_pts, pts, sizeof ref_pts);
    return n == 0 && i ? REF_OK : REF_FAILED;
}
enum ref_result refs_clear(unsigned n) { return n ? REF_FAILED : REF_OK; }
bool refs_read(unsigned n, unsigned off, int8_t *buf, unsigned len) { return n == 5 && off && buf && len; }
uint32_t refs_signature(void) { return 1; }

// ---- the streams: a sample every ns, sine, a pulse train or a square with straight edges ----

static struct sig {
    double period, amp, phase;  // ns; counts
    double width;               // > 0: a pulse this long, from phase on, else a sine
    double edge;                // > 0: a square whose edges take so long
} sig[2];

static int8_t sample(int k, int64_t n) {
    const struct sig *s = &sig[k];
    if (s->amp == 0) return 0;
    double t = fmod((double)n + s->phase, s->period);
    if (s->width > 0) return (int8_t)(t < s->width ? s->amp : -s->amp);
    if (s->edge > 0) {
        double half = s->period / 2, u = fmod(t, half), v = u < s->edge ? s->amp * (2 * u / s->edge - 1) : s->amp;
        return (int8_t)lround(t < half ? v : -v);
    }
    return (int8_t)lround(s->amp * sin(2 * M_PI * t / s->period));
}
static int8_t memo[2][65536];
static unsigned memo_n[2];  // samples of a whole period
static void streams(struct sig a, struct sig b) {
    sig[0] = a, sig[1] = b;
    for (int k = 0; k < 2; k++) {
        memo_n[k] = sig[k].amp != 0 ? (unsigned)sig[k].period : 1U;
        for (unsigned i = 0; i < memo_n[k]; i++) memo[k][i] = sample(k, i);
    }
}
static int8_t at(int k, int64_t n) { return memo[k][(uint64_t)(n + 1000000LL * memo_n[k]) % memo_n[k]]; }
static void lanes(void *user, uint64_t clock, struct gw_ls *s) {
    (void)user;
    for (int k = 0; k < 2; k++) {
        bool own = ls_adc.on & (k ? 1U : 2U);  // the converter's own pattern, which its start looks at
        for (int i = 0; i < 8; i++) {
            int64_t n = (int64_t)clock * 8 + i;
            s->ch[k][i] = own ? (int8_t)((n / 5 & 1 ? 0x7D : 0x82) ^ 0x80) : at(k, n);
        }
    }
}

// ---- helpers ----

static bool stopped(void) {
    struct scope_info i;
    scope_info(&i);
    return i.state == SCOPE_STOP && !i.running;
}
static bool up(void) { return adc_ls_state() == ADC_LS_ON; }
static bool until(bool (*done)(void), uint32_t ms) {
    uint64_t end = gw_time_ns() + (uint64_t)ms * gw_ms_ns();
    while (!done() && gw_time_ns() < end) scope_poll();
    return done();
}
static void start_up(void) {  // the converter's pauses only on the clock
    for (int k = 0; k < 20000 && adc_ls_state() == ADC_LS_STARTING; k++) {
        if (!(k & 3)) skip++;
        scope_poll();
    }
}
static void run_ms(uint32_t ms) {
    uint64_t end = gw_time_ns() + (uint64_t)ms * gw_ms_ns();
    while (gw_time_ns() < end) scope_poll();
}
static unsigned tb_of(const char *name) {
    if (strcmp(name, "1.0ns") == 0 || strcmp(name, "2.0ns") == 0) return timebase_of_ns((uint64_t)(name[0] - '0'));  // below the list
    for (unsigned i = 0; i < scope_timebase_count(); i++)
        if (strcmp(scope_timebase_name_of(i), name) == 0) return i;
    CHECK(!"a timebase");
    return 0;
}
static int level_now(void) { return (int8_t)(fpga_read(0x31) & 0xFF); }

static int8_t rec[2][65536];
static bool read_all(int ch, uint32_t len) {
    for (uint32_t i = 0; i < len; i += DEEP_LEN) {
        unsigned n = len - i < DEEP_LEN ? len - i : DEEP_LEN;
        if (deep_read_at(ch, rec[ch - 1] + i, i, n) != (int)n) return false;
    }
    return true;
}

// The ns of value 0 for which every value is the stream's; the values that differ at the best
static uint32_t match(int k, uint32_t len, unsigned step, int64_t *t0) {
    uint32_t best = len + 1;
    for (int64_t o = 0; o < memo_n[k] && best; o++) {
        uint32_t bad = 0;
        for (uint32_t i = 0; i < len && bad < best; i++) bad += rec[k][i] != at(k, o + (int64_t)i * step);
        if (bad < best) best = bad, *t0 = o;
    }
    return best;
}

// The record held: both channels the stream's at the rate told, of one moment, and the trigger where the stream has it
static void record_check(const char *what, double rate, bool two, int source, bool falling) {
    struct scope_window w;
    scope_window(&w);
    unsigned step = (unsigned)lround(1e9 / w.rate_hz);
    int64_t t0 = 0, t1 = 0;
    bool read = read_all(1, w.len) && (!two || read_all(2, w.len));
    uint32_t bad = read ? match(0, w.len, step, &t0) : w.len, bad2 = two && read ? match(1, w.len, step, &t1) : 0;
    double t = (double)(source == 2 ? t1 : t0) + w.trig * step, b = ceil(t), a = b - 1;
    int k = source - 1;
    double x0 = at(k, (int64_t)a), x1 = at(k, (int64_t)b), v = x0 + (x1 - x0) * (t - a);
    printf("%s: %lu values at %g MSa/s, %lu and %lu differ; the trigger at value %.3f, the stream there %.2f, level %d, slope %.0f a ns\n", what,
           (unsigned long)w.len, w.rate_hz / 1e6, (unsigned long)bad, (unsigned long)bad2, w.trig, v, level_now(), x1 - x0);
    CHECK(read && bad == 0 && bad2 == 0);
    CHECK(fabs(w.rate_hz - rate) < 1);
    // Where the level falls on a plain sample both its neighbours may equal it: a count is let go
    CHECK(fabs(v - level_now()) <= 0.6 + fabs(x1 - x0) / 128 && (falling ? at(k, (int64_t)b + 2) < at(k, (int64_t)a - 2)
                                                                       : at(k, (int64_t)b + 2) > at(k, (int64_t)a - 2)));
    if (two && read) {  // one moment: both channels' value 0 the same ns
        bool same = false;
        for (int64_t n = t0; n < t0 + (int64_t)memo_n[0] * memo_n[1] && !same; n += memo_n[0]) same = (n - t1) % memo_n[1] == 0;
        CHECK(same);
    }
}

static const struct sig NONE = {.period = 1};
static void slow_signals(void) {
    streams((struct sig){.period = 2777, .amp = 100, .phase = 13}, (struct sig){.period = 1511, .amp = 60});
}

static void single(void) {
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    CHECK(until(stopped, 200));
}

static void boot(void) {
    CHECK(gw_open(NULL));
    while (fpga_read(0x49) != 1) {}
    memcpy(rec_image, stock_record, sizeof rec_image);
    sc.ch1.range = 3, sc.ch2.range = 3, sc.ch1.uv = sc.ch2.uv = 100000, sc.ch1.pos = sc.ch2.pos = 0;
    gw_ls_source(lanes, NULL);
    slow_signals();
    scope_init();
    scope_settled();
    CHECK(scope_hw == &scope_hw_fh && fpga_read(0x0F) == SCOPE_HW_FEATURES_LS);
    start_up();
    CHECK(up() && gw_ls_on_clock());
    scope_set_probe(1, 1), scope_set_probe(2, 1);
    scope_set_trigger_uv(80000);  // 20 counts at 100 mV/div
    CHECK(level_now() == 20);
    fpga_write(0x02, 1);  // the MCU's layer clear, the palette as the UI sets it
    for (unsigned k = 0; k < 19200; k++) fpga_write(0x01, 0);
    fpga_write(0x02, 0);
    fpga_write(0xC2, 0xF800), fpga_write(0xC3, 0x07E0), fpga_write(0xC7, 0x001F), fpga_write(0xCD, 0x0841);
}

// ---- tests ----

static void start(void) {
    CHECK(n_sent == 16 + 32 + 4 + 12 + 6 + 4);  // the last ten: its pattern on, looked at, and off
    unsigned bad = 0;
    int to;
    uint32_t w;
    for (unsigned i = 0; i < n_sent; i++) bad += !gw_ls_word(i, &to, &w) || to != sent[i].to || w != sent[i].word;
    CHECK(bad == 0 && !gw_ls_word(n_sent, &to, &w));
}

static void rates(void) {
    // The fastest at which a record holds 16 divisions: 32736 values each of two channels, 65472 of one
    static const struct { const char *tb; double two, one; } want[] = {
        {"5.0ns", 1e9, 1e9}, {"1.0us", 1e9, 1e9}, {"2.0us", 1e9, 1e9}, {"5.0us", 250e6, 500e6}, {"10us", 125e6, 250e6}, {"20us", 125e6 / 2, 125e6}, {"50us", 125e6 / 4, 125e6 / 2}};
    for (unsigned k = 0; k < sizeof want / sizeof want[0]; k++) {
        for (int two = 1; two >= 0; two--) {
            char what[80];
            scope_set_display(2, two);
            scope_set_timebase(tb_of(want[k].tb));
            scope_set_edge(k & 1U ? SCOPE_EDGE_FALL : SCOPE_EDGE_RISE);
            single();
            snprintf(what, sizeof what, "%s, %s", want[k].tb, two ? "two channels" : "one channel");
            record_check(what, two ? want[k].two : want[k].one, two, 1, k & 1U);
        }
    }
    scope_set_edge(SCOPE_EDGE_RISE);
}

// CH2 the source; fast signals, a crossing every few ns; positions within the record and past it
static void triggers(void) {
    scope_set_display(2, true);
    scope_set_timebase(tb_of("100ns"));
    CHECK(scope_set_source(2));
    scope_set_trigger_uv(40000);
    single();
    record_check("CH2 the source", 1e9, true, 2, false);
    CHECK(scope_set_source(1));
    streams((struct sig){.period = 37, .amp = 100}, (struct sig){.period = 53, .amp = 90});
    for (int e = 0; e < 2; e++) {
        scope_set_edge(e ? SCOPE_EDGE_FALL : SCOPE_EDGE_RISE);
        single();
        record_check(e ? "27 MHz, falling" : "27 MHz, rising", 1e9, true, 1, e);
    }
    scope_set_edge(SCOPE_EDGE_RISE);
    slow_signals();
    static const int32_t hs[] = {-100, 1777, -5000, 30001, -200003};  // columns: 4 ns each at 100 ns/div
    for (unsigned k = 0; k < sizeof hs / sizeof hs[0]; k++) {
        scope_set_hoff(hs[k]);
        char what[60];
        snprintf(what, sizeof what, "position %ld columns", (long)hs[k]);
        single();
        record_check(what, 1e9, true, 1, false);
    }
    scope_set_hoff(0);
}

// Running, records follow by themselves (LIVE), and a Stop keeps the last
static void running(void) {
    for (int two = 1; two >= 0; two--) {
        scope_set_display(2, two);
        scope_set_timebase(tb_of("1.0us"));
        scope_set_sweep(SCOPE_SWEEP_NORMAL);
        scope_run(true);
        CHECK(fpga_read(0x11) & 0x80);
        uint16_t n0 = fpga_read(0x19);
        run_ms(20);
        unsigned n = (uint16_t)(fpga_read(0x19) - n0);
        printf("running, %s: %u records in 20 of its ms\n", two ? "two channels" : "one", n);
        CHECK(n > 50);
        scope_run(false);
        CHECK(until(stopped, 50));
        record_check(two ? "stopped, two channels" : "stopped, one", 1e9, two, 1, false);
    }
}

// The panel's trace of a channel against the record: the columns checked, *bad those without it or with pixels astray
static unsigned panel_check(int ch, double per_col, double start, uint32_t len, unsigned *bad) {
    const uint16_t *px = gw_panel_frame(), colour = ch == 2 ? 0x07E0 : 0xF800;
    const int8_t *r = rec[ch - 1];
    unsigned n = 0;
    *bad = 0;
    for (unsigned c = 0; c < 299; c++) {
        int mx = -200, mn = 200, k0 = (int)ceil(start + (c - 1.0) * per_col) - 1, k1 = (int)floor(start + (c + 2.0) * per_col) + 1;
        if (k0 < 0 || k1 >= (int)len) continue;
        for (int k = k0; k <= k1; k++) mx = r[k] > mx ? r[k] : mx, mn = r[k] < mn ? r[k] : mn;
        bool seen = false, stray = false;
        for (int y = 20; y < 220; y++) {
            if (px[y * 320 + 12 + c] != colour) continue;
            bool in = y >= 119 - mx - 2 && y <= 119 - mn + 2;
            seen = seen || in, stray = stray || (!in && (y > 119 - mn + 4 || y < 119 - mx - 4));
        }
        n++, *bad += !seen || stray;
    }
    return n;
}
static void wait_drawn(void) {
    scope_poll();
    uint32_t f0 = gw_panel_frames();
    uint64_t end = gw_time_ns() + 500000000U;
    while ((!(fpga_read(0xD0) & 0x40) || gw_panel_frames() < f0 + 2) && gw_time_ns() < end) gw_run_us(200);
    CHECK(gw_time_ns() < end);
}
static unsigned lit(void) {  // CH1's pixels
    const uint16_t *px = gw_panel_frame();
    unsigned n = 0;
    for (unsigned i = 0; i < 320 * 240; i++) n += px[i] == 0xF800;
    return n;
}
// The thin pen, of lines
static void thin(void) {
    CHECK(scope_can_thin() && scope_can_sinc() && scope_set_sinc(false));
    scope_set_display(2, false);
    streams((struct sig){.period = 437, .amp = 80}, NONE);
    scope_set_timebase(tb_of("100ns"));
    single();
    wait_drawn();
    unsigned wide = lit();
    CHECK(scope_set_thin(true) && fpga_read(0xDD) == 2);
    wait_drawn();
    unsigned slim = lit();
    printf("CH1's pixels: %u wide, %u thin\n", wide, slim);
    CHECK(slim >= 298 && slim + 2 * 290 < wide);
    CHECK(scope_set_thin(false) && fpga_read(0xDD) == 0 && scope_set_sinc(true));
    slow_signals();
}

// ---- the sin(x)/x curve, which the MCU works out (docs/hds2202s-curve.md) ----

static void rows_of(int *top, int *bottom) {
    const uint16_t *px = gw_panel_frame();
    *top = 999, *bottom = -1;
    for (int y = 20; y < 220; y++)
        for (int x = 12; x < 311; x++)
            if (px[y * 320 + x] == 0xF800) *top = y < *top ? y : *top, *bottom = y;
}

// Columns of a channel whose thin trace isn't the sine's own, `most` rows off or missing; the trigger is CH1's, rising
static unsigned off_sine(int ch, double most) {
    const uint16_t *px = gw_panel_frame(), colour = ch == 2 ? 0x07E0 : 0xF800;
    struct scope_window w;
    scope_window(&w);
    const struct sig *a = &sig[0], *s = &sig[ch - 1];
    double t0 = asin(level_now() / a->amp) / (2 * M_PI) * a->period - a->phase + s->phase;  // of the trigger, in its period
    unsigned bad = 0;
    for (int c = 0; c < 299; c++) {
        double hi = -999, lo = 999;
        for (int k = -8; k <= 8; k++) {
            double v = s->amp * sin(2 * M_PI * (t0 + (c - w.trig_col + k / 16.0) * w.col_s * 1e9) / s->period);
            hi = fmax(hi, v), lo = fmin(lo, v);
        }
        bool seen = false, stray = false;
        for (int y = 20; y < 220; y++) {
            uint16_t is = px[y * 320 + 12 + c];
            bool near = y >= 119 - hi - most && y <= 119 - lo + most;
            seen = seen || (near && (is == colour || is == 0xF800));  // CH1's is drawn over CH2's
            stray = stray || (is == colour && !near);
        }
        bad += stray || !seen;
    }
    return bad;
}
// Of 300 columns read as a host does (max, min), those that aren't the sine's
static unsigned off_points(int ch, const int8_t *pts, double most) {
    struct scope_window w;
    scope_window(&w);
    const struct sig *a = &sig[0], *s = &sig[ch - 1];
    double t0 = asin(level_now() / a->amp) / (2 * M_PI) * a->period - a->phase + s->phase;
    unsigned bad = 0;
    for (int c = 0; c < 300; c++) {
        double hi = -999, lo = 999;
        for (int k = -8; k <= 8; k++) {
            double v = s->amp * sin(2 * M_PI * (t0 + (c - w.trig_col + k / 16.0) * w.col_s * 1e9) / s->period);
            hi = fmax(hi, v), lo = fmin(lo, v);
        }
        bad += fabs(pts[2 * c] - hi) > most || fabs(pts[2 * c + 1] - lo) > most;
    }
    return bad;
}
static void fast_signals(void) {  // 143 MHz: seven samples a period
    streams((struct sig){.period = 7, .amp = 90}, (struct sig){.period = 7, .amp = 60, .phase = 2});
}
static struct scope_curve curve_now(void) {
    struct scope_curve c;
    CHECK(scope_curve(&c) && !c.forced && c.stops == 0);
    return c;
}

// Stopped: at every timebase to a sample a column, one channel and two, with lines the crests are missed; one picture a change
static void curve(void) {
    static const unsigned ns[] = {1, 2, 5, 10, 20, 25};
    CHECK(scope_can_sinc() && scope_sinc() && scope_set_vernier(true) && scope_set_thin(true));
    fast_signals();
    for (int two = 1; two >= 0; two--) {
        scope_set_display(2, two);
        scope_set_trigger_uv(0);
        scope_set_timebase(timebase_of_ns(2));
        single();
        for (unsigned k = 0; k < 6; k++) {
            CHECK(scope_set_timebase(timebase_of_ns(ns[k])));
            wait_drawn();
            unsigned n = curve_now().pictures, a = off_sine(1, 4), b = two ? off_sine(2, 4) : 0;
            CHECK(curve_now().on && fpga_read(0xD9) == (two ? 7 : 5) && (fpga_read(0xD0) & 3) == 0 && fpga_read(0xDD) == 2);
            run_ms(100);
            CHECK(curve_now().pictures == n);  // no more of them until something changes
            CHECK(scope_set_sinc(false) && !scope_sinc());
            wait_drawn();
            unsigned l = off_sine(1, 4);
            CHECK(fpga_read(0xD9) == 0 && (fpga_read(0xD0) & 3) == (two ? 3 : 1) && scope_set_sinc(true));
            printf("%u ns/div, %s: %u and %u columns off the sine, %u as lines\n", ns[k], two ? "two channels" : "one", a, b, l);
            CHECK(a == 0 && b == 0 && l > 50);
        }
        CHECK(scope_set_timebase(timebase_of_ns(50)));  // two samples a column: lines
        wait_drawn();
        CHECK(!curve_now().on && fpga_read(0xD9) == 0 && (fpga_read(0xD0) & 3) == (two ? 3 : 1));
        CHECK(scope_set_timebase(timebase_of_ns(5)) && scope_set_hoff(50));
        wait_drawn();
        CHECK(curve_now().on && off_sine(1, 4) == 0 && scope_set_hoff(0));
        if (two) {  // a channel off, and back
            scope_set_display(2, false);
            scope_poll();
            CHECK(fpga_read(0xD9) == 5);
            scope_set_display(2, true);
        }
    }
    // The pen of three; what a host reads is the curve's too: past the samples' highest
    CHECK(scope_set_thin(false) && scope_set_timebase(timebase_of_ns(5)));
    wait_drawn();
    int8_t pts[600];
    CHECK(curve_now().on && scope_read_screen(1, pts, 600) == 600);
    int hi = -200, of = -200;
    for (int k = 0; k < 600; k++) hi = pts[k] > hi ? pts[k] : hi;
    CHECK(scope_set_sinc(false) && scope_read_screen(1, pts, 600) == 600 && scope_set_sinc(true));
    for (int k = 0; k < 600; k++) of = pts[k] > of ? pts[k] : of;
    printf("the points' highest: %d, of lines %d\n", hi, of);
    CHECK(hi >= 89 && hi <= 91 && of < hi);
    scope_set_vernier(false);
    scope_set_trigger_uv(80000);
    slow_signals();
}

// Running: 20 pictures a second, each of one record, and never a capture stopped for it; the dim band of lines behind;
// position, V/div and timebase; Stop, Single, persistence, segments
static void curve_running(void) {
    fast_signals();
    scope_set_display(2, true);
    scope_set_trigger_uv(0);
    scope_set_thin(true);
    scope_set_timebase(tb_of("5.0ns"));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    run_ms(300);  // the trigger's place still moves with the gains until then
    CHECK(curve_now().on && fpga_read(0xD9) == 7 && (fpga_read(0xD0) & 0x83) == 0x83);
    unsigned starts = n_start, stops = n_stop, waits = n_pause;
    struct scope_curve a = curve_now();
    uint16_t n0 = fpga_read(0x19);
    unsigned wrong = 0;
    for (int k = 0; k < 10; k++) {
        run_ms(100);
        wrong += off_sine(1, 5) + off_sine(2, 5);
    }
    struct scope_curve b = curve_now();
    printf("running: %u pictures in a second, %u reads again, %u waits, %u starts, %u stops, %u captures; %u columns off the sines\n",
           (unsigned)(b.pictures - a.pictures), (unsigned)(b.again - a.again), n_pause - waits, n_start - starts, n_stop - stops,
           (uint16_t)(fpga_read(0x19) - n0), wrong);
    CHECK(b.pictures - a.pictures >= 18 && b.pictures - a.pictures <= 20 && wrong == 0);
    CHECK(n_start == starts && n_stop == stops && b.again > a.again);
    // Longer reads, one channel: overtaken more often
    CHECK(scope_set_timebase(tb_of("20ns")));
    run_ms(200);
    starts = n_start, stops = n_stop, waits = n_pause;
    run_ms(500);
    CHECK(n_start == starts && n_stop == stops && n_pause > waits && curve_now().on);
    CHECK(scope_set_timebase(tb_of("5.0ns")) && scope_set_vdiv_vernier(1, true) && scope_set_vdiv_uv(1, 190000));  // of 200 mV's gain
    run_ms(100);
    int top, bottom;
    rows_of(&top, &bottom);
    printf("190 mV/div: rows %d to %d\n", top, bottom);
    CHECK(abs(top - (119 - 90 * 200 / 190)) <= 2 && abs(bottom - (119 + 90 * 200 / 190)) <= 2);
    CHECK(scope_set_vdiv_vernier(1, false));
    CHECK(scope_set_timebase(tb_of("1.0us")));
    run_ms(60);
    CHECK(!curve_now().on && fpga_read(0xD9) == 0 && (fpga_read(0xD0) & 3) == 3);
    CHECK(scope_set_timebase(tb_of("5.0ns")));
    run_ms(100);
    CHECK(curve_now().on);

    scope_run(false);  // the frame's captures stay dim, the last one's curve bright
    CHECK(until(stopped, 100));
    run_ms(40);
    CHECK(curve_now().on && (fpga_read(0xD0) & 3) == 3 && off_sine(1, 5) == 0);
    CHECK(scope_set_hoff(20));
    wait_drawn();
    CHECK((fpga_read(0xD0) & 3) == 0 && off_sine(1, 5) == 0 && scope_set_hoff(0));
    single();
    wait_drawn();
    CHECK(curve_now().on && off_sine(1, 5) == 0 && off_sine(2, 5) == 0);

    CHECK(scope_set_persist(true));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    run_ms(400);
    CHECK(curve_now().on && fpga_read(0xDC) == 1);
    scope_run(false);
    CHECK(until(stopped, 100));
    run_ms(40);
    CHECK(scope_set_persist(false));
    run_ms(40);

    CHECK(scope_set_segments_n(1) && scope_set_segments(true));
    single();
    wait_drawn();
    struct scope_segs s;
    scope_segs(&s);
    CHECK(curve_now().on && s.held > 1 && off_sine(1, 5) == 0 && scope_segment_show(1, false));
    wait_drawn();
    CHECK(curve_now().on && off_sine(1, 5) == 0 && scope_segment_show(1, true));
    run_ms(2);
    CHECK(!curve_now().on && fpga_read(0xD9) == 0 && scope_set_segments(false));
    scope_set_thin(false);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_set_trigger_uv(80000);
    slow_signals();
}

// Segments running, the trigger as fast as it comes: few with two channels, or many, are all written over within one read.
// The next one waits for it, so there are pictures, 20 a second at most, and of the view set
static void curve_segments(void) {
    static const unsigned which[] = {0, 2, 6};  // 2, 10 and 200 of them
    fast_signals();
    scope_set_trigger_uv(0);
    scope_set_thin(true);
    scope_set_display(2, true);
    CHECK(scope_set_segments(true));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    for (unsigned i = 0; i < 3; i++) {
        CHECK(scope_set_segments_n(which[i]));
        bool k = i == 1;  // 200 are shorter than the view of 20 ns/div
        scope_set_timebase(tb_of(k ? "20ns" : "5.0ns"));
        scope_run(true);
        run_ms(70);
        struct scope_segs s, t;
        scope_segs(&s);
        unsigned reads = n_data, stops = n_stop, starts = n_start, waits = n_pause;
        wait_ns = 0;
        struct scope_curve a = curve_now();
        run_ms(150);
        struct scope_curve b = curve_now();
        scope_segs(&t);
        unsigned bad = off_sine(1, 5) + off_sine(2, 5), n = b.pictures - a.pictures;
        double each = 150 * (double)gw_ms_ns() / 1e3 / (t.total - s.total), per = (n_data - reads) / 150.0;
        printf("%u segments, %s/div: %.2f us each, %u pictures in 0.15 s, %u read again, %.1f values read a ms, %u waits of %.0f us at most, %u columns off\n", t.n,
               k ? "20 ns" : "5 ns", each, n, (unsigned)(b.again - a.again), per, n_pause - waits, (double)wait_ns / 1e3, bad);
        CHECK(b.on && n >= 2 && n <= 4 && bad == 0 && per < 40);
        CHECK(n_stop == stops && n_start == starts && t.total > s.total + 1000);
    }
    CHECK(scope_set_segments(false));
    scope_set_thin(false);
    scope_set_trigger_uv(80000);
    slow_signals();
}

// The same rings as a host's screen read and a reference's save find them: every one answers, with one segment's points
static void segment_reads(void) {
    fast_signals();
    scope_set_trigger_uv(0);
    mcu_time = true;
    CHECK(scope_set_segments(true));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    for (unsigned i = 0; i < 8; i++) {
        bool two = i & 1, slow = i & 2;
        scope_set_display(2, two);
        CHECK(scope_set_segments_n(i & 4 ? 2 : 0));  // 10 or 2 of them
        scope_set_timebase(tb_of(slow ? "20ns" : "5.0ns"));
        scope_run(true);
        run_ms(60);
        struct scope_segs s, t;
        scope_segs(&s);
        unsigned stops = n_stop, starts = n_start, waits = n_pause, lost = 0, bad = 0, saves = 0;
        wait_ns = 0;
        for (unsigned k = 0; k < 2; k++) {
            run_ms(3);
            for (int ch = 1; ch <= 1 + two; ch++) {
                int8_t pts[SCOPE_SCREEN_POINTS];
                if (scope_read_screen(ch, pts, sizeof pts) == (int)sizeof pts) bad += off_points(ch, pts, 6);
                else lost++;
                if (k) continue;
                if (refs_app_save(0, ch) == REF_OK) bad += off_points(ch, ref_pts, 6);
                else saves++;
            }
        }
        scope_segs(&t);
        printf("%u segments, %s, %s/div: %u reads and %u saves without points, %u columns off, %u waits of %.0f us at most\n", t.n, two ? "two channels" : "one",
               slow ? "20 ns" : "5 ns", lost, saves, bad, n_pause - waits, (double)wait_ns / 1e3);
        CHECK(lost == 0 && saves == 0 && bad == 0);
        CHECK(n_stop == stops && n_start == starts && t.total > s.total + 100 && !wait_at);
    }
    mcu_time = false;
    CHECK(scope_set_segments(false));
    scope_set_trigger_uv(80000);
    slow_signals();
}

// Averaging: the running average as it stands, its 16 bits, 20 times a second too, and the finished one
static void curve_average(void) {
    fast_signals();
    scope_set_trigger_uv(0);
    scope_set_thin(true);
    CHECK(scope_set_acq(SCOPE_ACQ_AVG));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    for (int two = 1; two >= 0; two--) {
        scope_set_display(2, two);
        bool k = !two;
        scope_set_timebase(tb_of(k ? "20ns" : "5.0ns"));
        scope_run(true);
        run_ms(100);
        struct scope_curve a = curve_now();
        unsigned stops = n_stop, starts = n_start, bad = 0;
        for (int i = 0; i < 3; i++) {
            run_ms(50);
            bad += off_sine(1, 5) + (two ? off_sine(2, 5) : 0);
        }
        struct scope_curve b = curve_now();
        unsigned n = b.pictures - a.pictures;
        printf("a running average, %s, %s: %u pictures in 0.15 s, %u read again, %u columns off\n", k ? "20 ns/div" : "5 ns/div", two ? "two channels" : "one",
               n, (unsigned)(b.again - a.again), bad);
        CHECK(b.on && n >= 2 && n <= 4 && bad == 0 && fpga_read(0xD9) == (two ? 7 : 5) && n_stop == stops && n_start == starts);
    }
    single();
    wait_drawn();
    CHECK(curve_now().on && off_sine(1, 4) == 0);
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    scope_set_thin(false);
    scope_set_display(2, true);
    scope_set_trigger_uv(80000);
    slow_signals();
}

// An image without the bit: straight lines as before, the setting refused but kept, no slot written
static void curve_older(void) {
    no_show = true;
    scope_init();
    start_up();
    CHECK(up() && !scope_can_sinc() && !scope_set_sinc(false) && scope_sinc());
    fast_signals();
    scope_set_display(2, true);
    scope_set_trigger_uv(0);
    scope_set_timebase(tb_of("5.0ns"));
    scope_run(true);
    run_ms(200);
    CHECK(!curve_now().mcu && !curve_now().on && fpga_read(0xD9) == 0 && (fpga_read(0xD0) & 3) == 3 && scope_ref_slots() == 2 && n_pause == 0);
    no_show = false;
    scope_init();
    start_up();
    scope_run(true);
    run_ms(200);
    CHECK(scope_can_sinc() && scope_sinc() && curve_now().on);
    scope_set_trigger_uv(80000);
    slow_signals();
}

// Why captures wait for a read and aren't stopped: a start begins the AC mean and holdoff anew. The value at the trigger of
// the first record after each, on a 1 MHz sine that rides on 15 kHz (AC), and in bursts with a holdoff to the next one
static int first_after(int how) {
    gw_run_us(100 + (uint32_t)(rand() % 200));
    if (how) {
        fpga_write(0x10, how);
        gw_run_clocks(20 + (uint64_t)(rand() % 6000));
    }
    uint16_t n = fpga_read(0x19);
    if (how) fpga_write(0x10, how == 2 ? 1 : 0);
    for (uint64_t end = gw_time_ns() + 3000000; fpga_read(0x19) == n && gw_time_ns() < end;) {}
    fpga_write(0x70, fpga_read(0x14));
    return (int8_t)(fpga_read(0x71) & 0xFF);
}
static int spread(const char *what, int how) {
    int mn = 999, mx = -999;
    for (int k = 0; k < 40; k++) {
        int v = first_after(how);
        mn = v < mn ? v : mn, mx = v > mx ? v : mx;
    }
    printf("%s, %s: %d to %d at the trigger\n", what, how == 2 ? "after a stop and a start" : how ? "after a wait" : "left alone", mn, mx);
    return mx - mn;
}
static void waiting(void) {
    scope_set_display(2, true);
    scope_set_trigger_uv(0);
    scope_set_timebase(tb_of("5.0ns"));
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    CHECK(scope_set_sinc(false));
    streams((struct sig){.period = 40000, .amp = 1}, NONE);  // ten pulses 1 us apart, each a count lower, every 40 us
    for (int n = 0; n < 40000; n++) memo[0][n] = n < 10000 && n % 1000 < 500 ? (int8_t)(60 - n / 1000 * 4) : -60;
    CHECK(scope_set_holdoff(39000));
    scope_run(true);
    run_ms(30);
    CHECK(spread("bursts, holdoff", 0) == 0 && spread("bursts, holdoff", 8) == 0 && spread("bursts, holdoff", 2) >= 4);
    CHECK(scope_set_holdoff(0));
    streams((struct sig){.period = 65000, .amp = 1}, NONE);
    for (int n = 0; n < 65000; n++) memo[0][n] = (int8_t)lround(50 * sin(2 * M_PI * n / 1000) + 50 * sin(2 * M_PI * n / 65000));
    CHECK(scope_set_coupling(SCOPE_TC_AC));
    scope_run(true);
    run_ms(60);
    CHECK(spread("AC", 0) <= 6 && spread("AC", 8) <= 6 && spread("AC", 2) > 20);
    CHECK(scope_set_coupling(SCOPE_TC_DC) && scope_set_sinc(true));
    scope_set_trigger_uv(80000);
    slow_signals();
}
static void traces(void) {
    static const char *const tbs[] = {"5.0ns", "20ns", "200ns", "1.0us", "5.0us", "2.0ns", "1.0ns"};
    scope_set_display(2, true);
    streams((struct sig){.period = 437, .amp = 80}, NONE);
    for (unsigned k = 0; k < sizeof tbs / sizeof tbs[0]; k++) {
        scope_set_timebase(tb_of(tbs[k]));
        single();
        struct scope_window w;
        scope_window(&w);
        CHECK(read_all(1, w.len));
        wait_drawn();
        double per_col = (double)scope_timebase_ns(tb_of(tbs[k])) / 25 * w.rate_hz / 1e9;
        unsigned wrong, cols = panel_check(1, per_col, w.trig - 148.5 * per_col, w.len, &wrong);
        printf("traces at %s: %u columns, %u wrong\n", tbs[k], cols, wrong);
        CHECK(cols == 299 && wrong == 0);
        struct scope_meas m;
        if (k == 1 || k >= 4) continue;  // no whole period, or too many for the readings
        scope_measure(1, &m);
        double hz = m.span ? m.rate_hz * m.periods / m.span : 0;
        printf("  max %d min %d, %d periods: %.4g MHz\n", m.max, m.min, m.periods, hz / 1e6);
        if (k >= 2) CHECK(m.max == 80 && m.min == -80 && fabs(hz / (1e9 / 437) - 1) < 0.01);
    }
    slow_signals();
}

// Timebase > Fine and Channel > Fine: records at the fastest rate that holds 16 divisions of any timebase, drawn there; a
// V/div between the steps drawn by the display's gain, with nothing sent to the converter, running and stopped. The
// image's own curve stays off: TRACE_INTERP bit 0 isn't taken
static void fine(void) {
    static const struct { unsigned ns; double two, one; } want[] = {
        {13, 1e9, 1e9}, {1100, 1e9, 1e9}, {2350, 500e6, 1e9}, {3470, 500e6, 1e9}, {7300, 250e6, 500e6}, {13000, 125e6, 250e6}, {47000, 125e6 / 3, 125e6 / 2}};
    CHECK(scope_can_fine() && scope_set_vernier(true) && scope_vernier());
    for (unsigned k = 0; k < sizeof want / sizeof want[0]; k++) {
        for (int two = 1; two >= 0; two--) {
            unsigned t = timebase_of_ns(want[k].ns);
            char what[80];
            scope_set_display(2, two);
            CHECK(timebase_is_fine(t) && scope_set_timebase(t));
            single();
            snprintf(what, sizeof what, "%s, %s", scope_timebase_name(), two ? "two channels" : "one channel");
            record_check(what, two ? want[k].two : want[k].one, two, 1, false);
            struct scope_window w;
            scope_window(&w);
            double per_col = want[k].ns / 25.0 * w.rate_hz / 1e9;
            wait_drawn();
            unsigned wrong, cols = panel_check(1, per_col, w.trig - 148.5 * per_col, w.len, &wrong);
            printf("  drawn: %u columns, %u wrong\n", cols, wrong);
            CHECK(cols == 299 && wrong == 0);
        }
    }
    // The grid's ends, below the list's 5 ns/div too
    CHECK(scope_set_timebase(timebase_of_ns(6)) && timebase_ns(scope_timebase_next(false)) == 5);
    CHECK(scope_set_timebase(0) && timebase_ns(scope_timebase_next(false)) == 4);
    CHECK(scope_set_timebase(timebase_of_ns(1)) && timebase_ns(scope_timebase_next(false)) == 1 && timebase_ns(scope_timebase_next(true)) == 2);
    CHECK(scope_set_timebase(timebase_of_ns(1100)) && scope_set_vernier(false) && scope_timebase_next(true) == 8);

    // 200 mV/div is measured, 60 counts drawn as many rows times the ratio
    streams((struct sig){.period = 437, .amp = 60}, NONE);
    CHECK(scope_set_range_ch(1, 4) && scope_set_vdiv_vernier(1, true));
    scope_set_trigger_uv(0);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    run_ms(250);  // the front end's words, and the attenuators where they moved
    static const uint32_t uv[] = {200000, 190000, 150000, 125000, 101000};
    unsigned sent0 = n_sent;
    uint16_t lines = fpga_read(0x61);
    for (int run = 1; run >= 0; run--) {
        if (!run) {
            CHECK(scope_set_vdiv_uv(1, 150000));
            run_ms(20);
            scope_run(false);
            CHECK(until(stopped, 100));
        }
        for (unsigned k = 0; k < sizeof uv / sizeof uv[0]; k++) {
            uint16_t records = fpga_read(0x19);
            CHECK(scope_set_vdiv_uv(1, uv[k]) && sc.ch1.range == 4 && fpga_read(0xD4) == lround(256 * 200000.0 / uv[k]));
            if (run) run_ms(40);
            else wait_drawn();
            CHECK(!run || fpga_read(0x19) != records);
            int top, bottom;
            struct scope_meas m;
            rows_of(&top, &bottom);
            scope_measure(1, &m);
            double rows = 60 * 200000.0 / uv[k];
            printf("%s at %s: gain %04X, rows %d to %d of %.1f to %.1f, max %d min %d\n", run ? "running" : "stopped", vdiv_name(uv[k]),
                   fpga_read(0xD4), top, bottom, 119 - rows, 119 + rows, m.max, m.min);
            CHECK(fabs(top - fmax(119 - rows, 20)) <= 2 && fabs(bottom - fmin(119 + rows, 219)) <= 2 && m.max == 60 && m.min == -60);
        }
    }
    CHECK(n_sent == sent0 && fpga_read(0x61) == lines);
    CHECK(scope_set_vdiv_vernier(1, false) && sc.ch1.uv == 100000 && scope_set_range_ch(1, 3));

    fpga_write(0xDD, 1);
    CHECK(fpga_read(0xDD) == 0);
    scope_set_trigger_uv(80000);
    slow_signals();
}

// A host's read right after a change of V/div (zoyi_scpi.c's lease: no scope_poll while it waits): a record with the new
// gain or none, never the one before under the new scale. The signal is another from the change on
static bool lease(void) {
    struct scope_info si;
    scope_info(&si);
    uint32_t need = scope_fresh_ms();
    uint64_t end = gw_time_ns() + 200ULL * gw_ms_ns();
    while (board_millis() - si.setup_ms < need || scope_busy_ms()) {
        if (gw_time_ns() > end) return false;
        scope_relay_poll();
        gw_run_us(2);
    }
    if (!scope_pause(true)) return false;
    scope_hw->wait_stop();
    return scope_has_record();
}

// ---- averages ----

// The record held is an average: each word the stream's sample x 256 but for tol counts, rms of what is left in *rms; both
// channels of one moment (CH2's period divides CH1's), the trigger within a value of the stream's crossing
static double crossing(void) {  // where CH1 rises through the level, ns
    int lev = level_now();
    for (unsigned n = 0; n < memo_n[0]; n++) {
        double a = at(0, n), b = at(0, n + 1);
        if (a < lev && b >= lev) return n + (lev - a) / (b - a);
    }
    CHECK(!"a crossing");
    return 0;
}
static double from_crossing(double t) { return remainder(t - crossing(), memo_n[0]); }  // ns
static void average_check(const char *what, double rate, bool two, double tol, double *rms) {
    static int16_t got[2][8000];
    struct scope_window w;
    scope_window(&w);
    CHECK(w.len == 8000 && !w.peak && fabs(w.rate_hz - rate) < 1);
    unsigned step = (unsigned)lround(1e9 / w.rate_hz);
    fpga_write(0x70, 0);
    for (uint32_t i = 0; i < w.len; i++)
        for (int k = 0; k <= two; k++) got[k][i] = (int16_t)fpga_read(0x71);
    double least = 1e30, worst = 0, sum = 0;
    int64_t t0 = 0;
    for (int64_t o = 0; o < memo_n[0]; o++) {
        double e = 0;
        for (uint32_t i = 0; i < w.len && e < least; i++) e += fabs(got[0][i] / 256.0 - at(0, o + (int64_t)i * step));
        if (e < least) least = e, t0 = o;
    }
    for (int k = 0; k <= two; k++)
        for (uint32_t i = 0; i < w.len; i++) {
            double e = got[k][i] / 256.0 - at(k, t0 + (int64_t)i * step);
            worst = fabs(e) > worst ? fabs(e) : worst, sum += e * e;
        }
    double off = from_crossing((double)t0 + w.trig * step), left = sqrt(sum / (w.len * (1U + two)));
    printf("%s: %u in, %g MSa/s, %.2f counts off at most, %.2f rms, the trigger %.1f ns off\n", what, fpga_read(0x29), w.rate_hz / 1e6, worst, left, off);
    CHECK(worst <= tol && fabs(off) <= step);
    if (rms) *rms = left;
}

static void lanes_noisy(void *user, uint64_t clock, struct gw_ls *s) {  // +-8 counts, all as likely, where the trigger doesn't look
    static uint32_t x = 2463534242U;
    lanes(user, clock, s);
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 8; i++) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            if (abs(s->ch[k][i]) >= 50 && !(ls_adc.on & (k ? 1U : 2U))) s->ch[k][i] = (int8_t)(s->ch[k][i] + (int)((x >> 8) % 17U) - 8);
        }
}

static void averages(void) {
    // Odd periods: a trigger falls on any of a clock's eight samples, yet at 1 GSa/s every capture lies on the one before.
    // Below that the samples taken differ by up to a value: a sample of slope there
    static const struct { const char *tb; double rate; } want[] = {{"5.0ns", 1e9}, {"200ns", 1e9}, {"1.0us", 500e6}, {"2.0us", 250e6}, {"5.0us", 125e6 / 2}, {"20us", 125e6 / 5}};
    CHECK(scope_can_average() && scope_set_acq(SCOPE_ACQ_AVG));
    for (unsigned k = 0; k < sizeof want / sizeof want[0]; k++)
        for (int two = 1; two >= 0; two--) {
            unsigned log2n = 1 + (2 * k + (unsigned)two) % 5;
            double period = k < 3 ? 2769 : 27690;
            streams((struct sig){.period = period, .amp = 100, .phase = 13}, (struct sig){.period = period / 3, .amp = 60});
            scope_set_display(2, two);
            scope_set_timebase(tb_of(want[k].tb));
            CHECK(scope_set_averages(log2n));
            single();
            CHECK(fpga_read(0x28) == (0x100U | log2n) && (fpga_read(0x11) & 0x3E7) == (two ? 0x200 : 0x201) && fpga_read(0x29) == 1U << log2n);
            char what[60];
            snprintf(what, sizeof what, "average of %u at %s, %s", 1U << log2n, want[k].tb, two ? "two channels" : "one");
            average_check(what, want[k].rate, two, want[k].rate > 9e8 ? 0 : 1 + 2 * M_PI * 100 / period * 1e9 / want[k].rate, NULL);
        }
    // Drawn and read as counts, then the noise: N of a Single take it down by the root of N, running by that of 2N - 1
    scope_set_display(2, false);
    streams((struct sig){.period = 437, .amp = 80}, NONE);
    scope_set_timebase(tb_of("200ns"));
    single();
    struct scope_window w;
    scope_window(&w);
    CHECK(read_all(1, w.len));
    wait_drawn();
    unsigned wrong, cols = panel_check(1, 8, w.trig - 148.5 * 8, w.len, &wrong);
    struct scope_meas m;
    scope_measure(1, &m);
    printf("drawn: %u columns, %u wrong, max %d min %d\n", cols, wrong, m.max, m.min);
    CHECK(cols == 299 && wrong == 0 && m.max == 80 && m.min == -80);
    streams((struct sig){.period = 2769, .amp = 100, .phase = 13}, (struct sig){.period = 923, .amp = 60});
    gw_ls_source(lanes_noisy, NULL);
    scope_set_display(2, true);
    double plain = 0;
    for (unsigned i = 0; i < 2769; i++) plain += ((abs(at(0, i)) >= 50) + (abs(at(1, i)) >= 50)) * 24.0;  // 17 levels: 8 x 9 / 3
    plain = sqrt(plain / 2 / 2769);
    for (int run = 0; run < 2; run++) {
        for (unsigned log2n = 2; log2n <= 5; log2n += 3 - (unsigned)run) {
            CHECK(scope_set_averages(log2n));
            if (run) {
                scope_set_sweep(SCOPE_SWEEP_NORMAL);
                scope_run(true);
                run_ms(4U << log2n);
                CHECK((fpga_read(0x11) & 0x280) == 0x200 && fpga_read(0x29) >= 4U << log2n && scope_has_record());
                scope_run(false);
                CHECK(until(stopped, 50));
            } else {
                single();
            }
            double left, root = sqrt((run ? 2U << log2n : 1U << log2n) - (unsigned)run);
            average_check(run ? "noisy, running" : "noisy, a Single", 1e9, true, 9, &left);
            printf("  %u of them: %.2f counts of noise, %.1f times less, the root is %.1f\n", 1U << log2n, left, plain / left, root);
            CHECK(plain / left > 0.85 * root && plain / left < 1.15 * root);
        }
    }
    gw_ls_source(lanes, NULL);
    // A new V/div while it runs, read at once: no capture of the old gain in the average
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    run_ms(20);
    CHECK(scope_has_record() && scope_set_range_ch(1, 2));
    streams((struct sig){.period = 1539, .amp = 70}, (struct sig){.period = 513, .amp = 60});
    CHECK(lease());
    average_check("a new gain, read at once", 1e9, true, 0, NULL);
    scope_pause(false);
    CHECK(scope_set_range_ch(1, 3));
    scope_run(false);
    CHECK(until(stopped, 500) && scope_has_record());
    // The mode left, and rolling: plain captures again
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    slow_signals();
    scope_set_timebase(tb_of("1.0us"));
    single();
    record_check("Sample after it", 1e9, true, 1, false);
    CHECK(scope_set_averages(SCOPE_AVG_LOG2));
}

// The image before averaging, loaded while it runs: Sample from then on, the mode not taken, nothing of it written
static void no_average(void) {
    CHECK(scope_set_acq(SCOPE_ACQ_AVG));
    scope_set_display(2, true);
    scope_set_timebase(tb_of("1.0us"));
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    scope_run(true);
    run_ms(5);
    gw_write(0x11, 0), gw_write(0x28, 0);  // what an image loaded starts with
    older = true;
    scope_restore();
    start_up();
    CHECK(up() && !scope_can_average() && scope_acq() == SCOPE_ACQ_SAMPLE);
    CHECK(!scope_set_acq(SCOPE_ACQ_AVG) && !scope_set_averages(3) && scope_acq() == SCOPE_ACQ_SAMPLE);
    single();
    record_check("without averaging", 1e9, true, 1, false);
    older = false;
    scope_restore();
    start_up();
    CHECK(up() && scope_can_average());
}

// Segments: every record the stream's, and their times whole periods apart
static void segments(void) {
    streams((struct sig){.period = 2777, .amp = 100, .phase = 13}, NONE);
    for (int one = 0; one < 2; one++) {
        scope_set_display(2, !one);
        scope_set_timebase(tb_of("50ns"));
        CHECK(scope_set_segments_n(2) && scope_set_segments(true));
        single();
        struct scope_segs s;
        scope_segs(&s);
        CHECK(s.held == 10);
        double worst = 0;
        int64_t t, last = 0;
        for (unsigned i = 1; i <= s.held; i++) {
            CHECK(scope_segment_show(i, false) && scope_segment_time(i, &t));
            double ns = (double)(t - last) / 64, off = remainder(ns, 2777);
            if (i > 1) CHECK(ns > 1000);
            worst = fabs(off) > worst ? fabs(off) : worst;
            last = t;
            if (i == 1 || i == 5) record_check("a segment", 1e9, false, 1, false);
        }
        printf("segments, %s: times off whole periods by %.3f ns at most\n", one ? "one channel" : "two", worst);
        CHECK(worst < 0.1);
        CHECK(scope_set_segments(false));
    }
    slow_signals();
}

// A pulse of one ns every 40 us: peak at 1 ms/div has it in every column it falls in
static void peak(void) {
    scope_set_display(2, true);
    streams((struct sig){.period = 40000, .amp = 90, .width = 1}, NONE);
    scope_set_timebase(tb_of("100us"));
    scope_set_acq(SCOPE_ACQ_PEAK);
    single();
    struct scope_window w;
    scope_window(&w);
    CHECK(w.peak && read_all(1, w.len));
    unsigned n = 0, plain = 0;
    for (uint32_t i = 0; i < w.len; i += 2) n += rec[0][i] == 90, plain += rec[0][i + 1] == -90;
    double span = w.len / w.rate_hz * 1e9;
    printf("peak: %g MSa/s, %u glitches of 1 ns in %.0f us\n", w.rate_hz / 1e6, n, span / 1000);
    CHECK(fabs(n - span / 40000) <= 1 && plain == w.len / 2);
    scope_set_acq(SCOPE_ACQ_SAMPLE);
    slow_signals();
}

// So V/div after V/div, running and with a Stop at once
static void ranges(void) {
    static const struct { const char *tb; int range; } t[] = {{"1.0us", 4}, {"1.0us", 2}, {"20us", 3}, {"1.0us", 6}, {"20us", 5}, {"50us", 3}};
    scope_set_display(2, true);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
        scope_set_timebase(tb_of(t[k].tb));
        run_ms(20);
        CHECK(scope_has_record());
        CHECK(scope_set_range_ch(1, t[k].range));
        streams((struct sig){.period = 1013 + 100 * k, .amp = 70}, (struct sig){.period = 1511, .amp = 60});
        bool have = lease();
        struct scope_window w;
        scope_window(&w);
        int64_t t0 = 0;
        CHECK(have && read_all(1, w.len));
        uint32_t bad = have ? match(0, w.len, (unsigned)lround(1e9 / w.rate_hz), &t0) : w.len;
        printf("%s, to range %d, read at once: %s, %lu of %lu values not the new signal's\n", t[k].tb, t[k].range, have ? "a record" : "none",
               (unsigned long)bad, (unsigned long)w.len);
        CHECK(bad == 0);
        scope_pause(false);
        // And a Stop at once: the record kept is of the new gain too
        CHECK(scope_set_range_ch(1, t[k].range ^ 1));
        streams((struct sig){.period = 2003 + 100 * k, .amp = 55}, (struct sig){.period = 1511, .amp = 60});
        scope_run(false);
        CHECK(until(stopped, 500));  // the attenuator: 100 ms between two changes, and its settling
        scope_window(&w);
        CHECK(scope_has_record() && read_all(1, w.len));
        bad = match(0, w.len, (unsigned)lround(1e9 / w.rate_hz), &t0);
        printf("  stopped at once: %lu of %lu values not the new signal's\n", (unsigned long)bad, (unsigned long)w.len);
        CHECK(bad == 0);
        scope_run(true);
    }
    CHECK(scope_set_range_ch(1, 3));
    slow_signals();
}

// Its clock stops: the core goes on without it, no record comes; back, the converter is set up again
static void lost(void) {
    scope_set_display(2, true);
    scope_set_timebase(tb_of("1.0us"));
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    scope_run(true);
    run_ms(5);
    unsigned before = n_sent;
    gw_ls_clock(false);
    run_ms(25);
    CHECK(!up() && !gw_ls_on_clock() && (fpga_read(0x1A) & 7) != 3);
    gw_ls_clock(true);
    start_up();
    CHECK(up() && n_sent >= before + 74);
    single();
    record_check("the clock back", 1e9, true, 1, false);
}

// Self calibration's zero step on the core: at 10 mV/div with CH2 0.7 div low, as measured on one unit. Both channels'
// first corrections land on their own DAC and read near 0; then a cancel, which gives all back. Waits are skipped
static double zero_off[2];
static void lanes_zero(void *user, uint64_t clock, struct gw_ls *s) {
    static uint32_t x = 2463534242U;
    lanes(user, clock, s);
    for (int k = 0; k < 2; k++) {
        if (ls_adc.on & (k ? 1U : 2U)) continue;
        unsigned at = k ? 0x222U : 0x202U;  // the record's place of the middle, as test_ls_selfcal
        double mid = (rec_image[at] + 256 * rec_image[at + 1] + rec_image[at + 64] + 256 * rec_image[at + 65]) / 2.0;
        double v = zero_off[k] - (pos_dac[k] - mid) / (double)scope_dac_per_count(k + 1, 0);
        for (int i = 0; i < 8; i++) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            s->ch[k][i] = (int8_t)floor(v + (double)(x & 0xFFFF) / 65536.0);
        }
    }
}
static void zero(void) {
    selfcal_hw_init();
    CHECK(scope_set_display(2, true) && scope_set_vdiv_uv(1, 83000) && scope_set_pos(2, -50));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    run_ms(5);
    struct scope_channel was[2], is[2];
    scope_channel(1, &was[0]), scope_channel(2, &was[1]);
    uint16_t dac[2] = {pos_dac[0], pos_dac[1]};
    zero_off[0] = 2.5, zero_off[1] = -17.5, shorter = 20;
    gw_ls_source(lanes_zero, NULL);
    CHECK(!selfcal_start(SELFCAL_IMAGE, board_millis()) && scope_can_selfcal() && selfcal_start(SELFCAL_ZERO, board_millis()));
    unsigned pass = 0;
    for (; selfcal_active() && scope_ilv()->r[0].zero[1] == 0 && pass < 60; pass++) {
        run_ms(20);
        skip += 500;
        selfcal_poll(board_millis());
    }
    const struct ilv_trim z = scope_ilv()->r[0];
    double left[2];
    for (int k = 0; k < 2; k++) left[k] = zero_off[k] - z.zero[k] / (double)scope_dac_per_count(k + 1, 0);
    printf("zero trims %d and %d after %u passes, %.2f and %.2f counts left: %s\n", z.zero[0], z.zero[1], pass, left[0], left[1], selfcal_message());
    CHECK(selfcal_active() && fabs(left[0]) < 1 && fabs(left[1]) < 1);
    selfcal_cancel();
    scope_channel(1, &is[0]), scope_channel(2, &is[1]);
    CHECK(ilv_is_zero(scope_ilv()) && pos_dac[0] == dac[0] && pos_dac[1] == dac[1]);
    for (int k = 0; k < 2; k++) CHECK(is[k].uv == was[k].uv && is[k].range == was[k].range && is[k].pos == was[k].pos && is[k].on == was[k].on);
    shorter = 1;
    gw_ls_source(lanes, NULL);
    slow_signals();
}

// The UART trigger: 'A' at 10 Mbaud, found among other letters at 1 GSa/s and below, in the middle of its stop bit
static void uart(void) {
    CHECK(scope_can_serial());
    scope_set_display(2, true);
    streams((struct sig){.period = 4000, .amp = 1}, (struct sig){.period = 1511, .amp = 60});
    static const uint8_t sends[2] = {'Z', 'A'};  // 2 us apart
    for (int n = 0; n < 4000; n++) {
        int bit = n % 2000 / 100;
        bool high = bit > 8 || (bit > 0 && (sends[n / 2000] >> (bit - 1) & 1));
        memo[0][n] = high ? 60 : -60;
    }
    CHECK(scope_set_serial(&(struct scope_serial){.event = SCOPE_SE_DATA, .value = 'A', .idle_us = SCOPE_SER_IDLE_US}));
    scope_set_serial_line(&(struct scope_serial_line){.baud = 10000000, .bits = 8});
    CHECK(scope_set_trig_kind(SCOPE_TK_SERIAL) && scope_serial_state(NULL) == SCOPE_SER_OK);
    static const char *const tbs[] = {"1.0us", "10us"};
    for (unsigned k = 0; k < sizeof tbs / sizeof tbs[0]; k++) {
        scope_set_timebase(tb_of(tbs[k]));
        single();
        struct scope_window w;
        scope_window(&w);
        int64_t t0 = 0;
        CHECK(read_all(1, w.len));
        uint32_t bad = match(0, w.len, (unsigned)lround(1e9 / w.rate_hz), &t0);
        double t = fmod((double)t0 + w.trig * 1e9 / w.rate_hz, 4000);
        printf("UART at %s: %lu values differ, the trigger %.0f ns after the start of 'A'\n", tbs[k], (unsigned long)bad, t - 2000);
        CHECK(bad == 0 && fabs(t - 2950) <= 14);
    }
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE));
    slow_signals();
}

// The I2C trigger: 1 MHz, SDA on CH1 and SCL on CH2 and the other way round, at 1 GSa/s and below: the byte asked for, at
// SCL's rise of its acknowledge, and a STOP at SDA's; a byte that isn't there never triggers
#define I2C_QUARTER 250  // ns
static int i2c_n;
static void i2c_cell(int sda, int scl) {
    for (int n = 0; n < I2C_QUARTER; n++, i2c_n++) memo[0][i2c_n] = sda ? 60 : -60, memo[1][i2c_n] = scl ? 60 : -60;
}
static int i2c_byte(unsigned v) {  // acknowledged; when its ninth clock rises
    for (int b = 8; b >= 0; b--) {
        int sda = b ? (int)(v >> (b - 1) & 1U) : 0;
        i2c_cell(sda, 0), i2c_cell(sda, 1), i2c_cell(sda, 1), i2c_cell(sda, 0);
    }
    return i2c_n - 3 * I2C_QUARTER;
}
// Two messages 24 us apart, both levels in the middle; the second's last acknowledge, and its STOP
static const struct scope_i2c i2c_wanted = {.event = SCOPE_IE_DATA, .addr = 0x50, .addr_mask = 0x7F, .value = 0x37, .mask = 0xFF};
static int i2c_bus(int *stop) {
    static const uint8_t sends[2][2] = {{0xA0, 0xC3}, {0xA0, 0x37}};
    int ack = 0;
    scope_set_display(2, true);
    CHECK(scope_set_source(2));
    scope_set_trigger_uv(0);
    CHECK(scope_set_source(1));
    scope_set_trigger_uv(0);
    streams((struct sig){.period = 48000, .amp = 1}, (struct sig){.period = 48000, .amp = 1});
    i2c_n = 0;
    for (int m = 0; m < 2; m++) {
        i2c_cell(1, 1), i2c_cell(0, 1), i2c_cell(0, 0);
        for (int b = 0; b < 2; b++) ack = i2c_byte(sends[m][b]);
        i2c_cell(0, 0), i2c_cell(0, 1);
        *stop = i2c_n;
        while (i2c_n < 24000 * (m + 1)) i2c_cell(1, 1);
    }
    return ack;
}
static void i2c_done(void) {
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE));
    scope_set_i2c_sda(1);
    scope_set_trigger_uv(80000);
    slow_signals();
}
static void i2c(void) {
    static const char *const tbs[] = {"5.0us", "20us"};
    CHECK(scope_can_i2c());
    for (int swap = 0; swap < 2; swap++) {
        int stop, ack = i2c_bus(&stop);
        for (int n = 0; n < i2c_n && swap; n++) {
            int8_t v = memo[0][n];
            memo[0][n] = memo[1][n], memo[1][n] = v;
        }
        scope_set_i2c_sda(swap ? 2 : 1);
        CHECK(scope_set_trig_kind(SCOPE_TK_I2C));
        for (unsigned k = 0; k < 2 * sizeof tbs / sizeof tbs[0]; k++) {
            bool data = k < 2;
            CHECK(scope_set_i2c(data ? &i2c_wanted : &(struct scope_i2c){.event = SCOPE_IE_STOP}));
            scope_set_timebase(tb_of(tbs[k & 1U]));
            single();
            struct scope_window w;
            scope_window(&w);
            int64_t t0 = 0;
            CHECK(read_all(swap + 1, w.len));  // SDA's: SCL is the same in both messages
            uint32_t bad = match(swap, w.len, (unsigned)lround(1e9 / w.rate_hz), &t0);
            double t = fmod((double)t0 + w.trig * 1e9 / w.rate_hz, 48000), want = data ? ack : stop;
            if (!data) t = fmod(t, 24000), want -= 24000;  // either message's
            printf("I2C at %s, SDA on CH%d: %lu values differ, the trigger %.0f ns after %s\n", tbs[k & 1U], swap + 1, (unsigned long)bad,
                   t - want, data ? "the acknowledge's clock" : "the STOP");
            CHECK(bad == 0 && fabs(t - want) <= 1000 / (w.rate_hz / 1e6) + 8);
        }
        CHECK(scope_set_i2c(&(struct scope_i2c){.event = SCOPE_IE_DATA, .addr = 0x50, .addr_mask = 0x7F, .value = 0x38, .mask = 0xFF}));
        scope_set_sweep(SCOPE_SWEEP_SINGLE);
        CHECK(!until(stopped, 3));
        scope_run(false);
    }
    i2c_done();
}
// At 1 GSa/s and 250 MSa/s two channels hold 32 us: the trigger within its clock
static void i2c_fast(void) {
    static const char *const tbs[] = {"1.0us", "2.0us", "5.0us"};
    int stop, ack = i2c_bus(&stop);
    scope_set_i2c_sda(1);
    CHECK(scope_set_trig_kind(SCOPE_TK_I2C) && scope_set_i2c(&i2c_wanted));
    for (unsigned k = 0; k < sizeof tbs / sizeof tbs[0]; k++) {
        scope_set_timebase(tb_of(tbs[k]));
        single();
        struct scope_window w;
        scope_window(&w);
        int64_t t0 = 0;
        CHECK(fabs(w.rate_hz - (k < 2 ? 1e9 : 250e6)) < 1 && read_all(1, w.len));
        uint32_t bad = match(0, w.len, (unsigned)lround(1e9 / w.rate_hz), &t0);
        double t = fmod((double)t0 + w.trig * 1e9 / w.rate_hz, 48000);
        printf("I2C at %s, %g MSa/s: %lu values differ, the trigger %.1f ns after the acknowledge's clock\n", tbs[k], w.rate_hz / 1e6, (unsigned long)bad, t - ack);
        CHECK(bad == 0 && fabs(t - ack) <= 8);
    }
    i2c_done();
}

// ---- high resolution: every word CIC2's sum over the stream, or the plain one, of one sample in eight ----

static double cic2_of(int k, int64_t n, int win) {
    double sum = 0;
    for (int m = 1 - win; m < win; m++) sum += (win - abs(m)) * (double)at(k, n + 8 * m);
    return sum;
}
static double sum_of(int k, int64_t n, int win) {
    double sum = 0;
    for (int m = 0; m < win; m++) sum += (double)at(k, n + 8 * m);
    return sum;
}
static int window_now(int two) {  // clocks
    return (int)(fpga_read(0x12) | (uint32_t)fpga_read(0x13) << 16) * (two ? 2 : 1);
}
static int16_t words[2][1200];
static void read_words(int two, uint32_t len) {
    fpga_write(0x70, 0);
    for (uint32_t i = 0; i < len; i++)
        for (int k = 0; k <= two; k++) words[k][i] = (int16_t)fpga_read(0x71);
}
// The ns of word 0, from t0 on by step, for which every word is right; the words that differ at the best, 9 for more
static uint32_t place_words(int k, uint32_t len, int64_t end, int64_t step, bool cic, int win, int64_t *t0) {
    double scale = ldexp(1, -(fpga_read(0x18) & 63));
    uint32_t best = 9;
    for (int64_t o = *t0; o < end && best; o += step) {
        uint32_t bad = 0;
        for (uint32_t i = 0; i < len && bad < best; i++) {
            int64_t n = o + 8LL * win * i;
            bad += fabs(words[k][i] - (cic ? cic2_of(k, n, win) : sum_of(k, n, win)) * scale) > 0.5001;
        }
        if (bad < best) best = bad, *t0 = o;
    }
    return best;
}
// The shown record's first words, both channels of one moment; where its trigger lies in the stream, ns. grid: ns between
// the places tried
static double hires_check(const char *what, int two, bool cic, uint32_t most, int grid) {
    struct scope_window w;
    scope_window(&w);
    int win = window_now(two);
    uint16_t mode = fpga_read(0x11), shift = fpga_read(0x18);
    CHECK((mode & 0x20) && shift >> 8 == cic && fabs(w.rate_hz - 125e6 / win) < 1);
    uint32_t len = w.len < most ? w.len : most;
    read_words(two, len);
    int64_t t0 = 0, t1;
    uint32_t best = place_words(0, len, memo_n[0], grid, cic, win, &t0);
    t1 = t0;
    uint32_t other = two ? place_words(1, len, t0 + (int64_t)memo_n[0] * memo_n[1], memo_n[0], cic, win, &t1) : 0;
    printf("%s, %d channels: windows of %d, %lu and %lu words of %lu differ\n", what, two + 1, win, (unsigned long)best, (unsigned long)other, (unsigned long)len);
    CHECK(best == 0 && other == 0);
    return (double)t0 + w.trig * 8 * win;
}
// The same with the trigger on CH1's edge, to 1/256 of a value and 1 ns
static void hires_edge(const char *what, int two, bool cic) {
    double off = from_crossing(hires_check(what, two, cic, 600, 1));
    printf("  the trigger %.2f ns off\n", off);
    CHECK(fabs(off) <= window_now(two) / 32.0 + 1);
}
static void hires_signals(void) {  // CH1's edge: 2 counts a ns
    streams((struct sig){.period = 40000, .amp = 100, .phase = 13, .edge = 100}, (struct sig){.period = 25000, .amp = 60});
}
static void hires_done(void) {
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    slow_signals();
}

static void hires(void) {
    static const char *const tbs[] = {"20us", "100us", "1.0ms"};
    CHECK(scope_can_hires());
    hires_signals();
    for (unsigned k = 0; k < sizeof tbs / sizeof tbs[0]; k++)
        for (int two = 1; two >= 0; two--) {
            scope_set_display(2, two);
            scope_set_timebase(tb_of(tbs[k]));
            CHECK(scope_set_acq(SCOPE_ACQ_HRES));
            single();
            char what[60];
            snprintf(what, sizeof what, "high resolution at %s", tbs[k]);
            hires_edge(what, two, true);
        }
    scope_set_timebase(tb_of("5.0s"));  // past CIC2's windows: the mean, and not a start refused
    scope_run(true);
    run_ms(1);
    CHECK((fpga_read(0x11) & 0x20) && fpga_read(0x18) >> 8 == 0 && !(fpga_read(0x1A) & 0x20) && (fpga_read(0x1A) & 7));
    scope_set_timebase(tb_of("2.0s"));
    scope_run(true);
    run_ms(1);
    CHECK((fpga_read(0x11) & 0x20) && fpga_read(0x18) >> 8 == 1 && !(fpga_read(0x1A) & 0x20) && (fpga_read(0x1A) & 7));
    scope_run(false);
    scope_set_timebase(tb_of("1.0us"));  // every sample of a clock kept: no sums there
    single();
    record_check("high resolution at 1 us", 1e9, false, 1, false);
    hires_done();
}

// Running by itself (REPEAT), the record a Stop keeps
static void hires_running(void) {
    static const char *const tbs[] = {"20us", "100us"};
    hires_signals();
    CHECK(scope_set_acq(SCOPE_ACQ_HRES));
    for (unsigned k = 0; k < 2; k++)
        for (int two = 1; two >= 0; two--) {
            scope_set_display(2, two);
            scope_set_timebase(tb_of(tbs[k]));
            scope_set_sweep(SCOPE_SWEEP_NORMAL);
            scope_run(true);
            uint16_t n0 = fpga_read(0x19);
            CHECK(fpga_read(0x11) & 0x80);
            run_ms(k ? 30 : 10);
            unsigned n = (uint16_t)(fpga_read(0x19) - n0);
            scope_run(false);
            CHECK(until(stopped, 50) && n >= 2);
            char what[60];
            snprintf(what, sizeof what, "running at %s, %u records", tbs[k], n);
            hires_edge(what, two, true);
        }
    hires_done();
}

// In segments: each one's words and trigger, whole periods between them
static void hires_segments(void) {
    hires_signals();
    CHECK(scope_set_acq(SCOPE_ACQ_HRES));
    for (int two = 1; two >= 0; two--) {
        scope_set_display(2, two);
        scope_set_timebase(tb_of("20us"));
        CHECK(scope_set_segments_n(1) && scope_set_segments(true));
        scope_set_sweep(SCOPE_SWEEP_SINGLE);
        CHECK(until(stopped, 400));
        struct scope_segs s;
        scope_segs(&s);
        CHECK(s.held == 5);
        double worst = 0;
        int64_t t, last = 0;
        for (unsigned i = 1; i <= s.held; i++) {
            CHECK(scope_segment_show(i, false) && scope_segment_time(i, &t));
            double off = remainder((double)(t - last) / 64, 40000);
            if (i > 1) worst = fabs(off) > worst ? fabs(off) : worst;
            last = t;
            hires_edge("a segment", two, true);
        }
        printf("segments, %d channels: times off whole periods by %.3f ns at most\n", two + 1, worst);
        CHECK(worst < 0.1);
        CHECK(scope_set_segments(false));
    }
    hires_done();
}

// Rolling: the ring's words from its start, at a window that isn't CH1's edge's
static void hires_roll(void) {
    streams((struct sig){.period = 65536, .amp = 100, .phase = 13}, (struct sig){.period = 50000, .amp = 60});
    CHECK(scope_set_acq(SCOPE_ACQ_HRES) && scope_set_roll(SCOPE_ROLL_ON));
    for (int two = 1; two >= 0; two--) {
        scope_set_display(2, two);
        scope_set_timebase(tb_of("20ms"));
        scope_set_sweep(SCOPE_SWEEP_AUTO);
        scope_run(true);
        run_ms(two ? 14 : 8);
        CHECK((fpga_read(0x11) & 0x60) == 0x60 && fpga_read(0x18) >> 8 == 1);
        uint32_t count = fpga_read(0x1E) | (uint32_t)fpga_read(0x1F) << 16, len = count / (two ? 2U : 1U);
        int win = window_now(two);
        scope_run(false);
        run_ms(1);
        len = len > 122 ? 120 : len > 2 ? len - 2 : 0;
        read_words(two, len);
        uint32_t bad[2] = {0, 0};
        for (int k = 0; k <= two; k++) {
            int64_t t0 = 0;
            bad[k] = place_words(k, len, memo_n[k], 1, true, win, &t0);
        }
        printf("rolling, %d channels: windows of %d, %lu and %lu words of %lu differ\n", two + 1, win, (unsigned long)bad[0], (unsigned long)bad[1], (unsigned long)len);
        CHECK(len >= 20 && bad[0] == 0 && bad[1] == 0);
    }
    CHECK(scope_set_roll(SCOPE_ROLL_AUTO));
    hires_done();
}

// The mode, the timebase and CH2 changed in the middle of captures: what is held after is the last setup's, whole
static void hires_changes(void) {
    hires_signals();
    scope_set_display(2, true);
    scope_set_timebase(tb_of("100us"));
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    scope_run(true);
    for (int k = 0; k < 14; k++) {
        for (int j = 0; j < 23 * (k + 1) + (k * 7) % 5; j++) scope_poll();
        if (k % 3 == 2) scope_set_timebase(tb_of(k & 1 ? "20us" : "1.0us"));
        else CHECK(scope_set_acq(k & 1 ? SCOPE_ACQ_SAMPLE : k & 2 ? SCOPE_ACQ_PEAK : SCOPE_ACQ_HRES));
        if (k % 5 == 4) scope_set_display(2, !(k & 1));
    }
    scope_set_display(2, true);
    scope_set_timebase(tb_of("100us"));
    CHECK(scope_set_acq(SCOPE_ACQ_HRES));
    run_ms(25);
    scope_run(false);
    CHECK(until(stopped, 80));
    hires_edge("after the changes", 1, true);
    scope_run(true);  // from a running capture to Sample at 1 GSa/s and back
    run_ms(2);
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    slow_signals();  // the edge comes too rarely for a record of 32 us to be placed by
    scope_set_timebase(tb_of("1.0us"));
    single();
    record_check("Sample at 1 us after it", 1e9, true, 1, false);
    hires_signals();
    CHECK(scope_set_acq(SCOPE_ACQ_HRES));
    scope_set_timebase(tb_of("20us"));
    single();
    hires_edge("and back", 1, true);
    hires_done();
}

// The mean forced by SCRATCH: cic.v's plain sum here
static void hires_mean(void) {
    static const char *const tbs[] = {"20us", "1.0ms"};
    hires_signals();
    fpga_write(0x09, 0x4D4E);
    CHECK(scope_set_acq(SCOPE_ACQ_HRES));
    for (unsigned k = 0; k < 2; k++)
        for (int two = 1; two >= 0; two--) {
            scope_set_display(2, two);
            scope_set_timebase(tb_of(tbs[k]));
            single();
            hires_edge(k ? "the mean at 1 ms" : "the mean at 20 us", two, false);
        }
    fpga_write(0x09, 0);
    hires_done();
}

// The I2C trigger in high resolution: the event's place among the filter's values, to two clocks
static void hires_i2c(void) {
    static const char *const tbs[] = {"20us", "100us"};
    int stop, ack = i2c_bus(&stop);
    scope_set_i2c_sda(1);
    CHECK(scope_set_trig_kind(SCOPE_TK_I2C) && scope_set_i2c(&i2c_wanted) && scope_set_acq(SCOPE_ACQ_HRES));
    for (unsigned k = 0; k < 2; k++) {
        scope_set_timebase(tb_of(tbs[k]));
        single();
        double t = fmod(hires_check(k ? "I2C at 100 us" : "I2C at 20 us", 1, true, 1200, 8), 48000);
        printf("  the trigger %.1f ns after the acknowledge's clock\n", t - ack);
        CHECK(fabs(t - ack) <= 16);
    }
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    i2c_done();
}

// The scope left stopped for five minutes: the converter goes off (its words on the pins), the core back on its own clock,
// and the record held stays, read and drawn; back on the scope's screen the ADC is set up again and records come
static void rest(void) {
    static int8_t kept[65536];
    struct scope_window w;
    scope_set_display(2, false);
    streams((struct sig){.period = 437, .amp = 80}, NONE);
    scope_set_timebase(tb_of("200ns"));
    single();
    scope_window(&w);
    CHECK(w.len > 60000 && read_all(1, w.len));
    memcpy(kept, rec[0], w.len);
    scope_away();
    run_ms(2);
    CHECK(up());
    unsigned before = n_sent;
    skip += 300000;
    for (int k = 0; k < 2000 && n_sent < before + 8U; k++) scope_poll(), skip += !(k & 3);
    for (int k = 0; k < 400; k++) scope_poll(), skip += !(k & 3);  // LS_CTL's steps after the words
    CHECK(adc_ls_state() == ADC_LS_OFF && !gw_ls_on_clock() && n_sent == before + 8U);
    int to;
    uint32_t word;
    CHECK(gw_ls_word(before + 5U, &to, &word) && to == GW_LS_CHIP && word == 0x0006B362U);
    streams((struct sig){.period = 1013, .amp = 30}, NONE);
    memset(rec, 0, sizeof rec);
    scope_window(&w);
    CHECK(read_all(1, w.len) && memcmp(kept, rec[0], w.len) == 0);
    scope_resume(false);
    scope_poll();  // which starts it
    start_up();
    CHECK(up() && gw_ls_on_clock() && read_all(1, w.len) && memcmp(kept, rec[0], w.len) == 0);
    wait_drawn();
    double per_col = 8 * w.rate_hz / 1e9;
    unsigned wrong, cols = panel_check(1, per_col, w.trig - 148.5 * per_col, w.len, &wrong);
    printf("after the rest: %lu values kept, %u columns drawn, %u wrong\n", (unsigned long)w.len, cols, wrong);
    CHECK(cols == 299 && wrong == 0);
    single();
    record_check("and a new one", 1e9, false, 1, false);
    slow_signals();
}

// The bench's lane check: the pattern's words, then a record of it, each wire counted. One wire a sample late, one with an
// error now and then, the other channel clean
static int64_t slip_at = 997;
static void lanes_pattern(void *user, uint64_t clock, struct gw_ls *s) {
    (void)user;
    for (int i = 0; i < 8; i++) {
        int64_t n = (int64_t)clock * 8 + i;
        uint8_t v = n / 5 & 1 ? 0x7D : 0x82, late = (n + 9) / 5 & 1 ? 0x7D : 0x82;
        s->ch[1][i] = (int8_t)(v ^ 0x80);
        v = (uint8_t)((v & ~8U) | (late & 8U));
        if (n % slip_at == 0) v ^= 0x40;
        s->ch[0][i] = (int8_t)(v ^ 0x80);
    }
}
// The counter takes one sample in eight, so it folds what is above 62.5 MHz: the reading against a record that shows it
static void counter_folds(void) {
    static const struct { unsigned period; const char *tb; double shown, counted; const char *quality; } k[] = {
        {10, "10ns", 100e6, 25e6, "UNCERTAIN"}, {40, "100ns", 25e6, 25e6, "CLEAN"}, {5, "10ns", 200e6, 50e6, "UNCERTAIN"},
        {10, "20us", 25e6, 25e6, "UNVERIFIED"}};  // the limit: a record as slow as the counter folds the same way
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    for (unsigned n = 0; n < sizeof k / sizeof k[0]; n++) {
        streams((struct sig){.period = k[n].period, .amp = 90}, NONE);
        scope_set_timebase(tb_of(k[n].tb));
        run_ms(230);  // two gates
        struct scope_meas m;
        double hz = 0, raw = 0;
        const char *quality = "none";
        unsigned group;
        char flag;
        scope_measure(1, &m);
        CHECK(oscfmt_measure_value(OSCFMT_FREQ, &m, &hz, &flag) && oscfmt_counter(&m, &raw, &quality, &group));
        printf("%.4g Hz at %s/div: shown %.6g, counter %.6g %s\n", 1e9 / k[n].period, k[n].tb, hz, raw, quality);
        CHECK(fabs(hz / k[n].shown - 1) < (k[n].period == 5 ? 0.03 : 1e-4) && fabs(raw / k[n].counted - 1) < 1e-3 && !strcmp(quality, k[n].quality));
        CHECK(!oscfmt_freq_unsure(&m));
    }
}

// Two changes of the timebase within one long gate: its length isn't known for a while, the fold is seen without it
static void counter_steps(void) {
    struct scope_meas m;
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    streams((struct sig){.period = 10, .amp = 90}, NONE);  // 100 MHz
    scope_set_timebase(tb_of("10ms"));
    do run_ms(2), scope_measure(1, &m);
    while (m.gate_ticks < 200 * (gw_ms_ns() / 8));  // a gate of 240 ms has ended just now
    run_ms(130);  // longer into the next one than the two set below
    scope_set_timebase(tb_of("5.0ms"));
    scope_set_timebase(tb_of("10ns"));
    unsigned unknown = 0, wrong = 0;
    for (int i = 0; i < 8; i++) {
        run_ms(15);
        double hz = 0, raw = 0;
        const char *quality = "none";
        unsigned group;
        char flag;
        scope_measure(1, &m);
        bool read = oscfmt_measure_value(OSCFMT_FREQ, &m, &hz, &flag) && oscfmt_counter(&m, &raw, &quality, &group);
        unknown += !m.gate_len && m.gate_cycles;
        wrong += read && (fabs(hz / 100e6 - 1) > 1e-3 || !strcmp(quality, "CLEAN"));
    }
    printf("10 ms, 5 ms and 10 ns/div in a row: %u of 8 readings of a gate of unknown length, %u wrong\n", unknown, wrong);
    CHECK(unknown > 0 && wrong == 0);
}

static char *answer(int (*q)(const scpi_req_t *, scpi_out_t *), const char *params) {
    static char buf[200];
    scpi_out_t out = {.buf = buf, .cap = sizeof buf};
    scpi_req_t req = {.params = params};
    int r = q(&req, &out);
    if (r != SCPI_OK) snprintf(buf, sizeof buf, "error %d", r);
    else buf[out.len] = 0;
    return buf;
}
static void bench(void) {
    scpi_req_t on = {.params = "ON"};
    scope_set_display(2, true);
    scope_set_timebase(tb_of("1.0us"));
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    CHECK(strncmp(answer(fpga_bench_q_lanes, "1"), "error", 5) == 0);
    unsigned before = n_sent;
    CHECK(fpga_bench_s_pattern(&on) == SCPI_OK);
    gw_ls_source(lanes_pattern, NULL);
    for (int k = 0; k < 2000 && adc_ls_busy(); k++) skip += !(k & 3), scope_poll();
    CHECK(!adc_ls_busy() && n_sent == before + 6U);
    scope_run(true);
    run_ms(20);
    scope_run(false);
    CHECK(until(stopped, 100));
    long v[9];
    CHECK(sscanf(answer(fpga_bench_q_lanes, "2"), "%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8) == 9);
    for (int b = 1; b < 9; b++) CHECK(v[b] == 0);
    char *a = answer(fpga_bench_q_lanes, "1");
    printf("lanes of CH1: %s\n", a);
    CHECK(sscanf(a, "%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8) == 9);
    for (int b = 1; b < 9; b++) CHECK(b == 4 ? labs(v[b] - v[0] / 5) <= 1 : b == 7 ? labs(v[b] - v[0] / slip_at) <= 1 && v[b] > 0 : v[b] == 0);
    // As tools/host/adcsweep.py takes one: a Single that the pattern can't trigger, forced until it stops
    CHECK(scope_set_source(2));  // CH1's bad wires here could
    scope_set_trigger_uv(240000);
    static const struct { const char *tb; uint32_t depth; bool every; } rec[] = {
        {"1.0us", 32768, true}, {"100ns", 32768, true}, {"100ns", 8000, true}, {"1.0us", 8000, false}, {"10us", 32768, false}};
    for (unsigned n = 0; n < sizeof rec / sizeof rec[0]; n++) {  // every: the record holds every sample, else it is refused
        CHECK(scope_set_depth(rec[n].depth));
        scope_set_timebase(tb_of(rec[n].tb));
        scope_set_sweep(SCOPE_SWEEP_SINGLE);
        scope_run(true);
        CHECK(!until(stopped, 20) && strncmp(answer(fpga_bench_q_lanes, "2"), "error", 5) == 0);
        int k = 0;
        while (!until(stopped, 1) && k++ < 50) CHECK(scope_force_trigger());
        CHECK(stopped());
        a = answer(fpga_bench_q_lanes, "2");
        printf("%s/div, %lu values set: forced %d times, %s\n", rec[n].tb, (unsigned long)scope_depth(), k, a);
        CHECK(rec[n].every ? sscanf(a, "%ld,%ld", v, v + 1) == 2 && v[0] >= 1000 && v[1] == 0 : strncmp(a, "error", 5) == 0);
    }
    gw_ls_source(lanes, NULL);
}

static const struct { const char *name; void (*fn)(void); } parts[] = {
    {"start", start}, {"rates", rates}, {"triggers", triggers}, {"running", running}, {"traces", traces}, {"thin", thin}, {"uart", uart},
    {"pause", waiting}, {"curve", curve}, {"curve_running", curve_running}, {"curve_older", curve_older}, {"curve_segments", curve_segments}, {"segment_reads", segment_reads}, {"curve_average", curve_average},
    {"i2c", i2c}, {"i2c_fast", i2c_fast}, {"hires", hires}, {"hires_running", hires_running}, {"hires_segments", hires_segments},
    {"hires_roll", hires_roll}, {"hires_changes", hires_changes}, {"hires_mean", hires_mean}, {"hires_i2c", hires_i2c},
    {"averages", averages}, {"no_average", no_average}, {"fine", fine}, {"segments", segments}, {"peak", peak}, {"ranges", ranges},
    {"lost", lost}, {"zero", zero}, {"rest", rest}, {"bench", bench}, {"counter_folds", counter_folds}, {"counter_steps", counter_steps}};

int main(int argc, char **argv) {
    boot();
    for (unsigned k = 0; k < sizeof parts / sizeof parts[0]; k++) {
        bool on = argc < 2;
        for (int a = 1; a < argc; a++) on = on || strcmp(argv[a], parts[k].name) == 0;
        if (on) parts[k].fn();
    }
    CHECK(gw_bus_errors() == 0);
    printf("test_gw_ls: %d checks, %d failures, %.0f ms of the model's\n", checks, failures, (double)gw_time_ns() / 1e6);
    gw_close();
    return failures != 0;
}
