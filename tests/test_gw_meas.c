// Step 5 under our gateware's Verilated core (docs/gateware-firmware.md): scope_measure from the MEAS words against the
// record read back (max, min, mean, RMS, periods, widths, rise time, duty), the frequency counters and their gate, Auto
// Setup on an open input and on a sine from other trigger kinds, a 64K record read in pieces against the stream and
// panned past 8000 values, high resolution's record formats and measurement scale.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "autoset.h"
#include "deepread.h"
#include "gw_model.h"
#include "oscfmt.h"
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

static unsigned n_att;

uint16_t fpga_read(uint8_t index) { return gw_read(index); }
void fpga_write(uint8_t index, uint16_t value) {
    n_att += index == 0x60;
    gw_write(index, value);
}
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

// ---- the ADC's streams: a sine or a square per channel, in counts or (volts) through the channel's V/div ----

static struct sig {
    double period, amp, phase, duty;  // clocks; counts (volts when volts); duty > 0: a square, high that fraction
    bool on, volts;
} sig[2];

static int8_t sample(int k, double t) {
    if (!sig[k].on) return (int8_t)(((uint64_t)t % 3U) - 1U);  // an open input: a count of noise
    double ph = fmod(t / sig[k].period + sig[k].phase, 1.0), v;
    v = sig[k].duty > 0 ? (ph < sig[k].duty ? sig[k].amp : -sig[k].amp) : sig[k].amp * sin(2 * M_PI * ph);
    if (sig[k].volts) v *= 25.0 * 1000.0 / (double)scope_range_mv(scope_chan(k + 1)->range);
    v = v > 127 ? 127 : v < -128 ? -128 : v;
    return (int8_t)lround(v);
}

static void adc(void *user, uint64_t clock, struct gw_adc *s) {
    (void)user;
    double t = (double)clock;
    s->a_rise = (uint8_t)sample(0, t);
    s->b_rise = (uint8_t)(sig[1].on ? sample(1, t) : sample(0, t + 0.5));
    s->a_fall = s->a_rise;
    s->b_fall = s->b_rise;
}

// vertical_half.v: plus the offset, clipped, times the trim / 1024 rounded down, within 8 bits (vert_now's registers)
static int trim[2], off[2], clip[2];
static void vert_now(void) {
    trim[0] = (int16_t)fpga_read(0x64);
    trim[1] = (int16_t)fpga_read(0x65);
    off[0] = 0;
    off[1] = (int8_t)(fpga_read(0x66) >> 8);
    clip[0] = fpga_read(0x67) & 0xFF;
    clip[1] = fpga_read(0x67) >> 8;
}
static int scaled(int k, double t) {
    int s = sample(k, t) + off[k];
    s = s > clip[k] ? clip[k] : s < -clip[k] ? -clip[k] : s;
    int v = (s * trim[k]) >> 10;
    return v > 127 ? 127 : v < -128 ? -128 : v;
}

// ---- helpers ----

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
    return i.state == SCOPE_STOP && !i.running;
}

static void poll_until(bool (*done)(void), uint32_t limit_ms) {
    uint64_t end = gw_time_ns() + (uint64_t)limit_ms * 1000000U;
    while (!done() && gw_time_ns() < end) scope_poll();
}

// Two trace passes of the record shown: the second's edges are judged by the first's levels
static void two_passes(void) {
    scope_poll();
    uint32_t f0 = gw_panel_frames();
    uint64_t end = gw_time_ns() + 200000000U;
    while ((!(fpga_read(0xD0) & 0x40) || gw_panel_frames() < f0 + 3) && gw_time_ns() < end) gw_run_us(200);
    CHECK(gw_time_ns() < end);
}

static int8_t rec[2][65536];

static void read_all(int ch, uint32_t len) {
    for (uint32_t a = 0; a < len; a += DEEP_LEN) {
        unsigned n = len - a < DEEP_LEN ? len - a : DEEP_LEN;
        CHECK(deep_read_at(ch, rec[ch - 1] + a, a, n) == (int)n);
    }
}

