#include "oscfmt.h"

static char upper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c; }

static bool caseeq(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        if (upper(*a) != upper(*b)) return false;
    }
    return *a == *b;
}

long oscfmt_round(double v) {
    if (!(v > -2e9 && v < 2e9)) return v < 0 ? -2000000000L : 2000000000L;  // NaN too: no step matches it
    return (long)(v < 0 ? v - 0.5 : v + 0.5);
}

bool oscfmt_parse(const char *tok, const char *unit, double *v) {
    double x;
    const char *u;
    if (!scpi_param_number(tok, &x, &u)) return false;
    double scale = 1.0;
    switch (*u) {  // the units here (s, V) are no prefix letters, so a leading letter is unambiguous
    case 'n': case 'N': scale = 1e-9; u++; break;
    case 'u': case 'U': scale = 1e-6; u++; break;
    case 'm': case 'M': scale = caseeq(unit, "Hz") && caseeq(u + 1, "Hz") ? 1e6 : 1e-3; u++; break;  // SCPI: M is milli, but MHZ mega
    case 'k': case 'K': scale = 1e3; u++; break;
    case '\xC2':
        if (u[1] != '\xB5') return false;  // UTF-8 µ
        scale = 1e-6;
        u += 2;
        break;
    default: break;
    }
    if (*u && !caseeq(u, unit)) return false;
    *v = x * scale;
    return true;
}

// Stock formats its screen text (4 significant digits, e.g. "999.4Hz") and converts that back (0802E608)
static double sig4(double v) {
    double a = v < 0 ? -v : v, p = 1.0;  // a scaled by exact powers of ten into [1000, 10000)
    if (a < 1e-20 || a > 1e20) return v;
    bool down = a >= 10000.0;
    while (down ? a / p >= 10000.0 : a * p < 1000.0) p *= 10.0;
    double r = (double)(long long)((down ? a / p : a * p) + 0.5);
    r = down ? r * p : r / p;
    return v < 0 ? -r : r;
}

static double sqrt_d(double x) {  // Newton, so no libm: x >= 0
    if (x <= 0) return 0;
    double r = x > 1 ? x : 1;
    for (int i = 0; i < 60; i++) r = 0.5 * (r + x / r);
    return r;
}

#define SCREEN_LIMIT 100  // likely: +-4 div of counts on screen (stock 0801345C: half of two settings' product)
#define FREQ_MIN 2.0      // stock's lower limit for the period counter (08018458)
#define FREQ_AGREE 0.15   // the counter and the screen's period may differ by this much before the screen wins
// Judging the gate counter (judge below)
#define GATE_ENDS 2.25f   // a steady signal's gate has under two periods outside its first and last edge, and some for jitter
#define GATE_CLOCKS 8      // and the edges' own clocks, and edges lost at up to 61 MHz
#define GATE_FEW 4U       // one false edge among up to so many moves the reading by more than FREQ_AGREE
#define VIEW_POINTS 12.0f  // points a period from which the view shows the counter's signal, down to pulses or gaps of a twelfth
#define VIEW_PERIODS 3.0f  // and the periods of it that must have fitted: two rises then, wherever they lie
#define VIEW_WIDTH 0.6f   // of its period: a steady signal has pulses or gaps of half of it at most, a burst perhaps neither
#define VIEW_SWING 8      // counts, as SF_MIN_SWING; the counter itself needs FOLD_SWING
#define FOLD_SWING 12
#define FOLD_LOSES 0.7f   // of the frequency it folds at: from here on it loses edges, more the smaller the signal,
#define FOLD_LOST 0.25f   // and reads as low as this (freq.v simulated at 25 and 100 counts of amplitude)

static void sci_prefixed(scpi_out_t *out, char prefix, double v) {
    if (prefix) scpi_out_bytes(out, &prefix, 1);
    scpi_out_sci(out, sig4(v), 4);
}

static int clip(int v, char *flag, bool directional) {
    if (v > SCREEN_LIMIT) {
        *flag = '>';
        return SCREEN_LIMIT;
    }
    if (v < -SCREEN_LIMIT) {
        *flag = directional ? '<' : '>';
        return -SCREEN_LIMIT;
    }
    return v;
}

