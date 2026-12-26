// Which frequency oscfmt.c shows: the gate counter (gateware/rtl/freq.v, copied here) and the view's measurements
// (meas_chan.v's edges and widths) taken of the same signals, at many timebases and phases, against the truth and against
// the reading without the judgement (gate_len 0, as before 2026-12-26). docs/internals.md "Frequency reading"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "oscfmt.h"
#include "test_rand.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) failures++, printf("%s:%d: %s\n", __FILE__, __LINE__, #c); } while (0)

static double rnd(void) { return (test_rand() % 1000003U) / 1000003.0; }

// ---- signals, in counts over seconds ----

enum kind { SINE, PULSE, BURST, AM, NOISY, HUM, RUNTS, FM, CHANGE };
struct signal {
    const char *name;
    enum kind kind;
    double f, amp, x, y;  // x, y: duty; bursts' interval and cycles; depth and rate of AM and FM; noise or hum in counts
    int level;            // the counter's
    double truth[2];
    double spike;         // wrong samples a second, seen by the counter alone
};
static double phase, change_at, burst_duty;  // burst_duty: bursts of pulses with it, 0 of sines
static double hash(double t) {  // noise that depends on the time alone
    uint64_t k = (uint64_t)(int64_t)llround((t + 1000) * 1e10) * 0x9E3779B97F4A7C15ULL;
    k ^= k >> 29, k *= 0xBF58476D1CE4E5B9ULL, k ^= k >> 32;
    return (double)(k % 2000001U) / 1000000.0 - 1;
}
static double sig(const struct signal *g, double t) {
    double p = t * g->f + phase, w = 2 * M_PI * p, u = p - floor(p);
    switch (g->kind) {
    case SINE: return g->amp * sin(w);
    case PULSE: return u < g->x ? g->amp : -g->amp;
    case BURST: {
        double in = fmod(t + phase * g->x + 100 * g->x, g->x);
        if (burst_duty > 0) return in * g->f < g->y && in * g->f - floor(in * g->f) < burst_duty ? g->amp : -g->amp;
        return in * g->f < g->y ? g->amp * sin(2 * M_PI * in * g->f) : 0;
    }
    case AM: return g->amp * (1 + g->x * sin(2 * M_PI * g->y * t)) / (1 + g->x) * sin(w);
    case NOISY: return g->amp * sin(w) + g->x * hash(t);
    case HUM: return g->amp * sin(w) + g->x * sin(2 * M_PI * g->y * t);
    case RUNTS: return u < 0.5 ? ((long)floor(p) % 4 ? 0.3 : 1.0) * g->amp : -g->amp;
    case FM: return g->amp * sin(w + g->x * g->f / g->y * sin(2 * M_PI * g->y * t));
    case CHANGE: return g->amp * sin(t < change_at ? w : 2 * M_PI * (p + (t - change_at) * (g->x - g->f)));
    }
    return 0;
}
static int8_t adc(double v) { return (int8_t)lrint(v > 127 ? 127 : v < -128 ? -128 : v); }

// ---- the counter ----

struct counter {
    enum { UNK, LOW, HIGH } cs;
    bool seen;
    uint32_t cnt, first, last;
};
static void count(struct counter *c, int s, int level, uint32_t at) {  // freq.v: TRG_HYST's 12 counts
    if (c->cs != LOW) {
        if (s <= level - 12) c->cs = LOW;
        else if (c->cs == UNK && s >= level) c->cs = HIGH;
    } else if (s >= level) {
        c->cs = HIGH;
        if (c->seen) c->cnt++;
        else c->first = at;
        c->seen = true, c->last = at;
    }
}

// ---- the view: 300 columns of a record, as meas_chan.v and scope_hw_fh.c's fh_measure take it ----