// The record against the scaled stream, value i at clock o + i x per (o searched over a period); the values that
// differ at the best o. vals: samples summed a value (high resolution), rounded half away from zero as hres_count.
static unsigned match(int k, uint32_t len, double per, unsigned vals) {
    unsigned best = len + 1;
    vert_now();
    for (double o = 0; o < sig[k].period && best; o += 1) {
        unsigned bad = 0;
        for (uint32_t i = 0; i < len && bad < best; i++) {
            int sum = 0;
            for (unsigned j = 0; j < vals; j++) sum += scaled(k, o + i * per + j * (per / vals));
            int want = (sum >= 0 ? sum + (int)vals / 2 : sum - (int)vals / 2) / (int)vals;
            bad += rec[k][i] != want;
        }
        best = bad < best ? bad : best;
    }
    return best;
}

static void single(void) {
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    poll_until(stopped, 200);
    CHECK(stopped());
}

static void single_forced(void) {  // no signal to trigger on
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    run_ms(5);
    scope_force_trigger();
    poll_until(stopped, 200);
    CHECK(stopped());
}

static double item(enum oscfmt_item it, const struct scope_meas *m) {
    double v;
    char f;
    return oscfmt_measure_value(it, m, &v, &f) ? v : NAN;
}

// ---- tests ----

static void boot(void) {
    CHECK(gw_open(NULL));
    while (fpga_read(0x49) != 1) {}
    sc.ch1.range = 4;  // 200 mV/div both: the attenuators stay as configured
    sc.ch2.range = 4;
    scope_init();
    CHECK(scope_hw == &scope_hw_fh && scope_can_autoset() && !scope_can_selfcal());
    scope_settled();
    scope_set_probe(1, 1);
    scope_set_probe(2, 1);
    gw_adc_source(adc, NULL);
    scope_set_source(1);
    scope_set_edge(false);
    scope_set_trigger_uv(0);
}

// What the gateware measures over the points in view: values START + 1 to START + 300 x STEP of the record
static void expect(int k, const struct scope_window *w, int *mx, int *mn, double *mean, double *rms) {
    *mx = -999, *mn = 999;
    double s = 0, q = 0;
    unsigned n = 0;
    for (int32_t i = w->start + 1; i <= w->start + (int32_t)(300 * w->step) && i < (int32_t)w->len; i++) {
        int v = rec[k][i];
        *mx = v > *mx ? v : *mx;
        *mn = v < *mn ? v : *mn;
        s += v;
        q += (double)v * v;
        n++;
    }
    *mean = s / n;
    *rms = sqrt(q / n);
}

