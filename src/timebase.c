// Stock's timebase list: names from 08020A8C (its RAM table 20001B58), dividers and trigger-delay values from
// Tools-Bench out/firmware/sweep-timebase.txt (emulated), checked on the scope where `verified`.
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
    bool verified;  // swd-sweep.txt: every register as here (fpga-registers.md, "Checked on the scope")
} tbs[TIMEBASE_COUNT] = {
    {"5.0ns", 5, 1, -66, 0xFFFA, false},
    {"10ns", 10, 1, -55, 0x0005, false},
    {"20ns", 20, 1, -76, 0, false},
    {"50ns", 50, 1, -137, 0, false},
    {"100ns", 100, 1, -46, 0, false},
    {"200ns", 200, 1, -49, 0, false},
    {"500ns", 500, 1, -64, 0, false},
    {"1.0us", 1000, 1, -93, 0, false},
    {"2.0us", 2000, 1, -154, 0, false},
    {"5.0us", 5000, 1, -177, 0, true},
    {"10us", 10000, 2, -177, 0, false},
    {"20us", 20000, 5, -147, 0, true},
    {"50us", 50000, 10, -177, 0, false},
    {"100us", 100000, 25, -147, 0, false},
    {"200us", 200000, 50, -147, 0, false},
    {"500us", 500000, 125, -147, 0, false},
    {"1.0ms", 1000000, 250, -147, 0, true},
    {"2.0ms", 2000000, 500, -147, 0, false},
    {"5.0ms", 5000000, 1250, -147, 0, false},
    {"10ms", 10000000, 2500, -147, 0, false},
    {"20ms", 20000000, 5000, -147, 0, false},
    {"50ms", 50000000, 12500, -147, 0, false},
    {"100ms", 100000000, 25000, -147, 0, false},
    {"200ms", 200000000, 50000, -147, 0, false},
    {"500ms", 500000000, 124999, -147, 0, false},
    {"1.0s", 1000000000ULL, 249999, -147, 0, false},
    {"2.0s", 2000000000ULL, 499999, -147, 0, false},
    {"5.0s", 5000000000ULL, 1250000, -147, 0, false},
    {"10s", 10000000000ULL, 2500000, -147, 0, false},
    {"20s", 20000000000ULL, 5000000, -147, 0, false},
    {"50s", 50000000000ULL, 12500000, -147, 0, false},
    {"100s", 100000000000ULL, 25000000, -147, 0, false},
    {"200s", 200000000000ULL, 50000000, -147, 0, false},
    {"500s", 500000000000ULL, 125000000, -147, 0, false},
    {"1000s", 1000000000000ULL, 250000000, -147, 0, false},
};

const char *timebase_name(unsigned i) { return i < TIMEBASE_COUNT ? tbs[i].name : "?"; }
uint64_t timebase_ns(unsigned i) { return i < TIMEBASE_COUNT ? tbs[i].ns : 0; }
double timebase_seconds(unsigned i) { return (double)timebase_ns(i) * 1e-9; }
bool timebase_verified(unsigned i) { return i < TIMEBASE_COUNT && tbs[i].verified; }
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

double timebase_rate(unsigned i, bool one) { return (double)rate_milli(i, one) / 1000.0; }

// Screen: 12 div, 300 columns; the window is centred on the record (start = depth/2 - n/2 - 1), as logged
void timebase_acq(unsigned i, bool one, struct timebase_acq *a) {
    if (i >= TIMEBASE_COUNT) i = TIMEBASE_BOOT;
    uint16_t mul = mul_of(i, one);
    uint64_t n = rate_milli(i, one) * tbs[i].ns * 12U / 1000000000ULL;  // samples on screen, in 1/1000
    a->div = tbs[i].div;
    a->mul = mul;
    a->rate_msps = 125.0 * mul / tbs[i].div;
    a->roll = timebase_roll(i);
    a->start = a->roll ? ROLL_START : (uint32_t)((TIMEBASE_DEPTH * 1000ULL - n) / 2000U - 1U);
    if (n >= 600000U) {  // two or more samples per column
        a->step = (uint32_t)(n / 300000U);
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

void timebase_fallback_shift(unsigned i, int32_t *r22, uint16_t *r24) {
    if (i >= TIMEBASE_COUNT) i = TIMEBASE_BOOT;
    *r22 = tbs[i].r22;
    *r24 = tbs[i].r24;
}
