#include "tc.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// NIST ITS-90 thermocouple database (SRD 60) coefficients of E(T) in mV, highest power first, as published
// (US government work). The inverse is solved on these, not by NIST's inverse polynomials, which only approximate
// them (0.02-0.06 degC): one table per type serves both directions.
struct seg {
    double lo, hi;
    uint8_t n;               // coefficients
    const double *c;
    const double *gauss;     // type K above 0 degC: + a0 * exp(a1 * (T - a2)^2), or NULL
};

static const double k_neg[] = {-0.163226974860e-22, -0.198892668780e-19, -0.104516093650e-16, -0.310888728940e-14,
                               -0.574103274280e-12, -0.675090591730e-10, -0.499048287770e-08, -0.328589067840e-06,
                               0.236223735980e-04, 0.394501280250e-01, 0.0};
static const double k_pos[] = {-0.121047212750e-25, 0.971511471520e-22, -0.320207200030e-18, 0.560750590590e-15,
                               -0.560728448890e-12, 0.318409457190e-09, -0.994575928740e-07, 0.185587700320e-04,
                               0.389212049750e-01, -0.176004136860e-01};
static const double k_gauss[] = {0.118597600000e+00, -0.118343200000e-03, 0.126968600000e+03};
static const double j_low[] = {0.156317256970e-22, -0.125383953360e-18, 0.209480906970e-15, -0.170529583370e-12,
                               0.132281952950e-09, -0.856810657200e-07, 0.304758369300e-04, 0.503811878150e-01, 0.0};
static const double j_high[] = {-0.306913690560e-12, 0.157208190040e-08, -0.318476867010e-05, 0.317871039240e-02,
                                -0.149761277860e+01, 0.296456256810e+03};
static const double t_neg[] = {0.797951539270e-30, 0.139450270620e-26, 0.107955392700e-23, 0.487686622860e-21,
                               0.142515947790e-18, 0.282135219250e-16, 0.384939398830e-14, 0.360711542050e-12,
                               0.226511565930e-10, 0.901380195590e-09, 0.200329735540e-07, 0.118443231050e-06,
                               0.441944343470e-04, 0.387481063640e-01, 0.0};
static const double t_pos[] = {-0.275129016730e-19, 0.454791352900e-16, -0.308157587720e-13, 0.109968809280e-10,
                               -0.218822568460e-08, 0.206182434040e-06, 0.332922278800e-04, 0.387481063640e-01, 0.0};
static const double e_neg[] = {-0.346578420130e-28, -0.558273287210e-25, -0.396736195160e-22, -0.164147763550e-19,
                               -0.439794973910e-17, -0.803701236210e-15, -0.102876055340e-12, -0.932140586670e-11,
                               -0.594525830570e-09, -0.258001608430e-07, -0.779980486860e-06, 0.454109771240e-04,
                               0.586655087080e-01, 0.0};
static const double e_pos[] = {0.359608994810e-27, -0.143880417820e-23, 0.214892175690e-20, -0.125366004970e-17,
                               -0.191974955040e-15, 0.650244032700e-12, -0.330568966520e-09, 0.289084072120e-07,
                               0.450322755820e-04, 0.586655087100e-01, 0.0};

#define N(a) (uint8_t)(sizeof(a) / sizeof((a)[0]))
static const struct seg segs[TC_TYPES][2] = {
    [TC_K] = {{-270, 0, N(k_neg), k_neg, NULL}, {0, 1372, N(k_pos), k_pos, k_gauss}},
    [TC_J] = {{-210, 760, N(j_low), j_low, NULL}, {760, 1200, N(j_high), j_high, NULL}},
    [TC_T] = {{-270, 0, N(t_neg), t_neg, NULL}, {0, 400, N(t_pos), t_pos, NULL}},
    [TC_E] = {{-270, 0, N(e_neg), e_neg, NULL}, {0, 1000, N(e_pos), e_pos, NULL}},
};

const char *tc_type_name(enum tc_type t) {
    static const char *const names[TC_TYPES] = {"K", "J", "T", "E"};
    return t < TC_TYPES ? names[t] : "?";
}

double tc_exp(double x) {
    if (x < -700) return 0;
    if (x > 700) x = 700;
    const double ln2 = 0.69314718055994531;
    int k = (int)(x / ln2 + (x < 0 ? -0.5 : 0.5));
    double r = x - k * ln2, term = 1, sum = 1;  // |r| <= 0.35: 13 terms are exact to double precision
    for (int i = 1; i <= 13; i++) {
        term *= r / i;
        sum += term;
    }
    uint64_t bits = (uint64_t)(k + 1023) << 52;  // 2^k
    double p;
    memcpy(&p, &bits, sizeof p);
    return sum * p;
}

static const struct seg *segment(enum tc_type t, double c) {
    return c < segs[t][0].hi ? &segs[t][0] : &segs[t][1];
}

// E and dE/dT in the segment holding c
static double eval(const struct seg *s, double c, double *slope) {
    double v = 0, d = 0;
    for (uint8_t i = 0; i < s->n; i++) {  // Horner, derivative alongside
        d = d * c + v;
        v = v * c + s->c[i];
    }
    if (s->gauss) {
        double u = c - s->gauss[2], g = s->gauss[0] * tc_exp(s->gauss[1] * u * u);
        v += g;
        d += g * 2 * s->gauss[1] * u;
    }
    if (slope) *slope = d;
    return v;
}

bool tc_range_c(enum tc_type t, double *lo, double *hi) {
    if (t >= TC_TYPES) return false;
    if (lo) *lo = segs[t][0].lo;
    if (hi) *hi = segs[t][1].hi;
    return true;
}

double tc_emf_mv(enum tc_type t, double c) {
    if (t >= TC_TYPES) return 0;
    if (c < segs[t][0].lo) c = segs[t][0].lo;
    if (c > segs[t][1].hi) c = segs[t][1].hi;
    return eval(segment(t, c), c, NULL);
}

bool tc_temp_c(enum tc_type t, double mv, double *c) {
    double lo, hi;
    if (!tc_range_c(t, &lo, &hi) || mv != mv) return false;
    double emf_lo = tc_emf_mv(t, lo), emf_hi = tc_emf_mv(t, hi);
    if (mv < emf_lo - 0.001 || mv > emf_hi + 0.001) return false;  // 1 uV of slack: the tables round to that
    mv = mv < emf_lo ? emf_lo : mv > emf_hi ? emf_hi : mv;
    double x = mv / 0.04;  // about 40 uV a degree to start from
    x = x < lo ? lo : x > hi ? hi : x;
    for (int i = 0; i < 60; i++) {  // Newton, falling back on halving the bracket where the slope is flat or wild
        double d, f = eval(segment(t, x), x, &d) - mv;
        if (d > 1e-4 && f / d < 1e-7 && f / d > -1e-7) break;
        if (f > 0) hi = x;
        else lo = x;
        double nx = d > 1e-4 ? x - f / d : (lo + hi) / 2;
        if (nx <= lo || nx >= hi) nx = (lo + hi) / 2;
        double step = nx > x ? nx - x : x - nx;
        x = nx;
        if (step < 1e-6) break;
    }
    *c = x;
    return true;
}