// A sine on CH1, a 30 % square on CH2, two channels at 5 us/div (a value a clock): the readings against the record
static void readings(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .phase = 0.13, .on = true};
    sig[1] = (struct sig){.period = 400, .amp = 60, .duty = 0.3, .on = true};
    scope_set_display(2, true);
    scope_set_timebase(9);
    scope_set_pos(2, 10);
    single();
    two_passes();
    struct scope_window w;
    scope_window(&w);
    CHECK(w.len == 8000 && w.step == 25 && w.rate_hz == 125e6);
    for (int ch = 1; ch <= 2; ch++) {
        read_all(ch, w.len);
        int mx, mn, pos = ch == 2 ? 10 : 0;
        double mean, rms;
        expect(ch - 1, &w, &mx, &mn, &mean, &rms);
        struct scope_meas m;
        scope_measure(ch, &m);
        double avg = m.avg_sum / 600.0 - m.pos, r = sqrt(m.rms_sum / 600.0);
        printf("CH%d: max %d (%d) min %d (%d) mean %.3f (%.3f) rms %.3f (%.3f) periods %d span %d\n", ch, m.max - pos,
               mx, m.min - pos, mn, avg, mean, r, rms, m.periods, m.span);
        CHECK(m.on && m.pos == pos && abs(m.max - pos - mx) <= 1 && abs(m.min - pos - mn) <= 1);
        CHECK(fabs(avg - mean) < 0.05 && fabs(r - rms) < 0.005 * rms && m.rate_hz == 125e6);
        double period = ch == 1 ? 277 : 400, hz = 125e6 / period;
        CHECK(m.periods >= 17 && fabs((double)m.span / m.periods - period) < 0.5);
        CHECK(fabs(m.scr_hz / hz - 1) < 0.002);
        double v_per_count = 0.2 / 25;
        CHECK(fabs(item(OSCFMT_MAX, &m) - (m.max - pos) * v_per_count) < 1e-6);
        CHECK(fabs(item(OSCFMT_RMS, &m) - rms * v_per_count) < 0.005 * rms * v_per_count);
        if (ch == 1) {  // a sine's 10-90 %: 2 asin(0.8) / 2 pi of its period
            double rt = item(OSCFMT_RTIME, &m) * 1e-12 * 125e6, want = period * asin(0.8) / M_PI;
            printf("CH1 rise time %.1f points (%.1f)\n", rt, want);
            CHECK(m.rt_n > 0 && fabs(rt - want) < 2.5);
        } else {  // a square: 30 % duty, 120 of 400 points high, edges within a point
            double pw = item(OSCFMT_PWIDTH, &m) * 1e-12 * 125e6, duty = item(OSCFMT_DUTY, &m);
            double rt = item(OSCFMT_RTIME, &m) * 1e-12 * 125e6;
            printf("CH2 width %.1f points, duty %.2f %%, rise %.1f points\n", pw, duty, rt);
            CHECK(fabs(pw - 120) < 1.01 && fabs(duty - 30) < 0.3 && rt >= 0.5 && rt <= 1.5);
        }
    }
    // CH1's maximum and minimum each poll, as stock's 62 and 63
    struct scope_info i;
    struct scope_meas m;
    scope_poll();
    scope_info(&i);
    scope_measure(1, &m);
    CHECK(i.max == m.max && i.min == m.min && i.max > 80);
    // The screen points (POINTS): the pairs of the columns' spans
    int8_t scr[SCOPE_SCREEN_POINTS];
    CHECK(scope_read_screen(2, scr, SCOPE_SCREEN_POINTS) == (int)SCOPE_SCREEN_POINTS);
    int hi = -200, lo = 200;
    for (unsigned c = 0; c < 300; c++) {
        hi = scr[2 * c] > hi ? scr[2 * c] : hi;
        lo = scr[2 * c + 1] < lo ? scr[2 * c + 1] : lo;
    }
    int mx, mn;
    double mean, rms;
    expect(1, &w, &mx, &mn, &mean, &rms);
    CHECK(hi == mx && lo == mn);
    scope_set_pos(2, 0);
    // An open input: no points' edges, 0 V about the position, no frequency
    sig[0].on = false;
    scope_set_display(2, false);
    single_forced();
    two_passes();
    scope_measure(1, &m);
    CHECK(m.max - m.min <= 2 && m.periods == 0 && !(item(OSCFMT_FREQ, &m) > 0));
    printf("open input: widths %d %d, rise %d, fall %d events\n", m.pw_n, m.nw_n, m.rt_n, m.ft_n);
    CHECK(m.pw_n == 0 && m.nw_n == 0 && m.rt_n == 0 && m.ft_n == 0);  // nor widths or edge times, as no period
}