static void view(struct scope_meas *m, const int8_t *v, unsigned n, double rate) {
    int mx = -128, mn = 127;
    for (unsigned i = 0; i < n; i++) mx = v[i] > mx ? v[i] : mx, mn = v[i] < mn ? v[i] : mn;
    double mid = floor((mx + mn) / 2.0), hy = (mx - mn) / 8.0 > 1 ? (mx - mn) / 8.0 : 1;
    int cs = UNK;
    long rises = 0, r0 = 0, r1 = -1, f1 = -1, pw = 0, pn = 0, nw = 0, nn = 0;
    for (long i = 0; i < (long)n; i++) {
        if (cs == HIGH && v[i] <= mid - hy) {
            if (r1 >= 0) pw += i - r1, pn++;
            cs = LOW, f1 = i;
        } else if (cs == LOW && v[i] >= mid + hy) {
            if (f1 >= 0) nw += i - f1, nn++;
            if (!rises++) r0 = i;
            cs = HIGH, r1 = i;
        } else if (cs == UNK) {
            cs = v[i] <= mid - hy ? LOW : v[i] >= mid + hy ? HIGH : UNK;
        }
    }
    m->max = (int16_t)mx, m->min = (int16_t)mn, m->swing = (uint16_t)(mx - mn);
    m->points = n, m->rate_hz = rate;
    if (mx - mn < 8) return;
    if (rises >= 2 && r1 - r0 >= 2 * (rises - 1)) {
        m->periods = (int16_t)(rises - 1), m->span = (int16_t)(r1 - r0);
        m->ctr_reads = m->ctr_group = 1;
        double cols = (double)m->span / m->periods * 300 / n;
        if (m->periods >= 2 && cols >= 4.5 && cols <= 150) m->scr_hz = rate * m->periods / m->span;
    }
    while (pn > 40 || pw > 32767) pw = pw / pn * (pn - 1), pn--;  // width_pair: the mean stays
    while (nn > 40 || nw > 32767) nw = nw / nn * (nn - 1), nn--;
    m->pw_sum = (int16_t)pw, m->pw_n = (int16_t)pn, m->nw_sum = (int16_t)nw, m->nw_n = (int16_t)nn;
}

static double reading(const struct scope_meas *m) {
    double v;
    char flag;
    return oscfmt_measure_value(OSCFMT_FREQ, m, &v, &flag) ? v : 0;
}
static bool right(double hz, const double *truth) {
    return (truth[0] > 0 && fabs(hz / truth[0] - 1) < 0.05) || (truth[1] > 0 && fabs(hz / truth[1] - 1) < 0.05);
}

// ---- slow signals: the counter at 100 kS/s for 125 MS/s, so a microsecond's edges are left out ----

#define RATE 100000U
#define TICKS 1250U
#define POINTS 8000U
struct tally { unsigned gates, was_right, was_wrong, right, wrong, marked, none, worse, late; };

static void slow(const struct signal *g, double div_s, unsigned gates, struct tally *t) {
    double view_s = 12 * div_s, gate_s = 24 * div_s < 0.1 ? 0.1 : 24 * div_s > 0.5 ? 0.5 : 24 * div_s;
    uint32_t len = (uint32_t)lrint(gate_s * RATE), bcyc = 0, btick = 0;
    static int8_t rec[POINTS];
    struct counter c = {0};
    phase = rnd(), change_at = gate_s * (gates / 2 + rnd());
    double start = g->kind == CHANGE ? 0 : 5 * rnd();
    for (unsigned k = 0; k < gates; k++) {
        c.cnt = 0, c.seen = false;
        for (uint32_t i = 0; i < len; i++) {
            double at = start + (double)(k * (uint64_t)len + i) / RATE;
            int s = adc(sig(g, at));
            if (g->spike > 0 && rnd() < g->spike / RATE) s = s > 0 ? -60 : 60;
            count(&c, s, g->level, i);
        }
        // the newest record: triggered at its middle, or, with no trigger for a view's time, wherever it was
        double now = start + (k + 1) * gate_s, from = now - view_s * (1 + 0.3 * rnd());
        double step = view_s / 2000, half = now - view_s / 2;
        struct counter e = {0};
        for (double q = half - 2 * view_s; q < half; q += step) {
            uint32_t was = e.last;
            count(&e, adc(sig(g, q)), g->level, (uint32_t)lrint((q - half + 2 * view_s) / step) + 1);
            if (e.last != was) from = q - view_s / 2;
        }
        for (unsigned i = 0; i < POINTS; i++) rec[i] = adc(sig(g, from + view_s * i / POINTS));
        struct scope_meas m = {.on = true, .mv = 1000, .gate_cycles = c.cnt, .gate_ticks = c.cnt ? (c.last - c.first) * TICKS : 0,
                               .before_cycles = bcyc, .before_ticks = btick};
        view(&m, rec, POINTS, POINTS / view_s);
        bcyc = m.gate_cycles, btick = m.gate_ticks;
        double old = reading(&m);  // gate_len 0: not judged
        m.gate_len = len * TICKS;
        double now_hz = reading(&m);
        bool unsure = oscfmt_freq_unsure(&m);
        double truth[2] = {g->truth[0], g->truth[1]};
        bool late = false;
        if (g->kind == CHANGE) {  // either is right in the gate of the change; the one after it may still be doubted
            truth[0] = now - gate_s < change_at ? g->f : g->x;
            truth[1] = now >= change_at ? g->x : g->f;
            late = now >= change_at && now - 2 * gate_s < change_at;
        }
        if (!k && c.cnt < 2) continue;
        t->gates++;
        t->was_right += right(old, truth), t->was_wrong += old > 0 && !right(old, truth);
        if (!(now_hz > 0)) t->none++;
        else if (right(now_hz, truth)) t->right++;
        else if (unsure) t->marked++;
        else t->wrong++;
        bool bad = right(old, truth) && !right(now_hz, truth);
        t->late += bad && late;
        bad = bad && !late;
        t->worse += bad;
        if (bad && t->worse < 3) {
            printf("  %s at %g s/div: %.4g was right, now %.4g; edges %lu over %lu of %lu, view %d in %d, scr %.4g\n", g->name, div_s, old, now_hz,
                   (unsigned long)m.gate_cycles, (unsigned long)m.gate_ticks, (unsigned long)m.gate_len, m.periods, m.span, m.scr_hz);
        }
    }
}

