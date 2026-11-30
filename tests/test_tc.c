// Host test of src/tc.c: the ITS-90 reference functions against NIST SRD 60 table points (three decimals in mV),
// the inverse, and the library-free exp().
#include <math.h>
#include <stdio.h>

#include "tc.h"

static int failures, checks;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

struct pt {
    double c, mv;
};

// NIST ITS-90 tables (degC, mV)
static const struct pt table_k[] = {{-270, -6.458}, {-200, -5.891}, {-100, -3.554}, {-50, -1.889}, {-10, -0.392},
                                    {0, 0.000}, {20, 0.798}, {25, 1.000}, {30, 1.203}, {100, 4.096}, {200, 8.138},
                                    {300, 12.209}, {400, 16.397}, {500, 20.644}, {600, 24.905}, {700, 29.129},
                                    {800, 33.275}, {900, 37.326}, {1000, 41.276}, {1100, 45.119}, {1200, 48.838},
                                    {1300, 52.410}, {1372, 54.886}};
static const struct pt table_j[] = {{-210, -8.095}, {-200, -7.890}, {-100, -4.633}, {0, 0.000}, {20, 1.019},
                                    {25, 1.277}, {100, 5.269}, {200, 10.779}, {300, 16.327}, {400, 21.848},
                                    {500, 27.393}, {600, 33.102}, {700, 39.132}, {760, 42.919}, {800, 45.494},
                                    {1000, 57.953}, {1200, 69.553}};
static const struct pt table_t[] = {{-270, -6.258}, {-200, -5.603}, {-100, -3.379}, {-50, -1.819}, {0, 0.000},
                                    {20, 0.790}, {25, 0.992}, {100, 4.279}, {200, 9.288}, {300, 14.862},
                                    {400, 20.872}};
static const struct pt table_e[] = {{-270, -9.835}, {-200, -8.825}, {-100, -5.237}, {0, 0.000}, {20, 1.192},
                                    {25, 1.495}, {100, 6.319}, {200, 13.421}, {300, 21.036}, {500, 37.005},
                                    {800, 61.017}, {1000, 76.373}};

static void table(enum tc_type t, const struct pt *p, int n) {
    for (int i = 0; i < n; i++) {
        double mv = tc_emf_mv(t, p[i].c), back;
        if (fabs(mv - p[i].mv) > 0.0006) printf("%s %g degC: %.4f mV, table %.3f\n", tc_type_name(t), p[i].c, mv, p[i].mv);
        CHECK(fabs(mv - p[i].mv) <= 0.0006);  // the tables are rounded to 1 uV
        // the table's own mV back to a temperature: 0.05 degC is 2 uV at 40 uV/degC, and the table rounds to 0.5
        if (p[i].c <= -250) continue;  // the slope vanishes there: a table's rounding is whole degrees
        bool ok = tc_temp_c(t, p[i].mv, &back);
        if (!ok || fabs(back - p[i].c) > 0.05) printf("%s %.3f mV: %.4f degC, table %g\n", tc_type_name(t), p[i].mv, back, p[i].c);
        CHECK(ok && fabs(back - p[i].c) <= 0.05);
    }
}

static void test_tables(void) {
    table(TC_K, table_k, sizeof table_k / sizeof table_k[0]);
    table(TC_J, table_j, sizeof table_j / sizeof table_j[0]);
    table(TC_T, table_t, sizeof table_t / sizeof table_t[0]);
    table(TC_E, table_e, sizeof table_e / sizeof table_e[0]);
}

// Forward then inverse over each type's whole range, every 0.5 degC (and across J's 760 degC junction)
static void test_roundtrip(void) {
    for (int t = 0; t < TC_TYPES; t++) {
        double lo, hi, worst = 0;
        CHECK(tc_range_c((enum tc_type)t, &lo, &hi));
        for (double c = lo + 1; c <= hi; c += 0.5) {  // below -270 + 1 the slope vanishes: not a use case
            double back;
            if (!tc_temp_c((enum tc_type)t, tc_emf_mv((enum tc_type)t, c), &back)) {
                CHECK(!"inverse failed");
                continue;
            }
            double e = fabs(back - c);
            if (c > -250 && e > worst) worst = e;
            if (c > -250) CHECK(e < 1e-3);
        }
        printf("%s: worst round trip %.2e degC\n", tc_type_name((enum tc_type)t), worst);
    }
}

static void test_limits(void) {
    double c = 123;
    CHECK(!tc_temp_c(TC_K, 54.9, &c) && c == 123);  // above 1372 degC
    CHECK(!tc_temp_c(TC_K, -6.5, &c));
    CHECK(!tc_temp_c(TC_T, 20.9, &c) && tc_temp_c(TC_T, 20.8, &c));
    CHECK(!tc_temp_c(TC_K, nan(""), &c));
    CHECK(!tc_temp_c(TC_TYPES, 1, &c) && !tc_range_c(TC_TYPES, 0, 0));
    CHECK(tc_emf_mv(TC_K, 5000) == tc_emf_mv(TC_K, 1372));  // clamped
    CHECK(tc_emf_mv(TC_K, -500) == tc_emf_mv(TC_K, -270));
    CHECK(tc_emf_mv(TC_TYPES, 25) == 0);
    CHECK(tc_temp_c(TC_K, 0, &c) && fabs(c) < 1e-6);
    CHECK(tc_temp_c(TC_K, 1.0, &c) && fabs(c - 24.99) < 0.05);
    CHECK(tc_type_name(TC_TYPES)[0] == '?');
}

static void test_exp(void) {
    for (double x = -700; x <= 20; x += 0.37) {
        double e = exp(x), g = tc_exp(x);
        CHECK(fabs(g - e) <= 1e-12 * e);
    }
    CHECK(tc_exp(-701) == 0 && tc_exp(0) == 1);
}

int main(void) {
    test_tables();
    test_roundtrip();
    test_limits();
    test_exp();
    printf("tc: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