// The counters: FREQ_GATE two screens' time within 100-500 ms; a running count exact to the clock, held when stopped
static void counters(void) {
    static const struct {
        unsigned tb;
        uint16_t gate;
    } gates[] = {{9, 100}, {16, 100}, {19, 240}, {20, 480}, {21, 500}};
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    for (unsigned k = 0; k < sizeof gates / sizeof gates[0]; k++) {
        scope_set_timebase(gates[k].tb);
        CHECK(fpga_read(0x96) == gates[k].gate);
    }
    sig[0] = (struct sig){.period = 277, .amp = 100, .on = true};
    sig[1] = (struct sig){.period = 1000, .amp = 60, .duty = 0.5, .on = true};
    scope_set_display(2, true);
    scope_set_timebase(9);
    scope_run(true);
    run_ms(230);  // two 100 ms gates
    for (int ch = 1; ch <= 2; ch++) {
        struct scope_meas m;
        scope_measure(ch, &m);
        double hz, want = 125e6 / (ch == 1 ? 277.0 : 1000.0);
        printf("CH%d counter: %lu edges in %lu clocks\n", ch, (unsigned long)m.gate_cycles,
               (unsigned long)m.gate_ticks);
        CHECK(oscfmt_gate_hz(&m, &hz) && fabs(hz / want - 1) < 1e-6 && fabs(item(OSCFMT_FREQ, &m) / want - 1) < 1e-6);
        CHECK(m.gate_ticks > 12000000U && m.gate_ticks < 12500000U);  // one gate
    }
    scope_run(false);
    sig[0].period = 500;
    run_ms(5);
    struct scope_meas m;
    scope_measure(1, &m);
    CHECK(fabs(m.gate_ticks / (double)m.gate_cycles - 277) < 1e-3);  // the last running count stays
    // A slower sine at 50 us/div (DIV 10): its period from the points, at their rate
    scope_set_timebase(12);
    sig[0] = (struct sig){.period = 5000, .amp = 100, .on = true};
    single();
    two_passes();
    scope_measure(1, &m);
    double per = 5000 * m.rate_hz / 125e6;  // the period in points
    printf("50 us/div: %d periods in %d points at %.0f S/s (%.1f a period)\n", m.periods, m.span, m.rate_hz, per);
    CHECK(m.rate_hz < 125e6 / 4 && m.periods >= 10 && fabs((double)m.span / m.periods - per) < 0.5);
    scope_set_display(2, false);
}

// Auto Setup on the model, the test's clock jumping over its settling waits (the model runs a round's records)
static bool autoset_run(char *toast, size_t n, unsigned *rounds) {
    uint32_t now = 100000;
    unsigned att = n_att;
    autoset_start(now);
    *rounds = 0;
    while (autoset_active() && *rounds < 20) {
        if (n_att != att) run_ms(250);  // the lines' rest and their settling before the next capture
        att = n_att;
        run_ms(150);  // past Auto's own trigger (100 ms at least) on an open input
        now += 4500;  // a round's longest wait: 2.5 s, a search step's 1.5 s, the relays'
        if (autoset_poll(now, toast, n)) return true;
        (*rounds)++;
    }
    return false;
}

// An open input from a falling pulse trigger: no signal, the kind and edge given back (and on a cancel). A sine from a
// 1 ms timeout: Edge, rising, kept, and the scope triggers (review of 3b7d0776: Auto's own trigger drew)
static void auto_setup(void) {
    char toast[48];
    unsigned rounds;
    struct scope_trigger t;
    // An open input from 1 V/div: down to 50 and 10 mV and back, each attenuator across twice at most; from a negative
    // pulse trigger, which it measures with Edge rising and gives back without a signal (as OpenOSC's)
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE));
    scope_set_edge(true);
    sig[0].on = sig[1].on = false;
    scope_set_display(2, true);
    scope_set_range_ch(1, 6);
    scope_set_range_ch(2, 6);
    scope_set_timebase(16);
    run_ms(300);
    struct gw_pins p0, p;
    gw_get_pins(&p0);
    n_att = 0;
    CHECK(autoset_run(toast, sizeof toast, &rounds));
    run_ms(300);
    gw_get_pins(&p);
    struct scope_info i;
    scope_info(&i);
    printf("open input: \"%s\" after %u rounds, FE_ATT writes %u, lines %u -> %u\n", toast, rounds, n_att, p0.fe_att,
           p.fe_att);
    CHECK(strcmp(toast, "Auto Setup: no signal") == 0 && n_att <= 4 && p.fe_att == p0.fe_att && p0.fe_att == 3);
    CHECK(sc.ch1.range == 6 && sc.ch2.range == 6 && i.timebase == 16);
    scope_trigger(&t);
    CHECK(t.kind == SCOPE_TK_PULSE && t.falling);
    autoset_start(100000);  // Edge, rising while it runs; a cancel gives the kind back
    scope_trigger(&t);
    CHECK(t.kind == SCOPE_TK_EDGE && !t.falling);
    autoset_cancel();
    scope_trigger(&t);
    CHECK(t.kind == SCOPE_TK_PULSE && t.falling);

    // A 200 kHz sine of 1.6 Vpp on CH1: 500 mV/div, 1 us/div, the trigger on it. From a 1 ms timeout, which the sine
    // never fires: it ends on Edge, rising, triggered (review of 3b7d0776: the kind stayed, Auto's own trigger drew it)
    CHECK(scope_set_trig_kind(SCOPE_TK_TIMEOUT) && scope_set_trig_time(false, 1000000));
    sig[0] = (struct sig){.period = 625, .amp = 0.8, .on = true, .volts = true};
    scope_set_display(2, false);
    CHECK(autoset_run(toast, sizeof toast, &rounds));
    run_ms(300);
    scope_info(&i);
    scope_trigger(&t);
    printf("sine: \"%s\" after %u rounds, CH1 range %d, timebase %u, kind %d, state %d\n", toast, rounds,
           sc.ch1.range, i.timebase, (int)t.kind, (int)i.state);
    CHECK(strncmp(toast, "Auto CH1", 8) == 0 && strstr(toast, "200kHz") && sc.ch1.range == 5 && i.timebase == 7);
    CHECK(t.source == 1 && t.kind == SCOPE_TK_EDGE && !t.falling && i.state == SCOPE_TRIG);
    CHECK(scope_set_trig_time(false, SCOPE_TRIG_LOW_NS));
    sig[0].volts = false;
    scope_set_range_ch(1, 4);
    run_ms(300);
}

