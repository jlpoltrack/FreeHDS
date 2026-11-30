// autoset.c on scope.c with a fake FPGA that reports a synthetic signal through the measurement registers (max, min,
// periods, span) from the channel's V/div, position and the timebase the scope runs: what Auto Setup decides, how
// long it takes, what it does with no signal, with a frequency it cannot measure, and when cancelled.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "autoset.h"
#include "scope_keys.h"

uint8_t rec_image[0x674];
static uint16_t regs[256];
static int failures, checks;

#define CHECK(cond, ...)                           \
    do {                                           \
        checks++;                                  \
        if (!(cond)) {                             \
            failures++;                            \
            printf("%s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                   \
            printf("\n");                          \
        }                                          \
    } while (0)

// The signal on each channel: peak-peak and offset in volts at the probe tip, one frequency
static struct {
    double hz, vpp[2], off[2];
} sig;

static int clamp127(double v) { return v > 127 ? 127 : v < -127 ? -127 : (int)(v < 0 ? v - 0.5 : v + 0.5); }

void fpga_write(uint8_t index, uint16_t value) { regs[index] = value; }
uint16_t fpga_read(uint8_t index) {
    if (index == 0x3B || index == 0x4E) return 1;
    int k = index == 0x62 || index == 0x63 || index == 0xD4 || index == 0xDE ? 0
            : index == 0x65 || index == 0x66 || index == 0xD5 || index == 0xDF ? 1 : -1;
    if (k < 0) return 0;
    struct scope_channel c;
    scope_channel(k + 1, &c);
    double counts_per_v = 25.0 / ((double)scope_range_mv(c.range) * c.probe / 1000.0);
    double hi = (sig.off[k] + sig.vpp[k] / 2) * counts_per_v + c.pos, lo = (sig.off[k] - sig.vpp[k] / 2) * counts_per_v + c.pos;
    if (index == 0x62 || index == 0x65) return (uint16_t)(int16_t)clamp127(hi);
    if (index == 0x63 || index == 0x66) return (uint16_t)(int16_t)clamp127(lo);
    unsigned tb = scope_timebase_applied();
    int periods = (int)(12.0 * (double)scope_timebase_ns(tb) * 1e-9 * sig.hz);
    if (sig.vpp[k] <= 0 || periods < 1) return 0;
    if (index == 0xD4 || index == 0xD5) return (uint16_t)periods;
    return (uint16_t)(int)(periods * scope_timebase_rate_hz(tb) / sig.hz);  // samples in them
}
uint32_t board_millis(void) {
    static uint32_t t;
    return t++;
}
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

enum { TB_1US = 7, TB_2US = 8, TB_200US = 14, TB_1MS = 16, TB_5MS = 18, TB_10MS = 19, TB_50MS = 21, TB_100MS = 22 };

static char toast[48];
static uint32_t t_end;

// Starts Auto Setup at 1 ms, CH1 1 V/div, and polls every 20 ms until it finishes; false if it never did
static bool run(uint32_t limit_ms, int cancel_after_ms) {
    uint32_t t = 100000;
    autoset_start(t);
    for (uint32_t t0 = t; t - t0 <= limit_ms; t += 20) {
        if (cancel_after_ms >= 0 && t - t0 >= (uint32_t)cancel_after_ms) {
            autoset_cancel();
            t_end = t - t0;
            return true;
        }
        if (autoset_poll(t, toast, sizeof toast)) {
            t_end = t - t0;
            return true;
        }
    }
    return false;
}

static void fresh(double hz, double vpp1, double off1, double vpp2, double off2, bool ch2) {
    scope_init();  // 1 ms, CH1 1 V/div DC, level 480 mV, Auto
    sk_init();
    scope_set_display(2, ch2);
    scope_set_range_ch(1, 6);
    scope_set_timebase(TB_1MS);
    sig.hz = hz;
    sig.vpp[0] = vpp1;
    sig.off[0] = off1;
    sig.vpp[1] = vpp2;
    sig.off[1] = off2;
}

static int range_of(int ch) {
    struct scope_channel c;
    scope_channel(ch, &c);
    return c.range;
}
static unsigned tb_of(void) {
    struct scope_info si;
    scope_info(&si);
    return si.timebase;
}

static void test_decisions(void) {
    scope_init();
    CHECK(autoset_pick_range(2, 1, 1) == 5, "2 Vpp: 500 mV/div (4 div)");
    CHECK(autoset_pick_range(3.3, 3.3, 1) == 6, "0-3.3 V: 1 V/div: its top fits the screen");
    CHECK(autoset_pick_range(40, 20, 1) == 9, "40 Vpp: 10 V/div");
    CHECK(autoset_pick_range(400, 200, 1) == 9, "more than the range: the largest");
    CHECK(autoset_pick_range(0.05, 0.02, 1) == 5, "small: the lowest settable, 500 mV (no relays)");
    CHECK(autoset_pick_range(20, 10, 10) == 5, "10X probe: 2 V/div at the tip is 200 mV at the BNC, so 500 mV");
    CHECK(autoset_pick_range(12, 12, 1) == 8, "0-12 V: 5 V/div, its top (2.4 div) fits");
    CHECK(autoset_pick_timebase(1000, TB_1MS) == TB_200US, "1 kHz: 2.5 periods in 12 div = 208 us/div: 200 us");
    CHECK(autoset_pick_timebase(1e5, TB_1MS) == TB_2US, "100 kHz: 2 us");
    CHECK(autoset_pick_timebase(5, TB_1MS) == TB_50MS, "5 Hz: 50 ms");
    CHECK(autoset_pick_timebase(659, 15) == 15 && autoset_pick_timebase(659, 14) == 14,
          "between two steps the current one stays");
    CHECK(autoset_pick_timebase(1000, TB_200US) == TB_200US, "already right");
}

static void test_simple(void) {
    fresh(1000, 2, 0, 0, 0, false);
    CHECK(run(10000, -1), "finishes");
    CHECK(!autoset_active(), "no longer active");
    CHECK(range_of(1) == 5 && tb_of() == TB_200US, "1 kHz 2 Vpp: 500 mV, 200 us (%d, %u)", range_of(1), tb_of());
    struct scope_trigger tr;
    scope_trigger(&tr);
    CHECK(tr.source == 1 && tr.sweep == SCOPE_SWEEP_AUTO && scope_trigger_mv() >= -20 && scope_trigger_mv() <= 20,
          "trigger on CH1, Auto, level mid: %d mV", scope_trigger_mv());
    CHECK(strstr(toast, "Auto CH1 500mV") && strstr(toast, "200") && strstr(toast, "1kHz"), "toast: %s", toast);
    CHECK(t_end < 2500, "stable signal: two or three rounds, %u ms", (unsigned)t_end);

    fresh(1e5, 3.3, 1.65, 0, 0, false);  // a logic square wave: its top must fit
    CHECK(run(10000, -1) && range_of(1) == 6 && tb_of() == TB_2US, "100 kHz 0-3.3 V: 1 V, 2 us (%d, %u)", range_of(1), tb_of());
    CHECK(scope_trigger_mv() >= 1600 && scope_trigger_mv() <= 1700, "level in the middle: %d mV", scope_trigger_mv());
}

static void test_two_channels(void) {
    fresh(1000, 1, 0, 4, 0.5, true);  // CH2 boots at 100 mV/div: unsettable, so it clips first
    CHECK(run(10000, -1), "finishes");
    CHECK(range_of(1) == 5 && range_of(2) == 6, "CH1 500 mV, CH2 1 V (%d, %d)", range_of(1), range_of(2));
    struct scope_trigger tr;
    scope_trigger(&tr);
    CHECK(tr.source == 2 && strstr(toast, "CH2"), "the larger channel triggers: %d (%s)", tr.source, toast);
    CHECK(scope_trigger_mv() >= 460 && scope_trigger_mv() <= 540, "its middle, 0.5 V: %d mV", scope_trigger_mv());
}

static void test_clipped_and_slow(void) {
    fresh(50, 40, 0, 0, 0, false);  // far too big at 1 V/div, and too slow for 1 ms/div
    CHECK(run(15000, -1), "finishes");
    CHECK(range_of(1) == 9 && tb_of() == TB_5MS, "50 Hz 40 Vpp: 10 V, 5 ms (%d, %u)", range_of(1), tb_of());
    CHECK(t_end < 6000, "%u ms", (unsigned)t_end);

    fresh(5, 2, 0, 0, 0, false);  // needs the ladder up to 100 ms before a frequency shows
    CHECK(run(15000, -1) && range_of(1) == 5 && tb_of() == TB_50MS, "5 Hz: 50 ms (%u, %s)", tb_of(), toast);
    CHECK(t_end < 12000, "within the timeout: %u ms", (unsigned)t_end);
}

static void test_no_signal(void) {
    fresh(1000, 0, 0, 0, 0, false);
    int lv0 = scope_trigger_mv();
    CHECK(run(10000, -1), "finishes");
    CHECK(strstr(toast, "no signal") && range_of(1) == 6 && tb_of() == TB_1MS, "settings as they were (%s, %d, %u)", toast,
          range_of(1), tb_of());
    struct scope_trigger tr;
    scope_trigger(&tr);
    CHECK(tr.sweep == SCOPE_SWEEP_AUTO && scope_trigger_mv() == lv0, "trigger as it was: %d", scope_trigger_mv());

    fresh(1000, 0.02, 0, 0, 0, false);  // under 3 counts at 1 V/div (0.5 count): no signal either
    CHECK(run(10000, -1) && strstr(toast, "no signal"), "a hair of noise: %s", toast);
}

static void test_unmeasurable_frequency(void) {
    fresh(0.5, 2, 0, 0, 0, false);  // below the 2 Hz the measurement reports
    CHECK(run(AUTOSET_TIMEOUT_MS, -1), "finishes within the timeout");
    CHECK(t_end < AUTOSET_TIMEOUT_MS, "%u ms", (unsigned)t_end);
    CHECK(range_of(1) == 5 && tb_of() == TB_1MS && strstr(toast, "CH1") && !strstr(toast, "Hz"),
          "V/div set, timebase back where it was, no frequency (%d, %u, %s)", range_of(1), tb_of(), toast);
}

static void test_cancel(void) {
    fresh(50, 40, 0, 0, 0, false);
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    CHECK(run(15000, 700), "cancelled while it was still working");
    CHECK(!autoset_active(), "not active");
    CHECK(range_of(1) == 6 && tb_of() == TB_1MS, "ranges and timebase restored (%d, %u)", range_of(1), tb_of());
    struct scope_trigger tr;
    scope_trigger(&tr);
    CHECK(tr.sweep == SCOPE_SWEEP_NORMAL, "sweep restored");
    CHECK(!autoset_poll(1, toast, sizeof toast), "nothing more to do");

    fresh(1000, 2, 0, 0, 0, false);
    autoset_start(0);
    CHECK(autoset_active() && autoset_progress() == 0, "starts at 0");
    autoset_poll(150, toast, sizeof toast);
    CHECK(autoset_progress() > 100 && autoset_progress() <= 950, "progress moves: %d", autoset_progress());
    autoset_cancel();
}

int main(void) {
    test_decisions();
    test_simple();
    test_two_channels();
    test_clipped_and_slow();
    test_no_signal();
    test_unmeasurable_frequency();
    test_cancel();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
