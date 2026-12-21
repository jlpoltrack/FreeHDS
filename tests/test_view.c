// WAV:VIEW? through the real scope.c and stock's backend on a fake FPGA that draws a known picture: the window WAV:STAR..STOP
// asks for, as a panel cuts it from WAV:PRE?, gets the columns drawn at its samples' times (at every kind of timebase,
// one and two channels, positions off the centre); a window past the screen gets the columns themselves.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "decode_scpi.h"
#include "deepread.h"
#include "keyev.h"
#include "keys.h"
#include "modes.h"
#include "res.h"
#include "scope.h"
#include "scope_hw.h"
#include "scpi.h"
#include "timebase.h"
#include "trigout.h"
#include "usb.h"
#include "wav_calc.h"
#include "zoyi_scpi.h"

enum trigout_err trigout_source_gen(void) { return TRIGOUT_NONE; }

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

static uint32_t now_ms;
uint32_t board_millis(void) { return now_ms++; }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

// ---- the picture: each column its own (max, min), with a spike one column wide ----
enum { COLS = SCOPE_SCREEN_POINTS / 2, SPIKE = 163 };
static bool single;  // one value a column (stock at 100 ns/div and faster)
static int8_t top(int ch, int c) { return (int8_t)(c == SPIKE ? 110 : c * 7 % 80 - (ch == 2 ? 60 : 20)); }
static int8_t bottom(int ch, int c) { return (int8_t)(single ? top(ch, c) : top(ch, c) - 3 - c % 5); }

static uint16_t regs[256];
static unsigned stream[2];
void fpga_write(uint8_t r, uint16_t v) {
    regs[r] = v;
    if (r == 0x3A) stream[0] = stream[1] = 0;
}
uint16_t fpga_read(uint8_t r) {
    if (r == 0x4B || r == 0x4C) {  // one value to discard, then the columns
        int ch = r - 0x4A;
        int k = (int)stream[ch - 1]++ - 1;
        if (k < 0) return 0x55;
        int c = single ? k : k / 2;
        return (uint8_t)(single || k % 2 == 0 ? top(ch, c) : bottom(ch, c));
    }
    return r == 0x4E ? regs[0x39] == 1 : r == 0x3B ? regs[0x3A] == 1 : r == 0x3E ? regs[0x2D] == 1 : 0;
}

// The rest of the main image as zoyi_scpi.c sees it
bool res_acq_may_hold(void) { return true; }
uint16_t keys_code(void) { return KEYS_IDLE; }
void uart_link_poll(void) {}
enum app_mode modes_current(void) { return MODE_SCOPE; }
bool modes_set(enum app_mode m, uint32_t now) {
    (void)now;
    return m == MODE_SCOPE;
}
void modes_scope_run(bool run) { scope_run(run); }
bool usb_tx_busy(void) { return false; }
bool decode_scpi_ready(void) { return true; }
int keyev_by_name(const char *n) {
    (void)n;
    return 0;
}

// ---- the client ----
static char tb[512];
static const uint8_t *ext;
static size_t ext_len, text_len;

static const char *run(const char *line) {
    static char lb[SCPI_LINE_MAX + 1];
    scpi_out_t out = {.buf = tb, .cap = sizeof tb - 1};
    strcpy(lb, line);
    tb[0] = 0;
    if (scpi_execute(lb, strlen(lb), &out)) tb[out.len] = 0;
    text_len = out.len;
    while (!out.ext_len && out.len && tb[out.len - 1] == '\n') tb[--out.len] = 0;
    ext = out.ext;
    ext_len = out.ext_len;
    return tb;
}

static void runf(const char *fmt, long n) {
    char c[64];
    snprintf(c, sizeof c, fmt, n);
    (void)run(c);
}

struct view {
    int nch;
    long points;
    double xinc, xorig;
    const uint8_t *data[2];
};

static bool view(const char *line, struct view *v) {
    unsigned long len;
    int at = 0;
    run(line);
    if (sscanf(tb, "#9%9lu%*u,%d\n%n", &len, &v->nch, &at) != 2 || !at) return false;
    if (len != text_len - 11 + ext_len) return false;
    for (int i = 0; i < v->nch; i++) {
        long pts;
        int ch, n = 0;
        double xi, xo;
        if (sscanf(tb + at, "CHAN%d,0,1,%ld,1,%lf,%lf,0,%*f,%*f,128\n%n", &ch, &pts, &xi, &xo, &n) != 4 || !n || ch != i + 1) return false;
        if (i && (pts != v->points || xi != v->xinc || xo != v->xorig)) return false;
        v->points = pts, v->xinc = xi, v->xorig = xo;
        v->data[i] = ext + i * 2 * pts;
        at += n;
    }
    return (size_t)at == text_len && ext_len == (size_t)(v->nch * 2 * v->points);
}

// The column drawn at T seconds from the trigger, by what the scope says of its screen: the window's map where a column
// holds a sample or more, else S_DIV / 25 a column with the trigger at column 150 - h
static double column_at(double t, double s_div, int h) {
    struct scope_window w;
    scope_window(&w);
    if (s_div / 25 * w.rate_hz > 0.99) return floor((t * w.rate_hz + w.trig - w.start + 0.5) / w.step);
    return floor(t / (s_div / 25) + 150 - h + 0.5);
}