// 64K: one channel at 10 us/div (a value every 2 clocks), read in pieces against the stream; panned past 8000 values
static void deep(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .phase = 0.3, .on = true};
    scope_set_display(2, false);
    scope_set_timebase(10);
    CHECK(scope_can_depth() && scope_depth_max() == 65536);
    CHECK(scope_set_depth(65536) && scope_depth() == 65536 && !scope_set_depth(5000));
    single();
    struct scope_window w;
    scope_window(&w);
    CHECK(w.len == 65536 && w.pre + w.post == 65536);
    read_all(1, w.len);
    unsigned bad = match(0, w.len, 2, 1);
    printf("64K record: %u of %lu values differ from the stream, trigger at %.1f\n", bad, (unsigned long)w.len, w.trig);
    CHECK(bad == 0 && fabs(w.trig - 32768) < 4);
    CHECK(scope_set_hoff(1000) && scope_hoff() == 1000);  // 25 values a column: 25,000 from the centre
    int8_t a[64];
    CHECK(deep_read_at(1, a, 40000, 64) == 64 && memcmp(a, rec[0] + 40000, 64) == 0);
    uint32_t shown = deep_shown_first(DEEP_LEN);  // Span Record's 8000: about the screen's centre, 57,768 values in
    printf("the 8000 shown of the panned 64K record from %lu\n", (unsigned long)shown);
    CHECK(shown > 57768 - 4000 - 50 && shown < 57768 - 4000 + 50);
    scope_set_hoff(0);
    // two channels hold 32768 a channel
    scope_set_display(2, true);
    single();
    scope_window(&w);
    CHECK(w.len == 32768 && scope_hw->depth() == 32768 && scope_depth() == 65536);
    scope_set_display(2, false);
    CHECK(scope_set_depth(8000));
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

static bool stopping(void) {  // after a poll: the state shown
    struct scope_info i;
    scope_poll();
    scope_info(&i);
    return i.running && i.stopping && i.state == SCOPE_READY;
}