// Sum over n events in samples, n 1-40 (stock's limit), to picoseconds at the running rate
static bool width_ps(int16_t sum, int16_t n, double rate_hz, double *ps) {
    if (n < 1 || n > 40 || sum <= 0 || !rate_hz) return false;
    float samples = (float)sum / (float)n;
    *ps = (double)samples * 1e12 / rate_hz;
    return true;
}

static bool near(float hz, float ref) { return hz >= ref * (1 - (float)FREQ_AGREE) && hz <= ref * (1 + (float)FREQ_AGREE); }

// The gate counter's frequency (reciprocal: whole cycles over 125 MHz ticks), 0 when it has no count
static double gate_hz(const struct scope_meas *m) {
    if (m->gate_cycles < 1 || m->gate_ticks < 1 || m->gate_ticks >= SCOPE_GATE_TIMEOUT) return 0;
    return (double)m->gate_cycles * SCOPE_GATE_CLOCK_HZ / (double)m->gate_ticks;
}

bool oscfmt_gate_hz(const struct scope_meas *m, double *hz) {
    *hz = gate_hz(m);
    return *hz > 0;
}

// The period counter's frequency, from its periods and span at the sample rate (0: none)
static double period_hz(const struct scope_meas *m) {
    if (m->periods < 1 || m->span < 1 || m->rate_hz <= 0) return 0;
    float per = (float)m->span / (float)m->periods;  // samples per period
    return m->rate_hz / (double)per;
}

// No frequency limit (stock: 1.2 times the model's bandwidth): only more periods than half the samples can't be counted
static bool countable(double hz, double rate_hz) { return hz > FREQ_MIN && hz <= rate_hz / 2; }

static bool agrees(double hz, double scr_hz) { return hz >= scr_hz * (1 - FREQ_AGREE) && hz <= scr_hz * (1 + FREQ_AGREE); }

// The frequency without the gate counter, 0 for none. The period counter's periods and span are read at different moments:
// at 200 ns/div and faster they flickered between two values, so the screen's own period decides when the two disagree
static double screen_hz(const struct scope_meas *m) {
    double hz = period_hz(m);
    if (m->scr_hz > 0 && !agrees(hz, m->scr_hz)) hz = m->scr_hz;
    return countable(hz, m->rate_hz) ? hz : 0;
}

// ---- is the gate counter right? (docs/internals.md "Frequency reading") ----

enum gate_verdict { GATE_GOOD, GATE_DOUBT, GATE_WRONG };  // DOUBT: not a steady signal's count, and the view can't tell

// The counter samples at FULL = 2 x fold_hz, so it takes a frequency above half of that for one below: HZ. SCR is what a
// faster record shows. GOOD if it says nothing against HZ; WRONG sets *RIGHT, exact where only one frequency fits, 0 where
// it can't be told
static enum gate_verdict folded(const struct scope_meas *m, float hz, float scr, double *right) {
    float full = 2 * m->fold_hz, part = 1.5f / (float)m->span, off = scr * (0.01f + part), rate = (float)m->rate_hz;
    if (rate < 2 * full || part > 0.2f || m->swing < FOLD_SWING) return GATE_GOOD;
    if (scr <= m->fold_hz && (scr < FOLD_LOSES * m->fold_hz || (hz > scr - off && hz < scr + off))) return GATE_GOOD;
    int k = (int)(scr / full + 0.5f);  // it folds about this many times the rate
    float d = scr - full * (float)k;
    d = d < 0 ? -d : d;
    bool loses = d > FOLD_LOSES * m->fold_hz && hz > FOLD_LOST * m->fold_hz;
    if (!loses && (hz <= off || hz > d + off || hz < d - off)) return GATE_DOUBT;  // or noise in the view of a slow signal
    *right = 0;
    if (rate < 4 * full || rate < 4 * scr) return GATE_WRONG;  // this record folds as well, or with so few points loses edges
    int fits = 0;
    if (!loses) {
        for (int c = 2 * k - 1; c <= 2 * k + 2; c++) {  // full - hz, full + hz, 2 full - hz ... about it
            double at = (double)(full * (float)(c / 2)) + (c & 1 ? 1 : -1) * gate_hz(m);
            if (at > (double)(scr - off) && at < (double)(scr + off)) fits++, *right = at;
        }
    }
    if (fits != 1) *right = part <= 0.03f ? (double)scr : 0;
    return GATE_WRONG;
}