static const double divs[] = {200e-6, 1e-3, 5e-3, 10e-3, 20e-3, 50e-3, 0.1, 0.2, 0.5, 1};
static struct tally all_of(const struct signal *g, unsigned runs) {
    struct tally t = {0};
    for (unsigned d = 0; d < sizeof divs / sizeof divs[0]; d++)
        for (unsigned r = 0; r < runs; r++) slow(g, divs[d], 8, &t);
    printf("%-44s %4u gates: right %4u -> %4u, wrong %4u -> %4u, marked %3u, none %4u, worse %u, late %u\n", g->name, t.gates, t.was_right, t.right,
           t.was_wrong, t.wrong, t.marked, t.none, t.worse, t.late);
    return t;
}

// What was read right is read right still, on every board
static void no_worse(void) {
    static const struct signal g[] = {
        {"sine 2.5 Hz", SINE, 2.5, 100, 0, 0, 0, {2.5}, 0},
        {"sine 3 Hz", SINE, 3, 100, 0, 0, 0, {3}, 0},
        {"sine 5 Hz", SINE, 5, 100, 0, 0, 0, {5}, 0},
        {"sine 7 Hz", SINE, 7, 100, 0, 0, 0, {7}, 0},
        {"sine 12 Hz, level near its top", SINE, 12, 100, 0, 0, 80, {12}, 0},
        {"sine 25 Hz, 20 counts", SINE, 25, 20, 0, 0, 0, {25}, 0},
        {"sine 60 Hz", SINE, 60, 100, 0, 0, 0, {60}, 0},
        {"sine 1 kHz", SINE, 1000, 100, 0, 0, 0, {1000}, 0},
        {"sine 9 kHz", SINE, 9000, 100, 0, 0, 0, {9000}, 0},
        {"pulses 5 Hz, 50 us", PULSE, 5, 60, 0.00025, 0, 0, {5}, 0},
        {"pulses 5 Hz, 1 ms", PULSE, 5, 60, 0.005, 0, 0, {5}, 0},
        {"pulses 6 Hz, 98 %", PULSE, 6, 60, 0.98, 0, 0, {6}, 0},
        {"pulses 30 Hz, 1 %", PULSE, 30, 60, 0.01, 0, 0, {30}, 0},
        {"bursts of 10 at 1 kHz, 600 ms apart", BURST, 1000, 80, 0.6, 10, 20, {1000, 1 / 0.6}, 0},
        {"bursts of 10 at 1 kHz, 80 ms apart", BURST, 1000, 80, 0.08, 10, 20, {1000, 12.5}, 0},
        {"bursts of 4 at 100 Hz, 700 ms apart", BURST, 100, 80, 0.7, 4, 20, {100, 1 / 0.7}, 0},
        {"bursts of 40 at 8 kHz, 900 ms apart", BURST, 8000, 80, 0.9, 40, 20, {8000, 1 / 0.9}, 0},
        {"AM 1 kHz, 90 % at 3 Hz", AM, 1000, 100, 0.9, 3, 0, {1000}, 0},
        {"AM 1 kHz, 100 % at 7 Hz, level 40", AM, 1000, 100, 1, 7, 40, {1000}, 0},
        {"AM 30 Hz, 80 % at 2 Hz", AM, 30, 100, 0.8, 2, 10, {30}, 0},
        {"FM 20 Hz, 30 % at 1 Hz", FM, 20, 100, 0.3, 1, 0, {20}, 0},
        {"sine 5 Hz, noise below the hysteresis", NOISY, 5, 100, 5, 0, 0, {5}, 0},
        {"sine 200 Hz, noise below the hysteresis", NOISY, 200, 60, 5, 0, 0, {200}, 0},
        {"every 4th pulse tall, level above the others", RUNTS, 10, 60, 0, 0, 40, {2.5, 10}, 0},
        {"every 4th pulse tall, level below them all", RUNTS, 10, 60, 0, 0, 0, {2.5, 10}, 0},
        {"sine 2.5 Hz that becomes 6 Hz", CHANGE, 2.5, 100, 6, 0, 0, {0}, 0},
        {"sine 6 Hz that becomes 2.5 Hz", CHANGE, 6, 100, 2.5, 0, 0, {0}, 0},
    };
    for (unsigned k = 0; k < sizeof g / sizeof g[0]; k++) {
        struct tally t = all_of(&g[k], 4);
        CHECK(t.worse == 0 && t.right + t.late >= t.was_right && t.wrong <= t.was_wrong + t.late);
    }
}