// A capture of more than half the ring writes over the shown record (acquire.v): 64K at 100 us/div (DIV 25, 13 ms a
// record), two channels' 32K. 3 ms into the next capture a pause is refused (a lease waits first: test_gw_scpi), and a
// Stop returns at once and waits (state READY) for the capture, whose record, equal to the stream, is then shown. In
// Normal with nothing to trigger on the Stop waits until a second Stop drops the capture: no record. Triggered late
// (30 ms, past the capture's own time), a Stop 0.5 ms after the trigger ends with that record (review of 5bedc87a).
static void mid_capture(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .phase = 0.3, .on = true};
    sig[1] = (struct sig){.period = 191, .amp = 60, .on = true};
    scope_set_display(2, false);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_set_timebase(13);
    CHECK(scope_set_depth(65536));
    scope_run(true);
    run_ms(40);
    into_next_capture(3000);
    uint32_t busy = scope_busy_ms();
    CHECK(busy > 105 && busy < 130 && !deep_hold() && !scope_paused() && !scope_has_record());  // Auto's 100 ms too
    uint64_t t0 = gw_time_ns();
    scope_run(false);
    uint64_t took = gw_time_ns() - t0;
    CHECK(took < 100000U && stopping() && !scope_pause(true));  // the call: a few bus accesses, no wait
    poll_until(stopped, 30);
    struct scope_window w;
    scope_window(&w);
    read_all(1, w.len);
    unsigned bad = match(0, w.len, 25, 1);
    printf("64K, stopped 3 ms into a capture (%.1f us in the call): %u of %lu values differ\n", (double)took / 1e3,
           bad, (unsigned long)w.len);
    CHECK(stopped() && w.len == 65536 && bad == 0);
    // two channels: 32768 words, also past half the ring
    scope_set_display(2, true);
    scope_run(true);
    run_ms(20);
    into_next_capture(3000);
    scope_run(false);
    CHECK(stopping());
    poll_until(stopped, 30);
    scope_window(&w);
    read_all(1, w.len);
    read_all(2, w.len);
    unsigned bad1 = match(0, w.len, 25, 1), bad2 = match(1, w.len, 25, 1);
    printf("32K two channels, stopped 3 ms into a capture: %u and %u values differ\n", bad1, bad2);
    CHECK(stopped() && w.len == 32768 && bad1 == 0 && bad2 == 0);
    // Normal, the signal gone mid-capture: the Stop waits for a trigger (still at 30 ms), a second drops the capture
    scope_set_display(2, false);
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    scope_run(true);
    run_ms(20);
    into_next_capture(3000);
    sig[0].on = false;
    scope_run(false);
    run_ms(30);
    CHECK(stopping() && scope_busy_ms() == UINT32_MAX);
    t0 = gw_time_ns();
    scope_run(false);
    took = gw_time_ns() - t0;
    scope_poll();
    int8_t a[64];
    printf("Normal, no trigger: a second Stop after 30 ms, %.1f us in the call\n", (double)took / 1e3);
    CHECK(took < 100000U && stopped() && !scope_has_record() && deep_read_at(1, a, 0, 64) == -1);
    // armed past its time, then triggered at 30 ms: a Stop 0.5 ms later waits the post-trigger time for the record
    scope_run(true);
    run_ms(30);
    CHECK(scope_busy_ms() == UINT32_MAX && !scope_has_record());
    sig[0].on = true;
    gw_run_us(500);
    uint32_t post = scope_busy_ms();
    scope_run(false);
    CHECK(stopping());
    poll_until(stopped, 30);
    scope_window(&w);
    read_all(1, w.len);
    int after = 0, before = 0;
    for (uint32_t k = 0; k < 4000; k++) {
        after = abs(rec[0][32768 + 200 + k]) > after ? abs(rec[0][32768 + 200 + k]) : after;
        before = abs(rec[0][32768 - 200 - k]) > before ? abs(rec[0][32768 - 200 - k]) : before;
    }
    printf("Normal, triggered 30 ms in, a Stop 0.5 ms later (%lu ms left): %s, trigger at %.1f, peaks %d before, %d "
           "after\n", (unsigned long)post, stopped() && scope_has_record() ? "its record" : "no record", w.trig, before,
           after);
    CHECK(post > 5 && post < 15 && stopped() && scope_has_record() && w.len == 65536);
    CHECK(fabs(w.trig - 32768) < 30 && before <= 3 && after > 50);
    // the Mode key's Stop and a new acquisition mode never wait for the capture under way
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    run_ms(20);
    into_next_capture(3000);
    t0 = gw_time_ns();
    scope_set_acq(SCOPE_ACQ_PEAK);
    CHECK(gw_time_ns() - t0 < 200000U);
    scope_set_acq(SCOPE_ACQ_SAMPLE);
    run_ms(20);
    into_next_capture(3000);
    t0 = gw_time_ns();
    scope_stop_now();
    CHECK(gw_time_ns() - t0 < 100000U && !scope_has_record());
    CHECK(scope_set_depth(8000));
    scope_set_timebase(9);
    scope_run(true);
}

