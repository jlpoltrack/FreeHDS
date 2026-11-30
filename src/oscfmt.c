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
    case 'm': case 'M': scale = 1e-3; u++; break;  // SCPI: M is milli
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

void oscfmt_fixed2(scpi_out_t *out, long hundredths) {
    if (hundredths < 0) {
        scpi_out_str(out, "-");
        hundredths = -hundredths;
    }
    scpi_out_int(out, hundredths / 100);
    char frac[4] = {'.', (char)('0' + hundredths / 10 % 10), (char)('0' + hundredths % 10), 0};
    scpi_out_str(out, frac);
}

void oscfmt_rate(scpi_out_t *out, double sa_s) {
    if (!(sa_s > 0)) sa_s = 0;
    double div = sa_s >= 1e9 ? 1e9 : sa_s >= 1e6 ? 1e6 : sa_s >= 1e3 ? 1e3 : 1.0;
    uint64_t m = (uint64_t)(sa_s / div * 1000.0 + 0.5);  // thousandths of the shown unit
    scpi_out_int(out, (long)(m / 1000U));
    uint32_t rest = (uint32_t)(m % 1000U);
    if (rest) {  // decimals, trailing zeros dropped
        scpi_out_str(out, ".");
        for (uint32_t d = 100U; d && rest; d /= 10U) {
            char c = (char)('0' + rest / d);
            scpi_out_bytes(out, &c, 1);
            rest %= d;
        }
    }
    scpi_out_str(out, div == 1e9 ? "GSa/s" : div == 1e6 ? "MSa/s" : div == 1e3 ? "KSa/s" : "Sa/s");
}

// Stock's trigger level text (emulated, 2026-11-30): three significant digits, none after the point from 100:
// "0.00mV", "2.80mV", "20.0mV", "480mV", "1.40V", "12.0V", "40.0V"
void oscfmt_level(scpi_out_t *out, long long uv) {
    if (uv < 0) {
        scpi_out_str(out, "-");
        uv = -uv;
    }
    bool volts = uv >= 1000000LL;
    long long unit = volts ? 1000000LL : 1000LL;  // microvolts in the unit shown
    unsigned dec = uv < 10 * unit ? 2U : uv < 100 * unit ? 1U : 0U;
    long long step = unit / (dec == 2U ? 100 : dec == 1U ? 10 : 1), n = (uv + step / 2) / step;
    long long per = dec == 2U ? 100 : dec == 1U ? 10 : 1;
    scpi_out_int(out, (long)(n / per));
    if (dec) {
        char frac[4] = {'.', (char)('0' + (n % per) / (per / 10)), dec == 2U ? (char)('0' + n % 10) : 0, 0};
        scpi_out_str(out, frac);
    }
    scpi_out_str(out, volts ? "V" : "mV");
}

static void key_str(scpi_out_t *out, const char *key, const char *val) {
    scpi_out_str(out, "\"");
    scpi_out_str(out, key);
    scpi_out_str(out, "\":\"");
    scpi_out_str(out, val);
    scpi_out_str(out, "\"");
}

static void key_int(scpi_out_t *out, const char *key, long val) {
    scpi_out_str(out, "\"");
    scpi_out_str(out, key);
    scpi_out_str(out, "\":");
    scpi_out_int(out, val);
}

