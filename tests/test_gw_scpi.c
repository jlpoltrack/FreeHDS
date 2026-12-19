// zoyi_scpi.c's record commands on our gateware's Verilated core (docs/gateware-firmware.md step 5): ACQ:MDEP judged
// and answered from the next capture's format, not a stored record's; WAV:FRAM? and WAV:DATA? describing the record the
// lease takes after a timebase or length change; WAV:DATA? of a 64K record while captures follow each other; a lease
// with no record to hold (Normal, the signal gone) answers NAN and leaves the scope running, and one during a waiting
// Stop at once.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "decode_scpi.h"
#include "deepread.h"
#include "gw_model.h"
#include "keyev.h"
#include "keys.h"
#include "modes.h"
#include "res.h"
#include "scope.h"
#include "scope_hw.h"
#include "scope_priv.h"
#include "scpi.h"
#include "usb.h"
#include "wav_calc.h"
#include "zoyi_scpi.h"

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

// The rest of the main image as zoyi_scpi.c sees it: the scope screen, no key, the record buffer free
bool res_acq_may_hold(void) { return true; }
uint16_t keys_code(void) { return KEYS_IDLE; }
void uart_link_poll(void) { gw_run_us(10); }  // the lease's wait polls it: the model's time passes there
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

// ---- the ADC: a sine per channel, and the vertical scaling the record holds it at (as test_gw_meas) ----

static struct sig {
    double period, amp, phase;
    bool on;
} sig[2];

static int8_t sample(int k, double t) {
    if (!sig[k].on) return (int8_t)(((uint64_t)t % 3U) - 1U);
    double v = sig[k].amp * sin(2 * M_PI * fmod(t / sig[k].period + sig[k].phase, 1.0));
    return (int8_t)lround(v > 127 ? 127 : v < -128 ? -128 : v);
}

static void adc(void *user, uint64_t clock, struct gw_adc *s) {
    (void)user;
    double t = (double)clock;
    s->a_rise = (uint8_t)sample(0, t);
    s->b_rise = (uint8_t)(sig[1].on ? sample(1, t) : sample(0, t + 0.5));
    s->a_fall = s->a_rise;
    s->b_fall = s->b_rise;
}

static int trim[2], off[2], clip[2];
static int scaled(int k, double t) {
    int s = sample(k, t) + off[k];
    s = s > clip[k] ? clip[k] : s < -clip[k] ? -clip[k] : s;
    int v = (s * trim[k]) >> 10;
    return v > 127 ? 127 : v < -128 ? -128 : v;
}

static int8_t rec[65536];

// The record against the scaled stream, value i at clock o + i x per (o searched over a period): values that differ
static unsigned match(int k, uint32_t len, double per) {
    trim[0] = (int16_t)fpga_read(0x64);
    trim[1] = (int16_t)fpga_read(0x65);
    off[1] = (int8_t)(fpga_read(0x66) >> 8);
    clip[0] = fpga_read(0x67) & 0xFF;
    clip[1] = fpga_read(0x67) >> 8;
    unsigned best = len + 1;
    for (double o = 0; o < sig[k].period && best; o += 1) {
        unsigned bad = 0;
        for (uint32_t i = 0; i < len && bad < best; i++) bad += rec[i] != scaled(k, o + i * per);
        best = bad < best ? bad : best;
    }
    return best;
}

static void run_ms(uint32_t ms) {
    uint64_t end = gw_time_ns() + (uint64_t)ms * 1000000U;
    while (gw_time_ns() < end) {
        scope_poll();
        gw_run_us(50);
    }
}

static bool stopped(void) {
    struct scope_info i;
    scope_info(&i);
    return !i.running;
}

// Polled until a record is complete and the next capture has begun filling, then us more
static void into_next_capture(uint32_t us) {
    uint64_t end = gw_time_ns() + 200000000U;
    bool done = false;
    while (gw_time_ns() < end) {
        scope_poll();
        uint16_t s = fpga_read(0x1A);
        done = done || (s & 8U);
        if (done && ((s & 7U) == 2U || (s & 7U) == 3U)) break;
        gw_run_us(20);
    }
    CHECK(gw_time_ns() < end);
    gw_run_us(us);
}

// ---- the client ----

static char tb[512];
static uint8_t reply[2 * 65536 + 600];
static size_t reply_len;

// A line through the parser, every streamed piece taken as a transport would
static void run(const char *line) {
    static char lb[SCPI_LINE_MAX + 1];
    scpi_out_t out = {.buf = tb, .cap = sizeof tb};
    strcpy(lb, line);
    reply_len = 0;
    if (!scpi_execute(lb, strlen(lb), &out)) return;
    memcpy(reply, tb, out.len);
    reply_len = out.len;
    const uint8_t *p = out.ext;
    size_t n = out.ext_len;
    while (p && n) {
        CHECK(reply_len + n <= sizeof reply);
        memcpy(reply + reply_len, p, n);
        reply_len += n;
        if (!out.more) break;
        const uint8_t *next = NULL;
        n = out.more(NULL, 0, &next);
        p = next;
    }
    reply[reply_len] = 0;
}