// Polled for ms, a record read (the decoder's tick) every `every` ms; true if a record was complete at some poll
static bool reads_while(uint32_t ms, uint32_t every, unsigned *refused) {
    uint64_t end = gw_time_ns() + (uint64_t)ms * 1000000U, next = 0;
    bool seen = false;
    int8_t a[64];
    while (gw_time_ns() < end) {
        if (gw_time_ns() >= next) {
            *refused += deep_read_at(1, a, 0, sizeof a) == -1;
            next = gw_time_ns() + (uint64_t)every * 1000000U;
        }
        scope_poll();
        seen = seen || scope_has_record();
        gw_run_us(50);
    }
    return seen;
}

// Review of 316c12f7: a read refused while a capture over the shown record ran restarted that capture, so with the
// decoder's reads more often than a capture lasts none completed and a waiting Stop never ended. 64K at 100 us/div
// (13 ms a capture), a read every 5 ms: refused, the capture completes; a Stop waiting meanwhile ends with its record.
// test_scope_hw does the same at 10 ms/div on a fake ACQ_STATUS (500 ms between reads, as the decoder's tick).
static void reads_mid_capture(void) {
    sig[0] = (struct sig){.period = 277, .amp = 100, .phase = 0.3, .on = true};
    scope_set_display(2, false);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    scope_set_timebase(13);
    CHECK(scope_set_depth(65536));
    scope_run(true);
    run_ms(40);
    into_next_capture(1000);
    unsigned refused = 0;
    CHECK(scope_busy_ms() > 0 && !scope_has_record());
    bool done = reads_while(40, 5, &refused);
    printf("64K at 100 us/div, a read every 5 ms: %u refused, a record %s\n", refused, done ? "completed" : "never");
    CHECK(done && refused >= 1);
    into_next_capture(1000);
    scope_run(false);
    CHECK(stopping());
    refused = 0;
    reads_while(40, 5, &refused);
    struct scope_window w;
    scope_window(&w);
    CHECK(stopped() && scope_has_record() && w.len == 65536 && refused >= 1);
    // Auto Setup over a waiting Stop gives back a stopped scope, at once: no capture awaited at its end
    // (provisional, 2026-12-19: chosen for the owner, to confirm)
    scope_run(true);
    run_ms(20);
    into_next_capture(1000);
    scope_run(false);
    CHECK(stopping());
    autoset_start(100000);
    autoset_cancel();
    scope_poll();
    CHECK(stopped());
    CHECK(scope_set_depth(8000));
    scope_set_timebase(9);
    scope_run(true);
}

// Roll with a 64K record (a short divider written behind the backend to fill the ring quickly, as test_gw_display):
// each piece read is its own part of the ring, oldest to newest, and together they are the sine without a step
static void roll_long(void) {
    sig[0] = (struct sig){.period = 4100, .amp = 100, .on = true};  // 1025 values a period: 8000 is no whole number
    scope_set_display(2, false);
    CHECK(scope_set_depth(65536));
    scope_set_timebase(22);  // 100 ms/div: rolling
    scope_poll();
    CHECK(fpga_read(0x11) & 0x40);
    fpga_write(0x12, 4);  // DIV 4: the ring's 32,768 words in 2 ms
    fpga_write(0x13, 0);
    fpga_write(0x10, 1);
    uint32_t c = 0;
    while (c < 32768 + 3000) {
        scope_poll();
        c = fpga_read(0x1E) | (uint32_t)fpga_read(0x1F) << 16;
    }
    scope_run(false);
    struct scope_window w;
    scope_window(&w);
    CHECK(w.len == 65536 && w.roll);
    read_all(1, w.len);
    unsigned jumps = 0;
    for (unsigned k = 1; k < w.len; k++) jumps += abs(rec[0][k] - rec[0][k - 1]) > 2;  // 0.61 counts a value at most
    int8_t last[DEEP_LEN];
    CHECK(deep_read(1, last, DEEP_LEN) == (int)DEEP_LEN);
    bool first_differs = memcmp(rec[0], rec[0] + 8000, 8000) != 0;
    printf("64K roll: %u steps over the record; pieces 0 and 8000 %s\n", jumps, first_differs ? "differ" : "equal");
    CHECK(jumps == 0 && first_differs && memcmp(rec[0], last, DEEP_LEN) == 0);  // deep_read: the oldest 8000
    CHECK(scope_set_depth(8000));
    scope_set_timebase(9);
    scope_run(true);
}