// Bursts of pulses, whose gaps the view may be too coarse for, up and down: what was right may be marked, never another value or none
static void pulse_bursts(void) {
    static const double duty[] = {0.3, 0.5, 0.62, 0.7, 0.8, 0.9};
    static const struct { double f, apart, cycles; } b[] = {{1000, 0.6, 10}, {100, 0.1, 3}, {100, 0.7, 3}, {1000, 0.6, 2}, {1000, 0.09, 4}, {300, 0.25, 6}, {2500, 0.4, 25},
                                                                     {10, 0.7, 4}, {12, 0.6, 5}};
    struct tally sum = {0};
    for (unsigned k = 0; k < sizeof b / sizeof b[0]; k++)
        for (unsigned d = 0; d < 2 * sizeof duty / sizeof duty[0]; d++) {
            char name[120];
            double part = duty[d / 2];
            snprintf(name, sizeof name, "%g pulses of %g Hz, %g %%, %g ms, %s", b[k].cycles, b[k].f, part * 100, b[k].apart * 1e3, d & 1 ? "down" : "up");
            struct signal g = {name, BURST, b[k].f, d & 1 ? -60 : 60, b[k].apart, b[k].cycles, 0, {b[k].f, 1 / b[k].apart}, 0};
            burst_duty = part;
            struct tally t = all_of(&g, 2);
            CHECK(t.worse == 0 && t.wrong <= t.was_wrong);
            sum.gates += t.gates, sum.was_right += t.was_right, sum.right += t.right, sum.worse += t.worse;
        }
    burst_duty = 0;
    printf("bursts of pulses: %u gates, right %u -> %u, worse %u\n", sum.gates, sum.was_right, sum.right, sum.worse);
}

// False edges at a slow signal: wrong samples, noise and hum past the hysteresis (the HDS2202S's tester, 2026-12-26)
static void false_edges(void) {
    static const struct signal g[] = {
        {"sine 2.1 Hz, a wrong sample a second", SINE, 2.1, 100, 0, 0, 0, {2.1}, 1},
        {"sine 2.1 Hz, three a second", SINE, 2.1, 100, 0, 0, 0, {2.1}, 3},
        {"sine 5 Hz, a wrong sample a second", SINE, 5, 100, 0, 0, 0, {5}, 1},
        {"sine 2.1 Hz, noise of 9 counts", NOISY, 2.1, 100, 9, 0, 0, {2.1}, 0},
        {"sine 2.1 Hz, hum of 20 counts", HUM, 2.1, 100, 20, 50, 0, {2.1}, 0},
        {"sine 2.1 Hz, hum of 25 counts", HUM, 2.1, 100, 25, 50, 0, {2.1}, 0},
    };
    unsigned was = 0, is = 0;
    for (unsigned k = 0; k < sizeof g / sizeof g[0]; k++) {
        struct tally t = all_of(&g[k], 6);
        was += t.was_wrong, is += t.wrong;
        CHECK(t.wrong < t.was_wrong && t.right >= t.was_right);
    }
    printf("false edges: %u readings wrong before, %u now\n", was, is);
}