static const char *q(const char *line) {
    run(line);
    while (reply_len && reply[reply_len - 1] == '\n') reply[--reply_len] = 0;
    return (const char *)reply;
}

static int err(void) { return scpi_error_pop(); }
static void clear_errors(void) {
    while (scpi_error_pop()) {
    }
}

// WAV:FRAM?'s first preamble: its points and xinc
static void frame_pre(long *points, double *xinc) {
    const char *nl = strchr((const char *)reply + 11, '\n');  // "#9" and nine digits, "seq,n\n"
    *points = 0;
    *xinc = 0;
    if (!nl || strncmp(nl + 1, "CHAN", 4) != 0) return;
    char line[200];
    const char *e = strchr(nl + 1, '\n');
    size_t len = e ? (size_t)(e - nl - 1) : 0;
    memcpy(line, nl + 1, len < sizeof line ? len : sizeof line - 1);
    line[len < sizeof line ? len : sizeof line - 1] = 0;
    char *f[12];
    int nf = 0;
    for (char *s = strtok(line, ","); s && nf < 12; s = strtok(NULL, ",")) f[nf++] = s;
    if (nf < 6) return;
    *points = atol(f[3]);
    *xinc = atof(f[5]);
}

// ---- tests ----

static void boot(void) {
    CHECK(gw_open(NULL));
    while (fpga_read(0x49) != 1) {}
    sc.ch1.range = 4;
    sc.ch2.range = 4;
    scope_init();
    CHECK(scope_hw == &scope_hw_fh);
    scope_settled();
    scope_set_probe(1, 1);
    scope_set_probe(2, 1);
    gw_adc_source(adc, NULL);
    scope_set_source(1);
    scope_set_edge(false);
    scope_set_trigger_uv(0);
    scpi_init("SER", "1");
    static uint32_t inject;
    zoyi_scpi_register("0", &inject);
}

// ACQ:MDEP with a stored record shown: judged and answered from the next capture's format (OpenOSC's configuration)
static void mdep(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .on = true};
    sig[1] = (struct sig){.period = 191, .amp = 60, .on = true};
    scope_set_display(2, true);
    scope_set_timebase(9);
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    uint64_t end = gw_time_ns() + 200000000U;
    while (!stopped() && gw_time_ns() < end) scope_poll();
    struct scope_window w;
    scope_window(&w);
    CHECK(stopped() && w.len == 8000);
    clear_errors();
    q("ACQ:MDEP 16384");  // raised past the stored record's 8000
    CHECK(err() == 0 && scope_depth() == 16384 && strcmp(q("ACQ:MDEP?"), "16384") == 0);
    q("ACQ:MDEP 20000");  // two channels: 32768 holds it
    CHECK(err() == 0 && scope_depth() == 32768 && strcmp(q("ACQ:MDEP?"), "32768") == 0);
    q("ACQ:MDEP 40000");  // 65536 asked, two channels hold 32768: refused, the length as it was
    CHECK(err() == -222 && scope_depth() == 32768 && strcmp(q("ACQ:MDEP?"), "32768") == 0);
    scope_window(&w);
    CHECK(w.len == 8000);  // the stored record stays as it is
    scope_set_display(2, false);
    q("ACQ:MDEP 40000");
    CHECK(err() == 0 && scope_depth() == 65536 && strcmp(q("ACQ:MDEP?"), "65536") == 0);
    q("ACQ:MDEP 8000");
    CHECK(err() == 0 && strcmp(q("ACQ:MDEP?"), "8000") == 0);
}

// After a timebase or length change, WAV:FRAM? and WAV:DATA? describe the record the lease takes, not the one before
static void after_change(void) {
    scope_set_display(2, true);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_run(true);
    run_ms(5);
    q("WAV:STAR 1;:WAV:POIN 0;:WAV:SOUR CHAN1");
    clear_errors();
    long points;
    double xinc;
    run("WAV:FRAM?");
    frame_pre(&points, &xinc);
    CHECK(points == 8000 && fabs(xinc - 8e-9) < 1e-15);  // 5 us/div, two channels: 125 MS/s
    q("TIM:SCAL 1e-5");  // 10 us/div: 62.5 MS/s
    run("WAV:FRAM?");
    frame_pre(&points, &xinc);
    printf("WAV:FRAM? after 10 us/div: %ld points, xinc %.3g s\n", points, xinc);
    CHECK(err() == 0 && points == 8000 && fabs(xinc - 16e-9) < 1e-15);
    q("WAV:SNAP;:ACQ:MDEP 16384");
    run("WAV:DATA?");
    printf("WAV:DATA? after ACQ:MDEP 16384: %.7s, %zu bytes\n", (const char *)reply, reply_len);
    CHECK(err() == 0 && strncmp((const char *)reply, "#516384", 7) == 0 && reply_len == 7 + 16384);
    q("WAV:SNAP;:ACQ:MDEP 8000");
}