static void window(double s_div, int h, int buckets) {
    double xi, xo;
    long len;
    run("WAV:SNAP;:WAV:SOUR CHAN1;:WAV:POIN 0");
    CHECK(sscanf(run("WAV:PRE?"), "0,0,%ld,1,%lf,%lf", &len, &xi, &xo) == 3);
    long trig = (long)floor(-xo / xi + 0.5), span = lround(10 * s_div / xi);
    long first = trig - lround((0.5 - h / 300.0) * (double)span), end = first + span;  // ten divisions, TRIG:POS
    runf("WAV:STAR %ld", first + 1);
    runf("WAV:STOP %ld", end);
    char line[32];
    snprintf(line, sizeof line, "WAV:VIEW? %d", buckets);
    struct view v;
    CHECK(view(line, &v));
    long stride = span > buckets ? (span + buckets - 1) / buckets : 1;
    if (getenv("VIEW_DEBUG")) {
        struct scope_window w;
        scope_window(&w);
        printf("%g h %d n %d: len %ld trig %ld window %ld..%ld; map start %g step %g trig %g rate %g; points %ld\n", s_div, h, buckets, len, trig,
               first, end, (double)w.start, (double)w.step, (double)w.trig, w.rate_hz, v.points);
    }
    CHECK(v.points == (span + stride - 1) / stride && fabs(v.xinc / (xi * (double)stride) - 1) < 1e-8);
    CHECK(lround((double)first - v.xorig / xi) == trig);  // the origin WAV:PRE? told
    unsigned bad = 0, spikes = 0;
    for (int i = 0; i < v.nch; i++) {
        for (long k = 0; k < v.points; k++) {
            bool same = false;
            long last = first + (k + 1) * stride < end ? stride - 1 : end - 1 - first - k * stride;
            for (int side = -1; side <= 1; side += 2) {  // a sample on the edge of two columns is in either
                int lo = 127, hi = -128;
                double t0 = v.xorig + (double)k * v.xinc + side * 1e-3 * xi;
                for (int c = (int)column_at(t0, s_div, h); c <= (int)column_at(t0 + (double)last * xi, s_div, h); c++) {
                    if (c < 0 || c >= COLS) continue;
                    lo = bottom(i + 1, c) < lo ? bottom(i + 1, c) : lo;
                    hi = top(i + 1, c) > hi ? top(i + 1, c) : hi;
                }
                same = same || (v.data[i][2 * k] == wav_byte((int8_t)lo) && v.data[i][2 * k + 1] == wav_byte((int8_t)hi));
            }
            bad += !same;
            spikes += v.data[i][2 * k + 1] == wav_byte(110);
        }
    }
    if (bad) printf("%g s/div, %d channels, position %d, %d buckets: %u wrong\n", s_div, v.nch, h, buckets, bad);
    CHECK(bad == 0 && (spikes >= (unsigned)v.nch || xi > 1.01 * s_div / 25));  // faster, a column may lie between samples
}

// The columns themselves, on their own axis
static void columns(const struct view *v, double s_div, int h) {
    CHECK(v->points == COLS);
    unsigned bad = 0;
    for (int i = 0; i < v->nch; i++) {
        for (int c = 0; c < COLS; c++) {
            bad += v->data[i][2 * c] != wav_byte(bottom(i + 1, c)) || v->data[i][2 * c + 1] != wav_byte(top(i + 1, c));
            bad += (int)column_at(v->xorig + c * v->xinc, s_div, h) != c;
        }
    }
    CHECK(bad == 0);
}

// The last window on the screen, and one sample past either side of it
static void edges(double s_div) {
    struct scope_window w;
    struct view v;
    scope_window(&w);
    long first = (long)w.start + 1, end = (long)w.start + (long)(w.step * COLS);  // 1-based: column 0 to 299
    for (int out = -1; out <= 1; out++) {  // the trigger's fraction of a sample may take one sample at either end
        runf("WAV:STAR %ld", first + (out < 0 ? -2 : 1));
        runf("WAV:STOP %ld", end + (out > 0 ? 2 : -1));
        CHECK(view("WAV:VIEW? 1024", &v));
        if (out) columns(&v, s_div, 0);
        else CHECK(v.points != COLS && v.data[0][1] == wav_byte(top(1, 0)) && v.data[0][2 * v.points - 1] == wav_byte(top(1, COLS - 1)));
    }
    run("WAV:STAR 1;:WAV:STOP 8000");  // the whole record
    CHECK(view("WAV:VIEW?", &v));
    columns(&v, s_div, 0);
}

int main(void) {
    static const int tbs[] = {3, 4, 5, 7, 9, 11, 16};  // 50, 100, 200 ns, 1, 5, 20 us, 1 ms
    static const int hs[] = {0, 1, 37, 120, -50, -90};
    static const int ns[] = {1024, 512, 320, 100};
    scope_init();
    CHECK(scope_hw == &scope_hw_stock);
    scpi_init("SER", "1");
    static uint32_t inject;
    zoyi_scpi_register("0", &inject);
    for (int two = 0; two < 2; two++) {
        scope_set_display(2, two);
        for (unsigned i = 0; i < sizeof tbs / sizeof *tbs; i++) {
            double s_div = timebase_seconds((unsigned)tbs[i]);
            struct scope_window w;
            scope_set_timebase((unsigned)tbs[i]);
            single = s_div < 150e-9 || (two && s_div < 250e-9);
            for (unsigned k = 0; k < sizeof hs / sizeof *hs; k++) {
                CHECK(scope_set_hoff(hs[k]));
                for (unsigned n = 0; n < sizeof ns / sizeof *ns; n++) window(s_div, hs[k], ns[n]);
            }
            scope_set_hoff(0);
            scope_window(&w);
            if (w.step > 1) edges(s_div);
        }
    }
    while (scpi_error_pop()) {}
    CHECK(strcmp(run("WAV:VIEW? 99"), "NAN") == 0 && scpi_error_pop() == -222);  // 100 to 1024, as OpenOSC's
    CHECK(strcmp(run("WAV:VIEW? 1025"), "NAN") == 0 && scpi_error_pop() == -222);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