void oscfmt_head(scpi_out_t *out, const struct oscfmt_head *h) {
    scpi_out_str(out, "{\"TIMEBASE\":{");
    key_str(out, "SCALE", h->timebase);
    scpi_out_str(out, ",");
    key_int(out, "HOFFSET", h->hoffset);
    scpi_out_str(out, "},\"SAMPLE\":{\"FULLSCREEN\":600,\"SLOWMOVE\":-1,\"DATALEN\":600,\"SAMPLERATE\":\"");
    oscfmt_rate(out, h->rate_hz);
    scpi_out_str(out, "\",\"TYPE\":\"SAMPle\",\"DEPMEM\":\"8K\"},\"CHANNEL\":[");
    for (int i = 0; i < 2; i++) {
        const struct oscfmt_chan *c = &h->ch[i];
        scpi_out_str(out, i ? ",{" : "{");
        key_str(out, "NAME", i ? "CH2" : "CH1");
        scpi_out_str(out, ",");
        key_str(out, "DISPLAY", c->on ? "ON" : "OFF");
        scpi_out_str(out, ",\"COUPLING\":\"DC\",");
        key_str(out, "PROBE", c->probe == 1000 ? "1000X" : c->probe == 100 ? "100X" : c->probe == 10 ? "10X" : "1X");
        scpi_out_str(out, ",");
        key_str(out, "SCALE", c->scale);
        scpi_out_str(out, ",");
        key_int(out, "OFFSET", c->offset);
        scpi_out_str(out, ",\"FREQUENCE\":0.00000}");
    }
    scpi_out_str(out, "],\"DATATYPE\":\"SCREEN\",");
    key_str(out, "RUNSTATUS", h->run);
    scpi_out_str(out, ",");
    key_str(out, "IDN", h->idn);
    scpi_out_str(out, ",");
    key_str(out, "MODEL", h->model);
    scpi_out_str(out, ",\"Trig\":{\"Mode\":\"SINGle\",\"Type\":\"Edge\",\"Items\":{\"Channel\":\"");
    scpi_out_str(out, h->trig_source == 2 ? "CH2" : "CH1");
    scpi_out_str(out, "\",\"Level\":\"");
    oscfmt_level(out, h->trig_uv);
    scpi_out_str(out, "\",\"Edge\":\"");
    scpi_out_str(out, h->trig_falling ? "FALL" : "RISe");
    scpi_out_str(out, "\",\"Coupling\":\"");
    scpi_out_str(out, h->trig_ac ? "AC" : "DC");
    scpi_out_str(out, "\",\"Sweep\":\"");
    scpi_out_str(out, h->sweep);
    scpi_out_str(out, "\"}}}");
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
// Stock's 08018458 stops at 30 MHz; our front end is -3 dB at 32 MHz (bandwidth.md), so 35. Above it only with
// 3 samples a period (the counter held 40 MHz at 250 MS/s).
#define FREQ_MAX 35e6
#define FREQ_AGREE 0.15   // the counter and the screen's period may differ by this much before the screen wins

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

// The counter's frequency from its periods and span (0: none), and whether it matches the screen's period
static double counter_hz(const struct scope_meas *m) {
    if (m->periods < 1 || m->span < 1 || m->rate_hz <= 0) return 0;
    float per = (float)m->span / (float)m->periods;  // samples per period
    return m->rate_hz / (double)per;
}

static bool agrees(double hz, double scr_hz) { return hz >= scr_hz * (1 - FREQ_AGREE) && hz <= scr_hz * (1 + FREQ_AGREE); }

// Uncertain: the counter and the screen's period disagree (the screen's value is shown), or the counter's reads had no
// majority (at most half in the agreeing group) and the screen's period does not back the value up
bool oscfmt_freq_unsure(const struct scope_meas *m) {
    double hz = counter_hz(m);
    if (m->scr_hz > 0 && hz > 0) return !agrees(hz, m->scr_hz);
    return hz > 0 && m->ctr_reads && (unsigned)m->ctr_group * 2U <= m->ctr_reads;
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
        // The counter's periods and span are read at different moments: at 200 ns/div and faster they flickered
        // between two values, so the screen's own period decides when the two disagree
        double hz = counter_hz(m);
        if (m->scr_hz > 0 && !agrees(hz, m->scr_hz)) hz = m->scr_hz;
        double top = m->rate_hz / 3 > FREQ_MAX ? m->rate_hz / 3 : FREQ_MAX;
        if (!(hz > 2.0 && hz <= top)) return false;
        *v = item == OSCFMT_FREQ ? hz : 1e12 / hz;
        return true;
    }
    case OSCFMT_PWIDTH: return width_ps(m->pw_sum, m->pw_n, m->rate_hz, v);
    case OSCFMT_NWIDTH: return width_ps(m->nw_sum, m->nw_n, m->rate_hz, v);
    case OSCFMT_RTIME: return width_ps(m->rt_sum, m->rt_n, m->rate_hz, v);
    case OSCFMT_FTIME: return width_ps(m->ft_sum, m->ft_n, m->rate_hz, v);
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
