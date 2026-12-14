// Stock's timebase list: names from 08020A8C (its RAM table 20001B58), dividers and trigger-delay values from
// out/firmware/sweep-timebase.txt (emulated); every one checked on the scope (Tools-Bench tbcheck.py, 2026-12-02).
#include "timebase.h"

#define FAST_LAST 8U  // 2 us
#define ROLL_FIRST 22U  // 100 ms: reg 26 = 1 (08041404)
#define ROLL_START 0x7CFU  // reg 1C in roll mode, as logged

static const struct {
    const char *name;
    uint64_t ns;
    uint32_t div;   // reg 12/13 as stock writes it: 500 ms-2 s are one below 125 MS/s / rate (float truncation)
    int16_t r22;    // stock's 22 and 24 on this unit (one channel, 8K): only used without a usable record
    uint16_t r24;
} tbs[TIMEBASE_COUNT] = {
    {"5.0ns", 5, 1, -66, 0xFFFA},
    {"10ns", 10, 1, -55, 0x0005},
    {"20ns", 20, 1, -76, 0},
    {"50ns", 50, 1, -137, 0},
    {"100ns", 100, 1, -46, 0},
    {"200ns", 200, 1, -49, 0},
    {"500ns", 500, 1, -64, 0},
    {"1.0us", 1000, 1, -93, 0},
    {"2.0us", 2000, 1, -154, 0},
    {"5.0us", 5000, 1, -177, 0},
    {"10us", 10000, 2, -177, 0},
    {"20us", 20000, 5, -147, 0},
    {"50us", 50000, 10, -177, 0},
    {"100us", 100000, 25, -147, 0},
    {"200us", 200000, 50, -147, 0},
    {"500us", 500000, 125, -147, 0},
    {"1.0ms", 1000000, 250, -147, 0},
    {"2.0ms", 2000000, 500, -147, 0},
    {"5.0ms", 5000000, 1250, -147, 0},
    {"10ms", 10000000, 2500, -147, 0},
    {"20ms", 20000000, 5000, -147, 0},
    {"50ms", 50000000, 12500, -147, 0},
    {"100ms", 100000000, 25000, -147, 0},
    {"200ms", 200000000, 50000, -147, 0},
    {"500ms", 500000000, 124999, -147, 0},
    {"1.0s", 1000000000ULL, 249999, -147, 0},
    {"2.0s", 2000000000ULL, 499999, -147, 0},
    {"5.0s", 5000000000ULL, 1250000, -147, 0},
    {"10s", 10000000000ULL, 2500000, -147, 0},
};

#ifdef FINE_TEST
#define FINE_MAX_PS 99000000000ULL  // below 100 ms/div, where the list starts to roll
static struct timebase_fine fine = {1000000000ULL, 250, 1, 20, 1};
static char fine_name[12];

static uint64_t fine_ps(uint32_t div, unsigned mul, unsigned step, unsigned interp) {
    uint64_t d = (uint64_t)mul * interp;
    return (200000ULL * div * step + d / 2U) / d;  // 25 columns of STEP samples at 125 MS/s x MUL / DIV
}

bool timebase_fine_raw(uint32_t div, unsigned mul, unsigned step, unsigned interp, struct timebase_fine *f) {
    if (div < 1 || div > 1000000U || mul < 1 || mul > 2 || step < 1 || step > TIMEBASE_FINE_STEP_MAX) return false;
    if (interp < 1 || interp > 100U || (interp > 1 && step > 1)) return false;
    uint64_t ps = fine_ps(div, mul, step, interp);
    if (ps > FINE_MAX_PS) return false;
    *f = (struct timebase_fine){ps, div, (uint16_t)mul, (uint16_t)step, (uint16_t)interp};
    return true;
}

// The fastest rate that keeps the screen in the record; from 13 samples a column the divider fills the gaps, the most
// samples within 0.02 % first. Interpolated timebases (under 100 ns, 200 with two channels) only through _raw.
bool timebase_fine_plan(uint64_t ps, bool one, struct timebase_fine *f) {
    if (ps < (one ? 100000U : 200000U) || ps > FINE_MAX_PS) return false;
    if (one && (ps + 50000U) / 100000U <= TIMEBASE_FINE_STEP_MAX) {
        return timebase_fine_raw(1, 2, (unsigned)((ps + 50000U) / 100000U), 1, f);
    }
    if ((ps + 100000U) / 200000U <= TIMEBASE_FINE_STEP_MAX) {
        return timebase_fine_raw(1, 1, (unsigned)((ps + 100000U) / 200000U), 1, f);
    }
    uint64_t best = UINT64_MAX;
    uint32_t best_div = 1;
    unsigned best_step = TIMEBASE_FINE_STEP_MAX;
    for (unsigned step = TIMEBASE_FINE_STEP_MAX; step >= TIMEBASE_FINE_STEP_MAX / 2U; step--) {
        uint64_t unit = 200000ULL * step, div = (ps + unit / 2U) / unit, got = div * unit;
        uint64_t err = got > ps ? got - ps : ps - got;
        if (err < best) {
            best = err;
            best_div = (uint32_t)div;
            best_step = step;
        }
        if (best * 5000U <= ps) break;
    }
    return timebase_fine_raw(best_div, 1, best_step, 1, f);
}

