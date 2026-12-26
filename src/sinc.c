#include "sinc.h"

#include <string.h>

#include "sinc_coef.h"

_Static_assert(SINC_POINTS == SINC_TAPS && SINC_STEPS == SINC_PHASES, "the gateware's filter");

// Two products an instruction, the points and weights in pairs: some 60 cycles a value, against 560 one by one (tools/curvemodel.py)
#ifdef __ARM_FEATURE_DSP
#include <arm_acle.h>
#define MLA2(a, b, s) __smlad(a, b, s)    // s + a's low half x b's + the high ones'
#define MLA2X(a, b, s) __smladx(a, b, s)  // b's halves crossed
#define CUT16(v) __ssat(v, 16)
#else
static int32_t half(int32_t v, unsigned k) { return (int16_t)(uint16_t)((uint32_t)v >> 16 * k); }
static int32_t MLA2(int32_t a, int32_t b, int32_t s) { return s + half(a, 0) * half(b, 0) + half(a, 1) * half(b, 1); }
static int32_t MLA2X(int32_t a, int32_t b, int32_t s) { return s + half(a, 0) * half(b, 1) + half(a, 1) * half(b, 0); }
static int32_t CUT16(int32_t v) { return v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v; }
#endif

static inline int32_t two(const int16_t *p) {  // at any half-word
    int32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

// The second half of the steps is the first turned round. The sum is at most 1080 x 2^15; >> rounds down, as the gateware
static inline __attribute__((always_inline)) int32_t value(const int16_t *p, unsigned step) {
    int32_t s = 1 << (SINC_SHIFT - 1);
    if (step <= SINC_STEPS / 2U) {
        const int16_t *c = sinc_coef[step];
#define M(j) s = MLA2(two(c + 2 * (j)), two(p + 2 * (j)), s)
        M(0); M(1); M(2); M(3); M(4); M(5); M(6); M(7);
#undef M
    } else {
        const int16_t *c = sinc_coef[SINC_STEPS - step];
#define M(j) s = MLA2X(two(c + 2 * (j)), two(p + 14 - 2 * (j)), s)
        M(0); M(1); M(2); M(3); M(4); M(5); M(6); M(7);
#undef M
    }
    return CUT16(s >> SINC_SHIFT);
}

int16_t sinc_value(const int16_t p[SINC_POINTS], unsigned step) { return (int16_t)value(p, step); }

void sinc_columns(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n) {
    int32_t mx = INT16_MIN, mn = INT16_MAX, y = 0, had = -1;
    for (unsigned c = 0; c <= n; c++) {
        bool in = false;
        for (unsigned i = c ? 0 : SINC_VALUES - 1U; i < SINC_VALUES; i++, at += (int32_t)step) {  // c 0: the first edge alone
            in = at >= from && at < to;
            if (!in) continue;
            int32_t q = at >> 12;
            if (q != had) y = value(p + (q >> 6), (unsigned)q & (SINC_STEPS - 1U));  // the finest timebases repeat them
            had = q;
            mx = y > mx ? y : mx;
            mn = y < mn ? y : mn;
        }
        if (c) *out++ = (struct sinc_span){(int16_t)mx, (int16_t)mn};
        mx = in ? y : INT16_MIN;
        mn = in ? y : INT16_MAX;
    }
}

#define TOP 20  // the rows drawn
#define BOTTOM 219
static inline int cut(int y) { return y < TOP ? TOP : y > BOTTOM ? BOTTOM : y; }

void sinc_pen_up(struct sinc_pen *pen) {
    pen->top[0] = pen->top[1] = SINC_NONE >> 8;
    pen->bottom[0] = pen->bottom[1] = 0;
}

// Row 119 - pos - (value x gain, rounded down). Entry i is columns i - 2 to i, a row more each way; thin, i - 1 alone
void sinc_rows(struct sinc_pen *pen, const struct sinc_span *s, unsigned n, uint16_t *out) {
    int t1 = pen->top[0], b1 = pen->bottom[0], t2 = pen->top[1], b2 = pen->bottom[1];
    int32_t gain = pen->gain;
    int zero = 119 - pen->pos, wide = !pen->thin;
    for (; n; n--, s++) {
        int t = SINC_NONE >> 8, b = 0, o = t1, u = b1;
        if (s->hi >= s->lo) {
            t = cut(zero - (int)(s->hi * gain >> 16) - wide);
            b = cut(zero - (int)(s->lo * gain >> 16) + wide);
        }
        if (wide) {
            o = t < o ? t : o, o = t2 < o ? t2 : o;
            u = b > u ? b : u, u = b2 > u ? b2 : u;
        }
        *out++ = (uint16_t)(o << 8 | u);
        t2 = t1, b2 = b1, t1 = t, b1 = b;
    }
    pen->top[0] = (uint8_t)t1, pen->bottom[0] = (uint8_t)b1;
    pen->top[1] = (uint8_t)t2, pen->bottom[1] = (uint8_t)b2;
}
