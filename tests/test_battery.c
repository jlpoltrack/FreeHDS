// Host test for battery.c's pure helpers: counts to mV (measured scale) and mV to percent.
#include <stdio.h>

#include "battery.h"

static int fails;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                              \
        }                                                         \
    } while (0)

int main(void) {
    CHECK(battery_counts_to_mv(3488) == 4165);  // measured 4.166 V off the charger (bring-up notes)
    CHECK(battery_counts_to_mv(3481) == 4156);  // measured 4.158 V
    CHECK(battery_counts_to_mv(0) == 0);
    CHECK(battery_mv_to_percent(3000) == 0);
    CHECK(battery_mv_to_percent(3300) == 0);
    CHECK(battery_mv_to_percent(4180) == 100);
    CHECK(battery_mv_to_percent(4300) == 100);
    CHECK(battery_mv_to_percent(3800) == 50);
    CHECK(battery_mv_to_percent(3850) == 57);
    int prev = 0;
    for (int mv = 3000; mv <= 4300; mv++) {  // monotonic, within 0-100
        int p = battery_mv_to_percent(mv);
        CHECK(p >= prev && p <= 100);
        prev = p;
    }
    printf("battery: %s\n", fails ? "FAILED" : "ok");
    return fails ? 1 : 0;
}
