// sinc.c: the curve through a record's points, against the sine it samples, and what the gateware's arithmetic promises
// (test_gw_curve compares it with the gateware itself)
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "sinc.h"
#include "sinc_coef.h"

static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

// The filter as the gateware's doc has it, one product at a time (sinc.c takes two)
static int plain(const int16_t p[SINC_POINTS], unsigned step) {
    int64_t s = 256;
    for (int i = 0; i < 16; i++) s += (int64_t)(step > 32 ? sinc_coef[64 - step][15 - i] : sinc_coef[step][i]) * p[i];
    s >>= 9;
    return (int)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
}

static unsigned seed = 1;
static int rnd(void) { return (int16_t)((seed = seed * 1103515245U + 12345U) >> 16); }

// Random views of random points: each column over its five values, then the pen, worked out in parts of any size
static void columns(void) {
    unsigned bad = 0, rows_bad = 0;
    for (int k = 0; k < 400; k++) {
        static int16_t p[400];
        struct sinc_span s[300];
        uint16_t out[300];
        for (unsigned i = 0; i < 400; i++) p[i] = (int16_t)(k % 4 ? rnd() / 3 : rnd() | 0x7000);
        uint32_t step = 1U + (uint32_t)(rnd() & 0x7FFF) * 2U;
        int32_t at = rnd() & 0xFFFF, from = k & 1 ? (rnd() & 63) * SINC_ONE : 0, to = (k & 2 ? 100 + (rnd() & 63) : 383) * SINC_ONE + 4096;
        struct sinc_pen pen = {.gain = (uint16_t)rnd(), .pos = (int16_t)(rnd() % 120), .thin = k & 4};
        sinc_pen_up(&pen);
        for (unsigned c = 0, n; c < 300; c += n) {
            n = 1U + (unsigned)(rnd() & 63);
            n = c + n > 300 ? 300 - c : n;
            sinc_columns(p, at + (int32_t)(c * 4 * step), step, from, to, s + c, n);
            sinc_rows(&pen, s + c, n, out + c);
        }
        int top[300], bottom[300];
        for (int c = 0; c < 300; c++) {
            int hi = -99999, lo = 99999;
            for (int j = 4 * c; j <= 4 * c + 4; j++) {
                int32_t a = at + (int32_t)step * j;
                if (a < from || a >= to) continue;
                int v = plain(p + (a >> 18), (unsigned)(a >> 12) & 63U);
                hi = v > hi ? v : hi, lo = v < lo ? v : lo;
            }
            bool none = hi < lo;
            bad += none ? s[c].hi >= s[c].lo : s[c].hi != hi || s[c].lo != lo;
            top[c] = none ? 99999 : 119 - pen.pos - (int)floor((double)hi * pen.gain / 65536);
            bottom[c] = none ? -99999 : 119 - pen.pos - (int)floor((double)lo * pen.gain / 65536);
            int t = 99999, b = -99999;
            for (int i = pen.thin ? c - 1 : c - 2; i <= (pen.thin ? c - 1 : c); i++)
                if (i >= 0) t = top[i] < t ? top[i] : t, b = bottom[i] > b ? bottom[i] : b;
            int w = pen.thin ? 0 : 1, want = SINC_NONE;
            if (t != 99999) want = (int)fmin(fmax(t - w, 20), 219) << 8 | (int)fmin(fmax(b + w, 20), 219);
            rows_bad += out[c] != want;
        }
    }
    printf("columns: %u spans and %u rows of 120000 wrong\n", bad, rows_bad);
    CHECK(bad == 0 && rows_bad == 0);
}

// The worst error of a sine of amplitude 100 counts at f periods a sample, in counts, over phases and places
static double worst(double f) {
    double w = 0;
    for (int ph = 0; ph < 40; ph++)
        for (unsigned s = 0; s < SINC_STEPS; s++) {
            int16_t p[SINC_POINTS];
            for (int i = 0; i < (int)SINC_POINTS; i++)
                p[i] = (int16_t)lround(25600 * sin(2 * M_PI * (f * (i - SINC_BEFORE) + ph / 40.0)));
            w = fmax(w, fabs(sinc_value(p, s) - 25600 * sin(2 * M_PI * (f * s / SINC_STEPS + ph / 40.0))) / 256);
        }
    return w;
}

int main(void) {
    int16_t p[SINC_POINTS], q[SINC_POINTS];
    unsigned differ = 0;
    for (int k = 0; k < 2000; k++) {
        for (unsigned i = 0; i < SINC_POINTS; i++) p[i] = (int16_t)(k % 3 ? rnd() : rnd() < 0 ? -32768 : 32767);
        for (unsigned s = 0; s < SINC_STEPS; s++) differ += sinc_value(p, s) != plain(p, s);
    }
    CHECK(differ == 0);
    columns();
    for (int v = -32768; v <= 32767; v += 257) {  // a flat record stays flat, to the 16 bits' ends
        for (unsigned i = 0; i < SINC_POINTS; i++) p[i] = (int16_t)v;
        bool flat = true;
        for (unsigned s = 0; s < SINC_STEPS; s++) flat = flat && sinc_value(p, s) == v;
        CHECK(flat);
    }
    unsigned r = 1;
    for (int k = 0; k < 500; k++) {
        for (unsigned i = 0; i < SINC_POINTS; i++) p[i] = (int16_t)((r = r * 1103515245U + 12345U) >> 16);
        for (unsigned i = 0; i < SINC_POINTS; i++) q[i] = p[SINC_POINTS - 1 - i];
        CHECK(sinc_value(p, 0) == p[SINC_BEFORE]);  // through the samples
        bool same = true;
        for (unsigned s = 1; s < SINC_STEPS; s++)  // the middle's own weights are 2/512 off that, for their sum
            same = same && (s == SINC_STEPS / 2 || sinc_value(p, s) == sinc_value(q, SINC_STEPS - s));
        CHECK(same);  // turned round, the same curve
    }
    for (unsigned s = 1; s < SINC_STEPS; s++) {  // past the 16 bits (every point pulling one way): cut, not wrapped
        for (unsigned i = 0; i < SINC_POINTS; i++) {
            memset(q, 0, sizeof q);
            q[i] = 32767;
            p[i] = sinc_value(q, s) < 0 ? -32768 : 32767;
        }
        for (unsigned i = 0; i < SINC_POINTS; i++) q[i] = p[i] < 0 ? 32767 : -32768;
        CHECK(sinc_value(p, s) == 32767 && sinc_value(q, s) == -32768);
    }

    static const struct {
        double f, most;  // periods a sample; counts of 100
    } sines[] = {{0.04, 1}, {0.16, 1}, {0.28, 2}, {0.4, 3}};  // 10, 40, 70 and 100 MHz at 250 MS/s
    for (unsigned k = 0; k < 4; k++) {
        double w = worst(sines[k].f);
        printf("%.2f periods a sample: at most %.2f counts of 100 off\n", sines[k].f, w);
        CHECK(w < sines[k].most);
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