// One channel's 64K at 100 us/div (DIV 25, 13 ms a record), read while captures follow each other: the lease's pause
// 3 ms into a capture, which wrote over the shown record, waits for it; the block is one capture's, equal to the stream
static void data_running(void) {
    scope_set_display(2, false);
    scope_set_timebase(13);
    q("ACQ:MDEP 65536");
    q("WAV:SNAP");
    run_ms(40);
    into_next_capture(3000);
    run("WAV:DATA?");
    CHECK(err() == 0 && strncmp((const char *)reply, "#565536", 7) == 0 && reply_len == 7 + 65536);
    for (uint32_t a = 0; a < 65536; a += DEEP_LEN) {  // the leased record, held: the bytes sent are its values
        unsigned n = 65536 - a < DEEP_LEN ? 65536 - a : DEEP_LEN;
        CHECK(deep_read_at(1, rec + a, a, n) == (int)n);
    }
    unsigned same = 0;
    for (unsigned i = 0; i < 65536; i++) same += reply[7 + i] == wav_byte(rec[i]);
    unsigned bad = match(0, 65536, 25);
    printf("WAV:DATA? of a 64K record while running: %u of 65536 values differ from the stream\n", bad);
    CHECK(same == 65536 && bad == 0);
    q("WAV:SNAP;:ACQ:MDEP 8000");
    scope_set_timebase(9);
}

// Review of 316c12f7: during a Stop that waits for a 64K capture a read answers NAN at once (no pause is allowed
// before it ends, so a wait would be for nothing); once stopped, the Stop's record
static void read_while_stopping(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .on = true};
    scope_set_display(2, false);
    scope_set_timebase(13);
    q("ACQ:MDEP 65536");
    q("WAV:SNAP");
    run_ms(40);
    into_next_capture(1000);
    q("STOP");
    struct scope_info si;
    scope_info(&si);
    CHECK(si.running && si.stopping);
    clear_errors();
    uint64_t t0 = gw_time_ns();
    CHECK(strcmp(q("WAV:DATA?"), "NAN") == 0 && err() == -230);
    uint64_t took = gw_time_ns() - t0;
    printf("WAV:DATA? while a Stop waits: NAN after %.3f ms\n", (double)took / 1e6);
    CHECK(took < 1000000U);
    uint64_t end = gw_time_ns() + 40000000U;
    while (!stopped() && gw_time_ns() < end) run_ms(1);
    run("WAV:DATA?");
    CHECK(stopped() && err() == 0 && strncmp((const char *)reply, "#565536", 7) == 0 && reply_len == 7 + 65536);
    q("WAV:SNAP;:ACQ:MDEP 8000;:RUN");
    scope_set_timebase(9);
}

// Review of 87afb7f9: a lease that found no record held the pause for good. 64K in Normal, the signal gone: a host
// asking WAV:DATA? again and again gets NAN while the scope runs on, so it records again once the signal is back. Then
// a second STOP drops a capture (no record); RUN at 8K in Normal with no signal: the pause finds none, holds none.
static void lease_no_record(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .on = true};
    scope_set_display(2, false);
    scope_set_timebase(13);
    q("ACQ:MDEP 65536");
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    run_ms(40);
    into_next_capture(3000);  // the capture under way wrote over the record: none is shown
    sig[0].on = false;
    run_ms(20);
    clear_errors();
    for (int k = 0; k < 4; k++) {
        CHECK(strcmp(q("WAV:DATA?"), "NAN") == 0 && err() == -230 && !scope_paused());
        CHECK(strcmp(q("WAV:SEQ?"), "NAN") == 0 && err() == -230 && !scope_paused());
        run_ms(5);
    }
    sig[0].on = true;
    run_ms(40);
    run("WAV:DATA?");
    printf("64K Normal, the signal back: %.7s, %zu bytes\n", (const char *)reply, reply_len);
    CHECK(err() == 0 && strncmp((const char *)reply, "#565536", 7) == 0 && reply_len == 7 + 65536);
    q("WAV:SNAP");
    into_next_capture(3000);
    q("STOP");
    struct scope_info si;
    scope_info(&si);
    CHECK(si.running && si.stopping);
    q("STOP");
    scope_poll();
    CHECK(stopped() && !scope_has_record());
    q("ACQ:MDEP 8000");
    sig[0].on = false;
    q("RUN");
    clear_errors();
    CHECK(strcmp(q("WAV:DATA?"), "NAN") == 0 && err() == -230 && !scope_paused() && !stopped());
    sig[0].on = true;
    run_ms(10);
    run("WAV:DATA?");
    CHECK(err() == 0 && strncmp((const char *)reply, "#48000", 6) == 0 && reply_len == 6 + 8000);
    q("WAV:SNAP");
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_set_timebase(9);
}

int main(void) {
    boot();
    mdep();
    after_change();
    data_running();
    read_while_stopping();
    lease_no_record();
    CHECK(gw_bus_errors() == 0);
    printf("%llu clocks (%.2f ms model time)\n", (unsigned long long)gw_clocks(), (double)gw_time_ns() / 1e6);
    gw_close();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