// "300ns", "1.30us", "13.0ms": three digits, as the list's names
void timebase_fine_set(const struct timebase_fine *f) {
    fine = *f;
    static const char units[] = {'n', 'u', 'm'};
    uint64_t one = 1000U;  // ps in a unit
    unsigned u = 0;
    while (u < 2U && f->ps >= one * 1000U) {
        one *= 1000U;
        u++;
    }
    unsigned whole = (unsigned)(f->ps / one), dec = whole >= 100U ? 0 : whole >= 10U ? 1 : 2, scale = dec == 2 ? 100 : dec ? 10 : 1;
    unsigned v = (unsigned)((f->ps * scale + one / 2U) / one), n = 0;
    char d[8];
    do d[n++] = (char)('0' + v % 10U);
    while ((v /= 10U) != 0 || n <= dec);
    char *p = fine_name;
    while (n) {
        *p++ = d[--n];
        if (dec && n == dec) *p++ = '.';
    }
    *p++ = units[u];
    *p++ = 's';
    *p = 0;
}

const struct timebase_fine *timebase_fine_get(void) { return &fine; }

unsigned timebase_fine_base(void) {
    unsigned i = 0;  // the first whose geometric middle to the next lies above: ps^2 < a x b
    while (i + 1U < TIMEBASE_COUNT && (double)fine.ps * (double)fine.ps >= (double)tbs[i].ns * (double)tbs[i + 1U].ns * 1e6) i++;
    return i;
}

#define IS_FINE(i) ((i) == TIMEBASE_FINE)
#endif

const char *timebase_name(unsigned i) {
#ifdef FINE_TEST
    if (IS_FINE(i)) return fine_name;
#endif
    return i < TIMEBASE_COUNT ? tbs[i].name : "?";
}

uint64_t timebase_ns(unsigned i) {
#ifdef FINE_TEST
    if (IS_FINE(i)) return (fine.ps + 500U) / 1000U;
#endif
    return i < TIMEBASE_COUNT ? tbs[i].ns : 0;
}

double timebase_seconds(unsigned i) { return (double)timebase_ns(i) * 1e-9; }
bool timebase_fast(unsigned i) { return i <= FAST_LAST; }
bool timebase_roll(unsigned i) { return i >= ROLL_FIRST && i < TIMEBASE_COUNT; }

static uint16_t mul_of(unsigned i, bool one) { return timebase_fast(i) && one ? 2 : 1; }

// Nominal rate in mSa/s: 125 MS/s x mul / div to 3 significant digits, which undoes the dividers' -1
static uint64_t rate_milli(unsigned i, bool one) {
    if (i >= TIMEBASE_COUNT) return 0;
    uint64_t r = 125000000000ULL * mul_of(i, one) / tbs[i].div, p = 1;
    while (r / p >= 1000U) p *= 10U;
    return (r + p / 2U) / p * p;
}

double timebase_rate(unsigned i, bool one) {
#ifdef FINE_TEST
    if (IS_FINE(i)) return 125e6 * fine.mul / fine.div;
#endif
    return (double)rate_milli(i, one) / 1000.0;
}

// Screen: 12 div, 300 columns; the window is centred on the record (start = depth/2 - n/2 - 1), as logged
void timebase_acq(unsigned i, bool one, struct timebase_acq *a) { timebase_acq_roll(i, one, timebase_roll(i), a); }

void timebase_acq_roll(unsigned i, bool one, bool roll, struct timebase_acq *a) {
#ifdef FINE_TEST
    if (IS_FINE(i)) {
        uint32_t n = 300U * fine.step / fine.interp;  // samples on screen
        *a = (struct timebase_acq){.div = fine.div, .start = (TIMEBASE_DEPTH - n) / 2U - 1U, .step = fine.step,
                                   .count = fine.step == 1 ? 300 : 600, .pre = fine.mul == 2 ? 0xFBE : 0xFBF,
                                   .post = fine.mul == 2 ? 0xFC2 : 0xFC1, .mul = fine.mul, .interp = fine.interp,
                                   .roll = false, .rate_msps = 125.0 * fine.mul / fine.div};
        return;
    }
#endif
    if (i >= TIMEBASE_COUNT) i = TIMEBASE_BOOT;
    uint16_t mul = mul_of(i, one);
    uint64_t n = rate_milli(i, one) * tbs[i].ns * 12U / 1000000000ULL;  // samples on screen, in 1/1000
    a->div = tbs[i].div;
    a->mul = mul;
    a->rate_msps = 125.0 * mul / tbs[i].div;
    a->roll = roll;
    a->start = a->roll ? ROLL_START : (uint32_t)((TIMEBASE_DEPTH * 1000ULL - n) / 2000U - 1U);
    if (n >= 600000U) {  // two or more samples per column
        a->step = (uint32_t)((n + 299999U) / 300000U);  // 2.5 samples a column (500 ns, two channels): 3, as stock
        a->interp = 1;
    } else {
        a->step = 1;
        a->interp = (uint16_t)(n ? 300000U / n : 1U);
    }
    a->count = a->step == 1 ? 300 : 600;
    a->pre = mul == 2 ? 0xFBE : 0xFBF;  // 250 MS/s: one less before, one more after the trigger
    a->post = mul == 2 ? 0xFC2 : 0xFC1;
}