// The view's pulses and its gaps, each on average, at least so many points wide
static bool wider(const struct scope_meas *m, float points) {
    return (float)m->pw_sum >= points * (float)m->pw_n && (float)m->nw_sum >= points * (float)m->nw_n;
}

// The gate counter's reading judged, and the frequency to show for it: 0 none
static enum gate_verdict judge(const struct scope_meas *m, double *right) {
    *right = gate_hz(m);
    float hz = (float)*right, scr = (float)period_hz(m), rate = (float)m->rate_hz;
    if (m->fold_hz > 0 && scr > 0) {
        enum gate_verdict v = folded(m, hz, scr, right);
        if (v != GATE_GOOD) return v;
    }
    if (!m->gate_len) return GATE_GOOD;  // not known (yet), or stock's gateware
    float period = (float)m->gate_ticks / (float)m->gate_cycles;
    bool bunched = (float)(int32_t)(m->gate_len - m->gate_ticks) > GATE_ENDS * period + GATE_CLOCKS;
    bool again = m->before_ticks && near(hz, 125e6f * (float)m->before_cycles / (float)m->before_ticks);
    if (!bunched && (m->gate_cycles > GATE_FEW || again)) return GATE_GOOD;
    if (scr > 0 && near(hz, scr)) return GATE_GOOD;  // a burst that the view shows too
    // The view refutes it: long enough and fine enough for that frequency, and both its pulses and its gaps are on average a
    // whole period of it or wider. In a burst of any duty one of the two is shorter, whatever lies between the bursts
    float width = rate / hz;
    bool fine = m->swing >= VIEW_SWING && m->pw_n + m->nw_n > 0 && rate >= VIEW_POINTS * hz && (float)m->points * hz >= VIEW_PERIODS * rate;
    if (!bunched && (!fine || hz < scr)) return GATE_GOOD;  // fewer edges than the view shows: the level is a high one
    if (!fine || !wider(m, width)) return bunched || wider(m, VIEW_WIDTH * width) ? GATE_DOUBT : GATE_GOOD;
    *right = screen_hz(m);
    return GATE_WRONG;
}

// A record too slow to show a frequency the counter folds, or a view too short for it
static bool fold_unseen(const struct scope_meas *m) {
    return m->fold_hz > 0 && (m->rate_hz < 4 * (double)m->fold_hz || (float)m->points * m->fold_hz < VIEW_PERIODS * (float)m->rate_hz);
}

// The frequency shown: the gate counter's as judged, else the screen's; 0: none
static double shown_hz(const struct scope_meas *m) {
    double hz;
    if (gate_hz(m) <= 0) return screen_hz(m);
    (void)judge(m, &hz);
    return hz;
}

// Uncertain: the counter and the screen's period disagree (the screen's value is shown), or the counter's reads had no
// majority (at most half in the agreeing group) and the screen's period does not back the value up; the gate counter's: judge
bool oscfmt_freq_unsure(const struct scope_meas *m) {
    double hz;
    if (gate_hz(m) > 0) return judge(m, &hz) == GATE_DOUBT;
    hz = period_hz(m);
    if (m->scr_hz > 0 && hz > 0) return !agrees(hz, m->scr_hz);
    return hz > 0 && m->ctr_reads && (unsigned)m->ctr_group * 2U <= m->ctr_reads;
}

bool oscfmt_gate_unsure(const struct scope_meas *m) {
    double hz;
    return gate_hz(m) > 0 && judge(m, &hz) != GATE_GOOD;
}