static struct scope_meas gate(uint32_t edges, double hz) {  // a 2 Hz sine at 100 ms/div and a count of freq.v's simulation
    struct scope_meas m = {.on = true, .mv = 1000, .max = 100, .min = -100, .swing = 200, .rate_hz = 8000 / 1.2, .points = 8000,
                           .periods = 2, .span = 6667, .scr_hz = 2.0, .pw_sum = 3333, .pw_n = 2, .nw_sum = 3333, .nw_n = 2,
                           .gate_len = 62500000, .gate_cycles = edges, .gate_ticks = (uint32_t)lrint(edges * 125e6 / hz)};
    return m;
}

// The simulation's own numbers (docs/internals.md), and the tester's: 7.8, 15.5, 27 and 947 Hz
static void simulated(void) {
    static const struct { uint32_t edges; double hz; } k[] = {{1, 26.74}, {1, 687.3}, {1, 7.8}, {1, 27}, {1, 947}, {2, 7.711}, {3, 11.56},
                                                              {4, 15.41}, {4, 15.5}, {4, 18.02}, {1, 63.6}, {9, 1104}, {2, 248.8}, {1, 2.691}};
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        struct scope_meas m = gate(k[i].edges, k[i].hz);
        m.scr_hz = 2.001, m.span = 6663;
        double raw;
        const char *quality;
        unsigned group;
        // Kept, with the ~: a view too coarse for it, and one whose half periods are under one of its periods
        bool kept = 12 * k[i].hz > m.rate_hz || k[i].hz < 4;
        CHECK(fabs(reading(&m) / (kept ? k[i].hz : 2.001) - 1) < 0.001 && oscfmt_freq_unsure(&m) == kept && oscfmt_gate_unsure(&m));
        CHECK(oscfmt_counter(&m, &raw, &quality, &group) && fabs(raw / k[i].hz - 1) < 1e-3 && !strcmp(quality, "UNCERTAIN"));
        m.periods = m.span = 0, m.scr_hz = 0, m.points = 8000, m.rate_hz = 8000 / 0.6;  // 50 ms/div: not two rises in view
        if (k[i].hz > 8.1) CHECK(reading(&m) == 0);
        m.rate_hz = 8000 / 12e-3;  // 1 ms/div: a flat stretch or part of a period says nothing against up to 250 Hz
        if (k[i].hz < 240 && k[i].hz > 7.8 && k[i].edges < 4) CHECK(fabs(reading(&m) / k[i].hz - 1) < 1e-3 && oscfmt_freq_unsure(&m));
        m.gate_len = 0;  // stock's gateware: as ever
        CHECK(fabs(reading(&m) / k[i].hz - 1) < 1e-3 && !oscfmt_freq_unsure(&m));
    }
    // Hum that keeps its place reads the same gate after gate: taken for a steady signal where its edges fill the gate
    struct scope_meas m = gate(2, 7.711);
    m.before_cycles = m.gate_cycles, m.before_ticks = m.gate_ticks;
    printf("7.711 Hz twice in a row: %.4g\n", reading(&m));
    CHECK(fabs(reading(&m) - 7.711) < 0.01);
}

// ---- the HDS2202S's folding: the counter at 125 MS/s, records up to 1 GSa/s ----