// High resolution: one channel's sums of DIV samples a value; two channels' of 2 x DIV, A's word then B's, at half the
// rate; measurements in counts as the record's
static void hires(void) {
    CHECK(scope_can_hires() && scope_set_acq(SCOPE_ACQ_HRES) && scope_acq() == SCOPE_ACQ_HRES && !scope_peak());
    sig[0] = (struct sig){.period = 277, .amp = 100, .phase = 0.3, .on = true};
    sig[1] = (struct sig){.period = 191, .amp = 60, .on = true};
    scope_set_display(2, false);
    scope_set_timebase(10);  // DIV 2
    single();
    CHECK((fpga_read(0x11) & 0x20) && fpga_read(0x18) == 0);
    struct scope_window w;
    scope_window(&w);
    read_all(1, w.len);
    unsigned bad = match(0, w.len, 2, 2);
    printf("high resolution, one channel: %u of %lu values differ\n", bad, (unsigned long)w.len);
    CHECK(w.len == 8000 && w.rate_hz == 62.5e6 && bad == 0);
    two_passes();
    struct scope_meas m;
    scope_measure(1, &m);
    int mx, mn;
    double mean, rms;
    expect(0, &w, &mx, &mn, &mean, &rms);
    CHECK(abs(m.max - mx) <= 1 && abs(m.min - mn) <= 1 && fabs(m.avg_sum / 600.0 - mean) < 0.05);
    scope_set_display(2, true);
    single();
    scope_window(&w);
    read_all(1, w.len);
    read_all(2, w.len);
    unsigned bad1 = match(0, w.len, 4, 4), bad2 = match(1, w.len, 4, 4);
    printf("high resolution, two channels: %u and %u of %lu values differ\n", bad1, bad2, (unsigned long)w.len);
    CHECK(w.rate_hz == 31.25e6 && bad1 == 0 && bad2 == 0);
    // at 1 ms/div two channels' sums of 2 x DIV samples are shifted to fit; a value still in counts
    scope_set_timebase(16);
    sig[0].period = 200000;
    single();
    uint32_t div = fpga_read(0x12) | (uint32_t)fpga_read(0x13) << 16, shift = 0;
    while (2 * div > 256U << shift) shift++;
    two_passes();
    scope_window(&w);
    read_all(1, w.len);
    expect(0, &w, &mx, &mn, &mean, &rms);
    scope_measure(1, &m);
    printf("1 ms/div: DIV %lu, shift %u; max %d (%d)\n", (unsigned long)div, fpga_read(0x18), m.max, mx);
    CHECK(shift > 0 && fpga_read(0x18) == shift && abs(m.max - mx) <= 1 && mx > 90);
    scope_set_acq(SCOPE_ACQ_PEAK);  // peak and high resolution are one setting: never both
    single();
    CHECK(scope_peak() && scope_acq() == SCOPE_ACQ_PEAK && (fpga_read(0x11) & 0x24) == 0x04);
    scope_set_acq(SCOPE_ACQ_SAMPLE);
    scope_set_display(2, false);
}

int main(void) {
    boot();
    readings();
    counters();
    auto_setup();
    deep();
    mid_capture();
    reads_mid_capture();
    roll_long();
    hires();
    CHECK(gw_bus_errors() == 0);
    printf("%llu clocks (%.2f ms model time)\n", (unsigned long long)gw_clocks(), (double)gw_time_ns() / 1e6);
    gw_close();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