// The hardware counter alone (MEAS:FCNT?): no screen fallback, so a script sees what the counter says and how sure it is
bool oscfmt_counter(const struct scope_meas *m, double *hz, const char **quality, unsigned *group) {
    double f = gate_hz(m);
    if (f > 0) {
        *hz = f;
        *group = 1;
        *quality = oscfmt_gate_unsure(m) ? "UNCERTAIN" : fold_unseen(m) ? "UNVERIFIED" : "CLEAN";  // one gate, exact to a tick
        return true;
    }
    f = period_hz(m);
    if (!countable(f, m->rate_hz)) return false;
    *hz = f;
    *group = m->ctr_group;
    if (!m->ctr_reads) *quality = "UNVERIFIED";                                 // one read, nothing to compare
    else if (m->scr_hz > 0 && !agrees(f, m->scr_hz)) *quality = "UNCERTAIN";   // the screen's period says otherwise
    else if (m->ctr_group == m->ctr_reads) *quality = "CLEAN";                  // every read agreed
    else if ((unsigned)m->ctr_group * 2U > m->ctr_reads) *quality = "FILTERED";  // a majority agreed
    else *quality = "UNCERTAIN";
    return true;
}

bool oscfmt_measure_value(enum oscfmt_item item, const struct scope_meas *m, double *v, char *flag) {
    double v_per_count = m->mv / 25.0 / 1000.0;
    *flag = 0;
    switch (item) {
    case OSCFMT_MAX:
        *v = (clip(m->max, flag, true) - m->pos) * v_per_count;
        return true;
    case OSCFMT_MIN:
        *v = (clip(m->min, flag, true) - m->pos) * v_per_count;
        return true;
    case OSCFMT_PKPK: {
        int hi = clip(m->max, flag, false), lo = clip(m->min, flag, false);
        *v = (hi - lo) * v_per_count;
        return true;
    }
    case OSCFMT_VAMP:  // stock keeps the low byte, unsigned (08038810)
        *v = (m->vamp & 0xFFU) * v_per_count;
        return true;
    case OSCFMT_AVERAGE:  // sum over the 600 screen values (08038C0C)
        *v = ((double)((float)m->avg_sum / 600.0f) - m->pos) * v_per_count;
        return true;
    case OSCFMT_RMS:  // likely relative to the position already: stock subtracts nothing (0803A034)
        *v = sqrt_d((double)((float)m->rms_sum / (m->values > 300 ? 600.0f : 300.0f))) * v_per_count;
        return true;
    case OSCFMT_FREQ:
    case OSCFMT_PERIOD: {
        double hz = shown_hz(m);
        if (hz <= 0) return false;
        *v = item == OSCFMT_FREQ ? hz : 1e12 / hz;
        return true;
    }
    case OSCFMT_PWIDTH: return width_ps(m->pw_sum, m->pw_n, m->rate_hz, v);
    case OSCFMT_NWIDTH: return width_ps(m->nw_sum, m->nw_n, m->rate_hz, v);
    case OSCFMT_RTIME: return width_ps(m->rt_sum, m->rt_n, m->rate_hz, v);
    case OSCFMT_FTIME: return width_ps(m->ft_sum, m->ft_n, m->rate_hz, v);
    case OSCFMT_DUTY: {  // positive width over both, in the same samples; else over the counter's period
        double pw, nw, hz;
        if (!width_ps(m->pw_sum, m->pw_n, m->rate_hz, &pw)) return false;
        if (width_ps(m->nw_sum, m->nw_n, m->rate_hz, &nw)) *v = 100.0 * pw / (pw + nw);
        else if ((hz = gate_hz(m) > 0 ? shown_hz(m) : period_hz(m)) > 0) *v = pw * hz * 1e-10;  // ps x Hz x 100 / 1e12
        else return false;
        return *v > 0 && *v < 100;
    }
    }
    return false;
}

void oscfmt_measure(scpi_out_t *out, enum oscfmt_item item, const struct scope_meas *m) {
    if (!m->on) {
        scpi_out_str(out, "OFF");
        return;
    }
    double v;
    char flag;
    if (!oscfmt_measure_value(item, m, &v, &flag)) {
        scpi_out_str(out, "  ?");
    } else if (item >= OSCFMT_FREQ) {
        scpi_out_str(out, " ");
        scpi_out_sci(out, sig4(v), 4);
    } else {
        sci_prefixed(out, flag, v);
    }
}