static double fold_case(double f, double amp, double rate, double div_s, double *raw, const char **quality, bool *unsure) {
    enum { LEN = 60000 };
    static int8_t rec[33000];
    struct counter c = {0};
    unsigned group;
    double p = rnd(), noise = 2;
    for (uint32_t i = 0; i < LEN; i++) count(&c, adc(amp * sin(2 * M_PI * (f * i / 125e6 + p)) + noise * (2 * rnd() - 1)), 0, i);
    unsigned n = (unsigned)lrint(12 * div_s * rate);
    for (unsigned i = 0; i < n; i++) rec[i] = adc(amp * sin(2 * M_PI * (f * i / rate + p)) + noise * (2 * rnd() - 1));
    struct scope_meas m = {.on = true, .mv = 1000, .gate_cycles = c.cnt, .gate_ticks = c.last - c.first, .gate_len = LEN, .fold_hz = 62.5e6f};
    view(&m, rec, n, rate);
    *raw = 0;
    *quality = "none";
    oscfmt_counter(&m, raw, quality, &group);
    *unsure = oscfmt_freq_unsure(&m);
    double hz = reading(&m), raw0 = 0;
    const char *q0 = "none";
    m.gate_len = 0;  // not known for a while after two changes of the timebase: the fold needs none
    oscfmt_counter(&m, &raw0, &q0, &group);
    if (f > 65e6 && div_s >= 5e-9) CHECK(reading(&m) == hz && oscfmt_freq_unsure(&m) == *unsure && raw0 == *raw && !strcmp(q0, *quality));
    return hz;
}

static void folds(void) {
    static const double f[] = {5e6, 20.3e6, 25e6, 40e6, 50e6, 60e6, 70e6, 85e6, 100e6, 117e6, 124e6, 130e6, 150e6, 166e6, 180e6, 187e6, 200e6};
    static const struct { double div_s, rate; } fast[] = {{1e-9, 1e9}, {2e-9, 1e9}, {5e-9, 1e9}, {10e-9, 1e9}, {100e-9, 1e9}, {1e-6, 1e9}, {2e-6, 500e6}};
    unsigned was = 0, none = 0, marked = 0, n = 0;
    double raw;
    const char *q;
    bool u;
    for (unsigned a = 0; a < 2; a++)
        for (unsigned k = 0; k < sizeof f / sizeof f[0]; k++)
            for (unsigned d = 0; d < sizeof fast / sizeof fast[0]; d++)
                for (unsigned r = 0; r < 10; r++) {
                    double hz = fold_case(f[k], a ? 30 : 100, fast[d].rate, fast[d].div_s, &raw, &q, &u);
                    n++, was += fabs(raw / f[k] - 1) > 0.05, none += hz == 0, marked += u;
                    bool short_view = 12 * fast[d].div_s < 3 / 62.5e6;  // under three periods of the lowest that folds
                    // just below where it folds the counter loses edges: seen only where the view is precise enough
                    bool ok = hz == 0 || u || fabs(hz / f[k] - 1) < (f[k] > 45e6 && f[k] < 62.5e6 ? 0.1 : 0.05);
                    if (!ok && !(short_view && strcmp(q, "CLEAN"))) {
                        printf("  %g MHz, %g counts at %g ns/div: %.5g, counter %.5g %s\n", f[k] / 1e6, a ? 30.0 : 100.0, fast[d].div_s * 1e9, hz, raw, q);
                        CHECK(!"right, marked or none");
                    }
                    if (f[k] > 65e6 && !short_view) CHECK(!strcmp(q, "UNCERTAIN"));
                    if (f[k] <= 40e6) CHECK(fabs(hz / f[k] - 1) < 1e-3 && !strcmp(q, short_view ? "UNVERIFIED" : "CLEAN"));
                }
    printf("folding: of %u readings the counter's were wrong in %u, now %u give none and %u are marked\n", n, was, none, marked);
    double hz = fold_case(100e6, 100, 1e9, 10e-9, &raw, &q, &u);
    printf("100 MHz at 10 ns/div: counter %.5g %s, shown %.6g\n", raw, q, hz);
    CHECK(fabs(raw / 25e6 - 1) < 1e-3 && !strcmp(q, "UNCERTAIN") && fabs(hz / 100e6 - 1) < 1e-4);
    hz = fold_case(150e6, 100, 1e9, 10e-9, &raw, &q, &u);
    CHECK(fabs(raw / 25e6 - 1) < 1e-3 && fabs(hz / 150e6 - 1) < 1e-4);
    // 250 MSa/s: 100 and 150 MHz look alike there, so neither is named; 25 MHz can be neither
    for (int k = 0; k < 40; k++) {  // or marked, at a phase where the view loses edges too
        CHECK((fold_case(k & 1 ? 100e6 : 150e6, 100, 250e6, 5e-6, &raw, &q, &u) == 0 || u) && !strcmp(q, "UNCERTAIN"));
    }
    CHECK(fabs(fold_case(25e6, 100, 250e6, 5e-6, &raw, &q, &u) / 25e6 - 1) < 1e-3 && !strcmp(q, "CLEAN"));
    // 125 MSa/s and slower: the record folds as the counter does. The limit: 25 MHz is shown, and only the quality tells
    CHECK(fabs(fold_case(100e6, 100, 125e6, 10e-6, &raw, &q, &u) / 25e6 - 1) < 1e-3 && !strcmp(q, "UNVERIFIED"));
    // Noise in a view of a slow signal isn't taken for a fast one, whatever the counter says
    for (int k = 0; k < 200; k++) {
        static int8_t rec[1200];
        struct scope_meas m = {.on = true, .gate_cycles = 100, .gate_ticks = 12500000, .gate_len = 12600000, .fold_hz = 62.5e6f};
        double low = 0;
        for (int i = 0; i < 1200; i++) low += (24 * (2 * rnd() - 1) - low) * 0.7, rec[i] = adc(low);
        view(&m, rec, 1200, 1e9);
        CHECK(fabs(reading(&m) - 1000) < 1);
    }
}

