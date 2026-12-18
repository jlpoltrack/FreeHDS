// Host test of the scope backend's choice (scope_hw.c): ours only for ID0 FH, ID1 DS and READY 1, read in that order
// first in scope_init; anything else gets stock's backend and its boot setup.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "scope.h"
#include "scope_hw.h"

uint8_t rec_image[0x674];  // zeroed: scope.c's fallbacks
static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

static uint16_t ids[3];  // what 00, 04 and 49 answer
static uint8_t reads[4];
static uint32_t nreads, nwrites, first_writes[2];
static bool logged_ours;

uint32_t board_millis(void) {
    static uint32_t t;
    return t++;
}
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { logged_ours = logged_ours || strstr(fmt, "FreeHDS gateware") != NULL; }

void fpga_write(uint8_t r, uint16_t v) {
    if (nwrites < 2) first_writes[nwrites] = (uint32_t)r << 16 | v;
    nwrites++;
}

uint16_t fpga_read(uint8_t r) {
    if (nreads < sizeof reads) reads[nreads] = r;
    nreads++;
    return r == 0x00 ? ids[0] : r == 0x04 ? ids[1] : r == 0x49 ? ids[2] : r == 0x3B || r == 0x4E ? 1 : 0;
}

int main(void) {
    static const uint16_t others[][3] = {{0, 0, 1}, {0xFFFF, 0xFFFF, 0xFFFF}, {0x4453, 0x4648, 1}, {0x4648, 0, 1},
                                         {0, 0x4453, 1}, {0x4648, 0x4454, 1}, {0x4649, 0x4453, 1},
                                         {0x4648, 0x4648, 1}, {0x4648, 0x4453, 0}, {0x4648, 0x4453, 0x4453}};
    CHECK(scope_hw_ours(0x4648, 0x4453, 1));
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
        CHECK(!scope_hw_ours(others[i][0], others[i][1], others[i][2]));
    }
    CHECK(scope_hw == &scope_hw_stock);  // before the choice too: calls before scope_init

    ids[0] = 0x4648;  // our IDs but READY 0: stock's boot
    ids[1] = 0x4453;
    scope_init();
    CHECK(nreads >= 3 && reads[0] == 0x00 && reads[1] == 0x04 && reads[2] == 0x49);
    CHECK(scope_hw == &scope_hw_stock && !logged_ours);
    uint32_t n;
    scope_trace(&n);
    CHECK(n == 220 && nwrites == 220 && first_writes[0] == 0xB80001 && first_writes[1] == 0xF80001);

    ids[2] = 1;  // all three: ours (its boot on the model: test_gw_scope.c)
    nreads = 0;
    scope_hw_choose();
    CHECK(nreads == 3 && reads[0] == 0x00 && reads[1] == 0x04 && reads[2] == 0x49);
    CHECK(scope_hw == &scope_hw_fh && logged_ours);

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