int timebase_find(double s) {
    for (unsigned i = 0; i < TIMEBASE_COUNT; i++) {
        double t = timebase_seconds(i);
        if (s > t * 0.999 && s < t * 1.001) return (int)i;
    }
    return -1;
}

// ---- horizontal position (docs/re/horizontal-position.md) ----

// Single-precision steps as stock makes them: a volatile result keeps the compiler from fusing or widening
static float f32mul(float a, float b) {
    volatile float r = a * b;
    return r;
}

static float f32div(float a, float b) {
    volatile float r = a / b;
    return r;
}

// f0 = nominal samples per column (2.5 at 500 ns, two channels), f4 its inverse; stock's own at 5 ns, 200 ns and
// 2 us read differently on the scope (horizontal-position.md, open questions)
static void spc(unsigned i, bool one, float *f0, float *f4) {
#ifdef FINE_TEST
    if (IS_FINE(i)) {
        *f0 = (float)fine.step / (float)fine.interp;
        *f4 = f32div(1.0f, *f0);
        return;
    }
#endif
    *f0 = (float)((double)rate_milli(i, one) * (double)tbs[i].ns * 12.0 / 1e9 / 300000.0);
    *f4 = f32div(1.0f, *f0);
}

uint64_t timebase_col_ps(unsigned i) {  // s/div / 25, in ps
#ifdef FINE_TEST
    if (IS_FINE(i)) return (fine.ps + 12U) / 25U;
#endif
    return timebase_ns(i) * 40U;
}

bool timebase_interp(unsigned i, bool one) {
    struct timebase_acq a;
    timebase_acq(i, one, &a);
    return a.step == 1 && a.interp > 1;
}

// Stock's 08020E1C, HDS25S branch: D' = D + 2 x (48 - D/2 mod 48); s = ADC samples per 125 MHz clock
void timebase_trigger(unsigned i, bool one, unsigned depth, int32_t h, uint32_t *pre, uint32_t *post) {
    float f0, f4;
    spc(i, one, &f0, &f4);
    struct timebase_acq a;
    timebase_acq(i, one, &a);
    int32_t s = a.div == 1 ? a.mul : 0;
    int32_t half = (int32_t)(depth / 2), dp = (int32_t)depth + 2 * (48 - half % 48);
    double x = dp / 2.0;
    if (f4 > 0.9f) {  // one column per sample or finer
        int32_t n = (int32_t)f4, r = n - (n ? 150 % n : 150) + 1;
        x -= (double)f32div((float)(h + r), f4);
        int32_t m = (int32_t)f32mul(f4, (float)s);
        if (m == 0 || 150 % m == 0) x += 1.0;
    } else {
        x -= (double)f32mul((float)h, f0) + 1.0;
    }
    int64_t p = (int64_t)x;
    if (s > 1) p = p / s * s;
    if (p > dp) p = dp;
    *post = (uint32_t)(dp - p);
    *pre = p < 0 ? 0U : (uint32_t)p;
}

// Stock's 08016594: from half a record right of centre to 5 M samples of trigger delay, in columns
void timebase_hlimits(unsigned i, bool one, unsigned depth, int32_t *lo, int32_t *hi) {
    float f0, f4;
    spc(i, one, &f0, &f4);
    *lo = -(int32_t)f32div((float)(depth / 2), f0);
    *hi = (int32_t)f32div(5000000.0f, f0);
}

// Stopped: the window over the record kept at offset H_CAP, moved to H (stock 0803FE0C and 0803B758)
void timebase_pan(unsigned i, bool one, unsigned depth, int32_t h_cap, int32_t h, struct timebase_pan *p) {
    float f0, f4;
    spc(i, one, &f0, &f4);
    double c = depth / 2.0 - 1.0;
    p->lo = (int32_t)((double)h_cap - c * (double)f4);
    p->hi = (int32_t)((double)h_cap + ((double)depth - c) * (double)f4);
    float s = (float)((double)f4 * c - 150.0 + (double)(h - h_cap));
    p->start = (int32_t)f32div(s, f4);
    int32_t col = (int32_t)s, rec = (int32_t)f32mul((float)depth, f4);  // first record column on screen, record columns
    int32_t first = col < 0 ? -col + 1 : 0, n = rec - col > 300 ? 300 : rec - col;  // no data left of it, or past the end
    int32_t last = first + n - 1;
    p->first = (uint16_t)(first > 299 ? 299 : first);
    p->last = (uint16_t)(last > 299 ? 299 : last < 0 ? 0 : last);
}

void timebase_fallback_shift(unsigned i, int32_t *r22, uint16_t *r24) {
    if (i >= TIMEBASE_COUNT) i = TIMEBASE_BOOT;
    *r22 = tbs[i].r22;
    *r24 = tbs[i].r24;
}