// Steady signals over whole gates: the ends simulated, the periods between them counted. Never doubted
static void steady(void) {
    static const uint32_t len[] = {12500000, 36000000, 62500000};
    unsigned doubted = 0, n = 0;
    for (double f = 1e6; f < 46e6; f *= 1.013)
        for (unsigned l = 0; l < 3; l++)
            for (unsigned r = 0; r < 20; r++) {
                enum { END = 400 };
                struct counter a = {0}, b = {0};
                double p = rnd(), noise = 3;
                for (int32_t i = -END; i < END; i++) {
                    if (!i) a.seen = false, a.cnt = 0;
                    count(&a, adc(100 * sin(2 * M_PI * (f * i / 125e6 + p)) + noise * (2 * rnd() - 1)), 0, (uint32_t)i);
                }
                for (uint32_t i = len[l] - END; i < len[l]; i++) count(&b, adc(100 * sin(2 * M_PI * fmod(f * i / 125e6 + p, 1)) + noise * (2 * rnd() - 1)), 0, i);
                struct scope_meas m = {.on = true, .gate_len = len[l], .gate_ticks = b.last - a.first};
                m.gate_cycles = (uint32_t)lrint(f * m.gate_ticks / 125e6);
                n++, doubted += oscfmt_freq_unsure(&m);
                CHECK(fabs(reading(&m) / f - 1) < 1e-4);
            }
    printf("steady signals of 1 to 46 MHz: %u of %u gates doubted\n", doubted, n);
    CHECK(!doubted);
}

// Near 62.5 MHz edges get lost, also at a gate's ends: every sample of 10 ms gates
static void steady_near(void) {
    static const double f[] = {25e6, 41.7e6, 50e6, 55e6, 58e6, 60e6};
    static double wave[4096];
    unsigned doubted = 0, n = 0;
    for (unsigned i = 0; i < 4096; i++) wave[i] = sin(2 * M_PI * i / 4096);
    for (unsigned k = 0; k < sizeof f / sizeof f[0]; k++)
        for (unsigned a = 0; a < 2; a++) {
            struct counter c = {0};
            uint32_t at = test_rand(), step = (uint32_t)lrint(f[k] / 125e6 * 4294967296.0), was = 0;
            for (uint32_t i = 0; i < 60 * 1250000U; i++, at += step) {
                if (i - was == 1250000U || !i) {
                    struct scope_meas m = {.on = true, .gate_len = 1250000, .gate_cycles = c.cnt, .gate_ticks = c.last - c.first};
                    if (i) n++, doubted += oscfmt_freq_unsure(&m);
                    was = i, c.cnt = 0, c.seen = false;
                }
                count(&c, (int)lrint((a ? 30 : 100) * wave[at >> 20]), 0, i);
            }
        }
    printf("steady signals of 25 to 60 MHz, edges lost: %u of %u gates doubted\n", doubted, n);
    CHECK(!doubted);
}

int main(void) {
    simulated();
    steady();
    steady_near();
    pulse_bursts();
    no_worse();
    false_edges();
    folds();
    printf("test_freqpick: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
