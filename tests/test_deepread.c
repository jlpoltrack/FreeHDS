// Host test of src/deepread.c on a fake FPGA and fake scope.c: stock's register sequence (08023F00), the
// discarded reads per block, timeouts, and the stop/restart around a two-channel read.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "deepread.h"
#include "fpga.h"
#include "scope.h"

static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

// --- fakes ---------------------------------------------------------------------------------------------

static uint32_t now_ms;
uint32_t board_millis(void) { return now_ms++; }  // every poll costs 1 ms
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("  (log)\n");
}

static bool running = true, waiting, never_4e, never_3b;
static unsigned restores, runs, stops;
void scope_window(struct scope_window *w) { *w = (struct scope_window){852, 20, 300, 500000, 8000, false}; }
bool scope_redraw_needed(void) { return !running || waiting; }
void scope_deep_restore(void) { restores++; }
void scope_info(struct scope_info *s) {
    memset(s, 0, sizeof *s);
    s->running = running;
}
void scope_run(bool run) {
    running = run;
    if (run) runs++;
    else stops++;
}

static uint16_t regs[256];
static uint32_t writes[64], nwrites;
static uint32_t stream[2];  // next value index of 0x4B, 0x4C

void fpga_write(uint8_t r, uint16_t v) {
    regs[r] = v;
    if (nwrites < 64) writes[nwrites++] = (uint32_t)r << 16 | v;
    if (r == 0x3A) stream[0] = stream[1] = 0;  // a readout starts the streams at the record's start
}

uint16_t fpga_read(uint8_t r) {
    switch (r) {
    case 0x4E: return !never_4e && regs[0x39] == 1;
    case 0x3B: return !never_3b && regs[0x3A] == 1;
    case 0x3E: return !running;
    case 0x4B:
    case 0x4C: {
        uint32_t k = stream[r - 0x4B]++;
        return (uint16_t)(0xFF00 | (uint8_t)(k * 7 + (r == 0x4C ? 100 : 0)));  // high byte ignored
    }
    default: return 0;
    }
}

static int8_t value(int ch, uint32_t k) { return (int8_t)(uint8_t)(k * 7 + (ch == 2 ? 100 : 0)); }

static void reset(void) {
    memset(regs, 0, sizeof regs);
    nwrites = 0;
    restores = runs = stops = 0;
    never_4e = never_3b = waiting = false;
}

static int8_t out[DEEP_LEN];

static void test_sequence(void) {
    reset();
    running = true;
    CHECK(deep_read(1, out, DEEP_LEN) == (int)DEEP_LEN);
    // Running: stopped for the read (so 11 = 1 as when stopped), restarted after. 39 = 1, window 22-25,
    // 11 = 1, 3A = 1; after the blocks 39 = 0, 4D = 1
    static const uint32_t want[] = {0x390001, 0x220000, 0x230000, 0x1C0000, 0x1D0000, 0x1E0001, 0x1F0000,
                                    0x201F40, 0x210000, 0x250001, 0x110001, 0x3A0001, 0x390000, 0x4D0001};
    CHECK(nwrites == sizeof want / sizeof want[0] && memcmp(writes, want, sizeof want) == 0);
    CHECK(restores == 1 && stops == 1 && runs == 1 && running);
    // Two discarded reads before each block of 600: value i is stream index i + 2 * (i / 600 + 1)
    bool ok = true;
    for (uint32_t i = 0; i < DEEP_LEN; i++) ok = ok && out[i] == value(1, i + 2 * (i / DEEP_BLOCK + 1));
    CHECK(ok);

    // Stopped (or waiting): 11 = 1 after the window, before 3A
    reset();
    running = false;
    CHECK(deep_read(2, out, 100) == 100);
    CHECK(writes[9] == 0x250001 && writes[10] == 0x110001 && writes[11] == 0x3A0001);
    CHECK(out[0] == value(2, 2) && out[99] == value(2, 101));

    // One block for the whole record: only 2 values lost at its start
    reset();
    CHECK(deep_set_block(DEEP_LEN) && !deep_set_block(0) && !deep_set_block(DEEP_LEN + 1));
    CHECK(deep_read(1, out, DEEP_LEN) == (int)DEEP_LEN && out[7999] == value(1, 8001));
    deep_set_block(DEEP_BLOCK);
}

static void test_timeouts(void) {
    reset();
    never_4e = true;
    CHECK(deep_read(1, out, 10) == -1);
    CHECK(writes[0] == 0x390001 && writes[1] == 0x390000 && writes[2] == 0x4D0001 && nwrites == 3 && restores == 1);
    reset();
    never_3b = true;
    CHECK(deep_read(1, out, 10) == -1 && writes[nwrites - 1] == 0x4D0001 && restores == 1);
    struct deep_info i;
    deep_info(&i);
    CHECK(i.timeouts == 2 && i.ready_wait_ms >= DEEP_TIMEOUT_MS);
}

static void test_hold(void) {
    reset();
    running = true;
    bool held = deep_hold();
    CHECK(held && stops == 1 && !running);
    deep_resume(held);
    CHECK(runs == 1 && running);
    running = false;
    reset();
    held = deep_hold();
    CHECK(!held && stops == 0);
    deep_resume(held);
    CHECK(runs == 0 && !running);
}

int main(void) {
    test_sequence();
    test_timeouts();
    test_hold();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
