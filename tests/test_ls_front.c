// The HDS2202S's front end: scope.c and scope_hw_fh.c on a fake of its gateware's registers, with a made-up record,
// against what stock's firmware writes for each range of each channel (ls_stock.h). The converter is up before the first
// capture, and none runs while a gain is on its way; bandwidth limits the other way round; nothing is written where the
// gateware and the board aren't of one kind, or under stock's image.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "adc_ls.h"
#include "fpga_bench_scpi.h"
#include "fake_ls_adc.h"
#include "gwfault.h"
#ifdef LS100  // the HDS2102's board (docs/hds2102.md): the same but for the rate, the gain codes, 2 ns/div, the start
#include "ls100_stock.h"
#define MOST 2U
#define RATE 0.5e9
#define CHIPS 0U
#define NS_MIN 2U
#else
#include "ls_stock.h"
#define MOST 3U
#define RATE 1e9
#define CHIPS 8U
#define NS_MIN 1U
#endif
#include "scope.h"
#include "scope_hw.h"
#include "timebase.h"

uint8_t rec_image[0x674];
static int failures, checks;
#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed: ", __FILE__, __LINE__, #cond); \
            printf("" __VA_ARGS__);                                         \
            printf("\n");                                                   \
        }                                                                   \
    } while (0)

static struct {
    uint16_t id0, features, reg[256], low, att;
    uint32_t us, busy_until, word[2][6];  // each half's last gain words, from register 02 on
    unsigned writes, chips, starts, early, during, others;  // captures begun before the ADC was up, while a gain was on its way
    bool has_clock, running;
} g;
static uint32_t now;

static bool gain_reg(uint32_t w) {
    uint32_t r = w >> 16 & 0xFFU;
    return r == 0x02U || r == 0x05U || r == 0x08U || r == 0x0BU || r == 0x0EU || r == 0x11U;
}
void fpga_write(uint8_t r, uint16_t v) {
    g.writes++;
    g.reg[r] = v;
    if (r == 0x58) g.low = v;
    if (r == 0x59) {
        uint32_t w = (uint32_t)v << 16 | g.low, *to = g.word[w >> 24 & 1U];
        if (gain_reg(w)) memmove(to, to + 1, 5 * sizeof *to), to[5] = w;
        ls_adc_word(w);
        g.busy_until = g.us + 83U;
    }
    if (r == 0x5A) g.busy_until = g.us + 109U;
    if (r == 0x60) g.att = (uint16_t)((g.att & ~(v >> 8 & 3U)) | (v & v >> 8 & 3U));
    if (r == 0x10 && v == 1) {
        g.starts++, g.running = true;
        g.early += adc_ls_state() != ADC_LS_ON;
        g.during += adc_ls_busy();
    }
    if (r == 0x10 && v == 2) g.running = false;
    g.chips += r == 0x5A;
    if ((r == 0x50 && v != 0 && v != 1 && v != 3) || (r == 0x53 && v != 6 && v != 1 && v != 0) || (r == 0x51 && v)) g.others++;
}
uint16_t fpga_read(uint8_t r) {
    g.us++;
    switch (r) {
        case 0x00: return g.id0;
        case 0x04: return SCOPE_HW_ID1_IS;
        case 0x05: case 0x49: return 1;
        case 0x08: return 3;
        case 0x09: return g.reg[0x09];
        case 0x0F: return g.features;
        case 0x1A: return g.running ? 3 : 0;  // armed: no record comes
        case 0x53: return (uint16_t)(g.us < g.busy_until ? 0x8000U : 0U);
        case 0x50: return (uint16_t)((g.reg[0x50] & 3U) | (g.has_clock && (g.reg[0x50] & 1U) ? 0x30U : 0U) |
                                     (g.has_clock && (g.reg[0x50] & 2U) ? 0xC0U : 0U));
        case 0x52: return ls_adc_live();
        case 0x60: return g.att;
        default: return r >= 0x60 && r < 0x70 ? g.reg[r] : 0;
    }
}
uint32_t board_millis(void) {  // a loop that waits for the time to pass gets it
    static uint32_t asked, at;
    if (at != now) at = now, asked = 0;
    if (++asked > 20000U) now++;
    return now;
}
void board_watchdog_feed(void) {}
void trigout_relocked(void) {}
static char logged[4000];
void log_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t k = strlen(logged);
    vsnprintf(logged + k, sizeof logged - k, fmt, ap);
    va_end(ap);
}

static void run(unsigned ms) {
    while (ms--) {
        for (int i = 0; i < 4; i++) g.us += 250U, scope_poll();
        now++;
    }
}
static void boot(const uint8_t *rec, uint16_t id0, uint16_t features) {
    memset(&g, 0, sizeof g);
    logged[0] = 0;
    g.id0 = id0, g.features = features, g.has_clock = true;
    memcpy(rec_image, rec, sizeof rec_image);
    scope_init();
    scope_settled();
}
static const uint16_t OURS = SCOPE_HW_ID0_IS, LS = SCOPE_HW_FEATURES_LS;

static void test_start(void) {
    boot(stock_record, OURS, LS);
    run(400);
    CHECK(g.starts == 0 && adc_ls_state() == ADC_LS_STARTING, "%u starts", g.starts);
    run(800);
    CHECK(adc_ls_state() == ADC_LS_ON && g.starts > 0 && !g.early && !g.during, "state %d, %u starts, %u early, %u during",
          adc_ls_state(), g.starts, g.early, g.during);
    CHECK(g.others == 0, "%u writes of the other boards' ADC", g.others);
    CHECK(g.reg[0x64] == 1024 && g.reg[0x65] == 1024, "gain trims %04X %04X", g.reg[0x64], g.reg[0x65]);
    struct scope_info i;
    scope_info(&i);
    CHECK(i.fallbacks == 0, "fallbacks %X: %s", i.fallbacks, logged);
}

static void test_ranges(void) {
    unsigned bad = 0;
    CHECK(scope_set_display(2, true) && scope_set_pos(1, 0) && scope_set_pos(2, 0), "both channels on, in the middle");
    for (unsigned k = 0; k < sizeof stock_range / sizeof stock_range[0]; k++) {
        int ch = stock_range[k].ch;
        unsigned r = stock_range[k].range, starts = g.starts;
        CHECK(scope_set_range_ch(ch, (int)r), "CH%d range %u", ch, r);
        run(300);
        uint16_t att = (uint16_t)(g.att >> (ch - 1) & 1U), gain = (uint16_t)(g.reg[0x61] >> 3 * (ch - 1) & 7U);
        uint16_t want_att = (uint16_t)(stock_range[k].att >> (2 - ch) & 1U);  // stock's bits the other way round: its pins
        uint16_t want_gain = (uint16_t)(stock_range[k].gain >> 3 * (2 - ch) & 7U);
        bool same = memcmp(g.word[ch == 1], stock_range[k].adc, sizeof stock_range[k].adc) == 0;
        bool ok = att == want_att && gain == want_gain && g.reg[0x61 + ch] == stock_range[k].pos && same;
        if (!ok) printf("CH%d range %u: attenuator %u for %u, gain %u for %u, position %04X for %04X, ADC %07X for %07X\n", ch, r,
                        att, want_att, gain, want_gain, g.reg[0x61 + ch], stock_range[k].pos, g.word[ch == 1][5], stock_range[k].adc[5]);
        bad += !ok;
        CHECK(g.running && g.starts > starts, "CH%d range %u: a capture follows", ch, r);
    }
    CHECK(bad == 0, "%u of 20 ranges differ from stock's", bad);
    CHECK(!g.early && !g.during && !g.others, "%u captures without the ADC, %u with a gain on its way", g.early, g.during);
}

// CH2 off: its half still has its own gain, position and coupling, as neither lane is ever the other's
static void test_one(void) {
    CHECK(scope_set_range_ch(1, 0) && scope_set_range_ch(2, 4), "ranges");
    run(300);
    uint32_t b[6];
    memcpy(b, g.word[0], sizeof b);
    uint16_t lines = g.reg[0x61], pos = g.reg[0x63];
    CHECK(scope_set_display(2, false), "CH2 off");
    run(50);
    CHECK(!memcmp(b, g.word[0], sizeof b) && g.reg[0x61] == lines && g.reg[0x63] == pos && g.reg[0x64] == 1024 && g.reg[0x65] == 1024,
          "lines %04X for %04X", g.reg[0x61], lines);
    CHECK(g.running, "captures go on");
}

static void test_lines(void) {
    CHECK((g.reg[0x61] >> 12) == 3 && (g.reg[0x61] >> 8 & 15U) == 5, "DC, not limited: %04X", g.reg[0x61]);
    scope_set_bwl(1, true);
    CHECK((g.reg[0x61] >> 12) == 2, "CH1 limited: %04X", g.reg[0x61]);  // stock's 2E: FFFE
    scope_set_bwl(1, false), scope_set_bwl(2, true);
    CHECK((g.reg[0x61] >> 12) == 1, "CH2 limited: %04X", g.reg[0x61]);  // FFFD
    scope_set_bwl(2, false);
    scope_set_input(1, SCOPE_IN_AC);
    CHECK((g.reg[0x61] >> 8 & 15U) == 4, "CH1 AC: %04X", g.reg[0x61]);
    scope_set_input(1, SCOPE_IN_GND);
    CHECK((g.reg[0x61] >> 8 & 15U) == 6, "CH1 GND: %04X", g.reg[0x61]);
    scope_set_input(1, SCOPE_IN_DC), scope_set_input(2, SCOPE_IN_AC);
    CHECK((g.reg[0x61] >> 8 & 15U) == 1, "CH2 AC: %04X", g.reg[0x61]);
    scope_set_input(2, SCOPE_IN_GND);
    CHECK((g.reg[0x61] >> 8 & 15U) == 9, "CH2 GND: %04X", g.reg[0x61]);
    scope_set_input(2, SCOPE_IN_DC);
}

// The rate of every timebase, one and two channels, running and Single, the whole memory and a set length: 16 divisions
// fit the record, at the fastest rate they do, within what the gateware takes (acquire.v: 32 words free above 125 MSa/s,
// half the memory where captures repeat); peak only where 1 GSa/s doesn't hold it all
static void test_rates(void) {
    static const uint32_t lengths[] = {65536, 8000, 4000};
    unsigned bad = 0, cases = 0, at_1g = 0;
    for (unsigned k = 0; k < 2 * 2 * 2 * 3; k++) {
        bool two = k & 1U, single = k & 2U, peak = k & 4U;
        uint32_t depth = lengths[k / 8];
        scope_set_display(2, two);
        scope_set_sweep(single ? SCOPE_SWEEP_SINGLE : SCOPE_SWEEP_AUTO);
        scope_set_acq(peak ? SCOPE_ACQ_PEAK : SCOPE_ACQ_SAMPLE);
        CHECK(scope_set_depth(depth), "%lu values", (unsigned long)depth);
        if (depth == 65536) depth = 0;  // all of it
        for (unsigned tb = 0; tb < scope_timebase_count(); tb++) {
            scope_set_timebase(tb);
            scope_run(true);
            uint16_t mode = g.reg[0x11];
            unsigned lg = g.reg[0x2C] & 3U, per = (mode & 1U) || (mode & 4U) ? 2 : 1;  // values a unit
            uint32_t div = g.reg[0x12] | (uint32_t)g.reg[0x13] << 16, words = (uint32_t)g.reg[0x14] + g.reg[0x15];
            uint32_t len = (mode & 5U) == 4U ? words : words * per;  // two channels' peak: a word a pair, one of each
            double ns = (double)scope_timebase_ns(tb), span = 16.0 * ns, step = 8.0 * div / (1U << lg);
            uint32_t most = (mode & 0x40U) ? 32768U : single || depth ? 32768U : 16384U;
            bool roll = mode & 0x40U, fits = (double)len * step >= span * 0.99999, whole = words + (lg ? 32U : 0U) <= most;
            bool faster = false;  // a faster one would have held it too
            if (!roll && lg < MOST && !(mode & 4U)) {
                uint32_t can = (most - 32U) * per;
                can = depth && depth < can ? depth : can;
                faster = (double)can * (div == 1 ? 4.0 / (1U << lg) : 4.0) >= span;
            }
            bool known = (g.reg[0x2C] & 4U) && !(mode & 0x222U) && (lg == 0 || (div == 1 && !(mode & 0x44U)));
            double rate = scope_timebase_rate_hz(tb);
            bool rated = rate > 0.9999e9 / step && rate < 1.0001e9 / step;
            bool ok = roll ? known && lg == 0 : fits && whole && !faster && known && rated && (depth == 0 || len <= depth);
            if (peak && !(mode & 4U) && !roll) ok = ok && lg == MOST;
            ok = ok && lg <= MOST && rate < 1.0001 * RATE;
            cases++, at_1g += lg == MOST;
            if (!ok && bad++ < 12)
                printf("%s, %s%s%s, %lu asked: lg %u, DIV %lu, %lu words, mode %04X, %g ns a value (%g Sa/s told): fits %d whole %d faster %d known %d\n",
                       scope_timebase_name_of(tb), two ? "two" : "one", single ? ", Single" : "", peak ? ", peak" : "", (unsigned long)depth, lg,
                       (unsigned long)div, (unsigned long)words, mode, step, rate, fits, whole, faster, known);
        }
    }
    CHECK(bad == 0, "%u of %u setups wrong", bad, cases);
    CHECK(at_1g > 100, "%u of %u at the fastest rate", at_1g, cases);
    CHECK(scope_rate_most() == RATE, "which the bench's look at the wires asks for");
    CHECK(!scope_can_sinc() && !scope_interleaves() && !scope_set_sinc(true), "what this gateware lacks isn't offered, nor taken");
    CHECK(scope_can_selfcal(), "self calibration's zero step");
    scope_set_acq(SCOPE_ACQ_SAMPLE), scope_set_depth(65536), scope_set_sweep(SCOPE_SWEEP_AUTO);
    CHECK(scope_trig_step_ns() == 8, "the timed kinds' step");
}

// High resolution from 10 us/div: CIC2 where its window may be (3 to 2^20 - 1 clocks), past it the mean, which SCRATCH's word
// (MEAN) asks for everywhere; faster, Sample's setup
static void test_hires(bool mean) {
    unsigned bad = 0, summed = 0, slow = 0;
    CHECK(scope_can_hires() && scope_can_i2c() && scope_set_acq(SCOPE_ACQ_HRES), "offered with CIC2");
    g.reg[0x09] = mean ? 0x4D4E : 0;
    for (unsigned k = 0; k < 2 * 2 * scope_timebase_count(); k++) {
        bool two = k & 1U;
        scope_set_display(2, two);
        scope_set_sweep(k & 2U ? SCOPE_SWEEP_SINGLE : SCOPE_SWEEP_AUTO);
        scope_set_timebase(k / 4U);
        scope_run(true);
        uint16_t mode = g.reg[0x11], shift = g.reg[0x18];
        unsigned lg = g.reg[0x2C] & 3U;
        uint32_t win = (g.reg[0x12] | (uint32_t)g.reg[0x13] << 16) * (two ? 2U : 1U), words = (uint32_t)g.reg[0x14] + g.reg[0x15];
        double count = (double)win * (shift >> 8 ? win : 1) / (double)(1ULL << (shift & 63U));
        bool sums = mode & 0x20U, far = scope_timebase_ns(k / 4U) > 2000000000ULL, wants = scope_timebase_ns(k / 4U) >= 10000;
        bool ok = sums == wants && (!sums ? shift == 0 : lg == 0 && !(mode & 4U) && (shift >> 8) == (mean || far ? 0 : 1) && (win >= 3 && win < 1048576) == !far && count > (shift & 63U ? 128 : 0) && count <= 256 && words <= 32768U);
        if (sums && !(mode & 0x40U)) ok = ok && (double)words / (two ? 2 : 1) * win * 8 >= 16.0 * (double)scope_timebase_ns(k / 4U) * 0.99999;
        summed += sums, slow += far;
        if (!ok && bad++ < 12)
            printf("%s, %s: mode %04X, shift %04X, window %lu, %lu words, rate %u, %g a count\n", scope_timebase_name_of(k / 4U),
                   two ? "two" : "one", mode, shift, (unsigned long)win, (unsigned long)words, lg, count);
    }
    CHECK(bad == 0 && summed > 40 && slow >= 8, "%u setups wrong, %u of high resolution, %u too slow for CIC2", bad, summed, slow);
    g.reg[0x09] = 0;
    scope_set_acq(SCOPE_ACQ_SAMPLE), scope_set_sweep(SCOPE_SWEEP_AUTO), scope_set_display(2, true);
}

// Averages: 8000 values at the fastest rate that holds 16 divisions, never more than the half they may write, in even numbers;
// each start says how many, and whether it stops with them; none while rolling
static void test_average(void) {
    unsigned bad = 0, averaged = 0, delayed = 0;
    CHECK(scope_can_average() && scope_set_acq(SCOPE_ACQ_AVG), "offered");
    for (unsigned k = 0; k < 2 * 2 * scope_timebase_count(); k++) {
        bool two = k & 1U, single = k & 2U;
        unsigned log2n = 1U + k % 5U;
        scope_set_display(2, two);
        scope_set_sweep(single ? SCOPE_SWEEP_SINGLE : SCOPE_SWEEP_AUTO);
        scope_set_timebase(k / 4U);
        scope_set_hoff(k % 3U ? (int32_t)(k * 37U % 301U) - 150 : 40000 + (int32_t)k);  // columns; past the record too
        CHECK(scope_set_averages(log2n), "%u of them", 1U << log2n);
        scope_run(true);
        uint16_t mode = g.reg[0x11];
        if (mode & 0x40U) {
            bad += (mode & 0x200U) != 0;
            continue;
        }
        unsigned lg = g.reg[0x2C] & 3U;
        uint32_t div = g.reg[0x12] | (uint32_t)g.reg[0x13] << 16, words = (uint32_t)g.reg[0x14] + g.reg[0x15];
        double span = 16.0 * (double)scope_timebase_ns(k / 4U), holds = 8000.0 * 8 * div / (1U << lg);
        bool fastest = lg == MOST || holds / 2 < span || (div > 1 && holds * (div - 1) / div < span);
        bool ok = (mode & 0x3E7U) == (two ? 0x200U : 0x201U) && !(mode & 0x10U) == single && words == (two ? 16000U : 8000U) &&
                  !(g.reg[0x14] & 1U) && !(g.reg[0x15] & 1U) && !(g.reg[0x20] & 1U) && (lg == 0 || div == 1) && holds >= span * 0.99999 && fastest &&
                  g.reg[0x28] == (log2n | (single ? 0x100U : 0U));
        averaged++, delayed += (g.reg[0x20] | g.reg[0x21]) != 0;
        if (!ok && bad++ < 12)
            printf("%s, %s%s: mode %04X, rate %u, DIV %lu, PRE %u POST %u DELAY %u, AVG_SHIFT %04X\n", scope_timebase_name_of(k / 4U), two ? "two" : "one",
                   single ? ", Single" : "", mode, lg, (unsigned long)div, g.reg[0x14], g.reg[0x15], g.reg[0x20], g.reg[0x28]);
    }
    CHECK(bad == 0 && averaged > 60 && delayed > 20, "%u setups wrong of %u, %u with a delay", bad, averaged, delayed);
    scope_set_hoff(0), scope_set_averages(SCOPE_AVG_LOG2);
    scope_set_acq(SCOPE_ACQ_SAMPLE), scope_set_sweep(SCOPE_SWEEP_AUTO), scope_set_display(2, true);
}

// The images up to test 2 have neither CIC2, so no high resolution, nor I2C; none before averaging takes that
static void test_older(void) {
    scope_set_acq(SCOPE_ACQ_HRES);
    boot(stock_record, OURS, LS & ~(SCOPE_HW_F_CIC2 | SCOPE_HW_F_I2C));
    run(1200);
    CHECK(!scope_can_hires() && !scope_can_i2c() && scope_acq() == SCOPE_ACQ_SAMPLE, "not offered, and gone after the start");
    CHECK(!scope_set_acq(SCOPE_ACQ_HRES) && !scope_set_trig_kind(SCOPE_TK_I2C), "nor taken");
    boot(stock_record, OURS, LS);
    CHECK(scope_set_acq(SCOPE_ACQ_AVG) && scope_set_averages(4), "averaging, then an image without it loaded");
    g.features = LS & ~SCOPE_HW_F_AVERAGE, g.reg[0x28] = 0, logged[0] = 0;
    scope_restore();
    run(1200);
    CHECK(!scope_can_average() && scope_acq() == SCOPE_ACQ_SAMPLE && !scope_set_acq(SCOPE_ACQ_AVG) && !scope_set_averages(3), "gone, nor taken");
    CHECK(g.running && !(g.reg[0x11] & 0x200U) && g.reg[0x28] == 0 && strstr(logged, "an older image"), "Sample runs: mode %04X, %s", g.reg[0x11], logged);
    scope_set_averages(SCOPE_AVG_LOG2);
}

// 2 and 1 ns a division below the list's 5, as stock has on this scope; the other models end at 5
static void test_fastest(void) {
    static const char *const down[] = {"5.0ns", "2.0ns", NS_MIN == 1 ? "1.0ns" : "2.0ns", NS_MIN == 1 ? "1.0ns" : "2.0ns"};
    static const char *const up[] = {"2.0ns", "5.0ns", "10ns"};
    scope_set_timebase(1);
    for (unsigned i = 0; i < 4; i++) {
        CHECK(scope_set_timebase(scope_timebase_next(false)), "a step down");
        struct scope_info s;
        scope_info(&s);
        CHECK(strcmp(timebase_name(s.timebase), down[i]) == 0, "%s for %s", timebase_name(s.timebase), down[i]);
        scope_run(true);
        CHECK((g.reg[0x2C] & 3U) == MOST && scope_timebase_rate_hz(s.timebase) == RATE, "the fastest rate at %s", down[i]);
    }
    for (unsigned i = NS_MIN - 1U; i < 3; i++) {
        scope_set_timebase(scope_timebase_next(true));
        struct scope_info s;
        scope_info(&s);
        CHECK(strcmp(timebase_name(s.timebase), up[i]) == 0, "%s for %s", timebase_name(s.timebase), up[i]);
    }
    CHECK(scope_set_vernier(true), "fine");
    scope_set_timebase(0);
    for (unsigned i = 0; i < 6; i++) scope_set_timebase(scope_timebase_next(false));
    struct scope_info s;
    scope_info(&s);
    CHECK(timebase_ns(s.timebase) == NS_MIN, "fine steps end there too: %s", timebase_name(s.timebase));
    CHECK(scope_set_vernier(false), "off");
    boot(stock_record, OURS, LS);
}

// Its clock stops: no captures until it is back; then on their own again, with the gains sent anew
static void test_lost(void) {
    run(50);
    memset(g.word, 0, sizeof g.word);
    g.has_clock = false;
    run(20);
    CHECK(!g.running && adc_ls_state() == ADC_LS_STARTING, "a stopped clock ends the capture");
    g.has_clock = true;
    run(1000);
    CHECK(g.running && adc_ls_state() == ADC_LS_ON && !g.early && !g.during && g.word[1][5] && g.word[0][5], "and back");
    g.has_clock = false;
    run(6000);
    unsigned starts = g.starts;
    run(1000);
    CHECK(adc_ls_state() == ADC_LS_FAILED && !g.running && g.starts == starts, "none without the ADC");
}

// What a gateware and a board of different kinds get: nothing
static void test_kinds(void) {
    static uint8_t rec[0x674];
    memcpy(rec, stock_record, sizeof rec);
    boot(stock_record, OURS, 0x01FF);
    run(50);
    CHECK(g.writes == 0, "the HDS25's gateware on this board: %u writes", g.writes);
    boot(stock_record, 0x1234, 0);
    run(50);
    CHECK(g.writes == 0, "stock's image on this board: %u writes", g.writes);
    memcpy(rec + 0x3C, "HDS2-25-2S_1\0\0\0\0\0\0\0", 20);
    boot(rec, OURS, LS);
    run(50);
    CHECK(g.writes == 0, "this gateware on an HDS25S: %u writes", g.writes);
}

// A record that isn't believed: gains and positions near the middle, every range usable
static void test_fallback(void) {
    static uint8_t rec[0x674];
    memcpy(rec, stock_record, sizeof rec);
    rec[0x282] = 0xFF, rec[0x283] = 0xFF;
    boot(rec, OURS, LS);
    run(1200);
    struct scope_info i;
    scope_info(&i);
    CHECK(i.fallbacks == SCOPE_FB_RECORD, "fallbacks %X", i.fallbacks);
    for (int r = 0; r < 10; r++) {
        scope_set_range_ch(1, r), scope_set_range_ch(2, r);
        run(250);
        for (int ch = 1; ch <= 2; ch++)
            CHECK(g.reg[0x61 + ch] > 0x3900 && g.reg[0x61 + ch] < 0x3C00 && (g.word[ch == 1][0] & 0xFF80U) == 0x0600U, "CH%d range %d: %04X %07X",
                  ch, r, g.reg[0x61 + ch], g.word[ch == 1][0]);
    }
}

// Another screen for five minutes with nothing running: the converter goes off, as stock's; awake again for the scope's
// screen, and for a run started from a host meanwhile. A gain set while it sleeps is sent with the start
static void test_away(void) {
    boot(stock_record, OURS, LS);
    run(1200);
    CHECK(g.running && adc_ls_state() == ADC_LS_ON, "up");
    scope_stop_now();
    run(301000);
    CHECK(adc_ls_state() == ADC_LS_ON, "stopped on its own screen it stays on");
    scope_away();
    run(299000);
    CHECK(adc_ls_state() == ADC_LS_ON, "on for five minutes");
    g.chips = 0;
    run(2000);
    CHECK(adc_ls_state() == ADC_LS_OFF && g.chips == CHIPS && g.reg[0x50] == 0 && g.reg[0x53] == 6, "then off: %u words, %u", g.chips, g.reg[0x53]);
    unsigned starts = g.starts;
    scope_set_range_ch(1, 6);
    run(1000);
    CHECK(adc_ls_state() == ADC_LS_OFF && g.starts == starts && g.chips == CHIPS, "a setting doesn't wake it");
    scope_run(true);
    run(1200);
    CHECK(adc_ls_state() == ADC_LS_ON && g.running && !g.early && !g.during && g.word[1][0] == stock_range[6].adc[0], "a run does, with the gain set");
    run(301000);
    CHECK(adc_ls_state() == ADC_LS_ON, "nor does it sleep while one goes on");
    scope_stop_now();
    run(301000);
    CHECK(adc_ls_state() == ADC_LS_OFF, "off after it");
    scope_resume(false);
    run(1200);
    CHECK(adc_ls_state() == ADC_LS_ON && !g.running, "the scope's screen wakes it");
    scope_away();
    run(1000);
    scope_resume(true);
    g.chips = 0;
    run(1000);
    CHECK(adc_ls_state() == ADC_LS_ON && g.running && g.chips == 0, "a short visit elsewhere: nothing");
    run(301000);
    CHECK(adc_ls_state() == ADC_LS_ON && !g.others, "on the scope's screen never");
}

// The bench commands: a capture under way ends, and none begins until the converter has its words
static char answer[80];
static int ask(int (*q)(const scpi_req_t *, scpi_out_t *), const char *params) {
    scpi_out_t out = {.buf = answer, .cap = sizeof answer};
    scpi_req_t req = {.params = params};
    int r = q(&req, &out);
    answer[out.len < sizeof answer ? out.len : sizeof answer - 1U] = 0;
    return r;
}
static int tell(int (*s)(const scpi_req_t *), const char *params) {
    scpi_req_t req = {.params = params};
    return s(&req);
}
static void test_bench(void) {
    boot(stock_record, OURS, LS);
    CHECK(tell(fpga_bench_s_pattern, "ON") == SCPI_ERR_EXEC, "not before it is on");
    run(1200);
    CHECK(ask(fpga_bench_q_adc, "") == SCPI_OK && strncmp(answer, "2,0,", 4) == 0, "%s", answer);
    unsigned starts = g.starts;
    CHECK(tell(fpga_bench_s_pattern, "ON") == SCPI_OK, "the pattern");
    run(5);
    CHECK(!g.running && g.starts == starts && ask(fpga_bench_q_adc, "") == SCPI_OK && strncmp(answer, "2,1,", 4) == 0, "%s", answer);
    run(100);
    CHECK(g.running && g.starts == starts + 1U && !g.during, "then one");
    CHECK(ask(fpga_bench_q_pattern, "") == SCPI_OK && strcmp(answer, "1") == 0, "%s", answer);
    CHECK(ask(fpga_bench_q_delays, "") == SCPI_OK, "asked");
    char own[80];
    strcpy(own, answer);
    CHECK(tell(fpga_bench_s_delays, "5,64") == SCPI_ERR_ILLEGAL_VALUE && tell(fpga_bench_s_delays, "5") == SCPI_ERR_MISSING_PARAM &&
              tell(fpga_bench_s_delays, "5,41") == SCPI_OK, "the delays");
    starts = g.starts;  // new delays take a start of the converter: no capture until it is through, the pattern goes on
    run(100);
    CHECK(!g.running && g.starts == starts && adc_ls_state() == ADC_LS_STARTING, "none while it starts");
    run(1200);
    CHECK(g.running && g.starts == starts + 1U && !g.during, "one after it");
    CHECK(ask(fpga_bench_q_pattern, "") == SCPI_OK && strcmp(answer, "1") == 0, "%s", answer);
    CHECK(ask(fpga_bench_q_delays, "") == SCPI_OK && strcmp(answer, CHIPS ? "5,41,D10B,D153" : "5,41,F10B,F153") == 0, "%s", answer);
    CHECK(tell(fpga_bench_s_delays, "STOC") == SCPI_OK && tell(fpga_bench_s_delays, "STOC") == SCPI_ERR_EXEC, "stock's, once");
    run(1300);
    CHECK(ask(fpga_bench_q_delays, "") == SCPI_OK && strcmp(answer, CHIPS ? "40,40,F151,D151" : "40,40,F151,F151") == 0, "%s", answer);
    CHECK(tell(fpga_bench_s_end, "") == SCPI_OK, "ends");
    run(100);
    CHECK(!g.running && adc_ls_state() == ADC_LS_STARTING, "ours again by a start too");
    run(1200);
    CHECK(ask(fpga_bench_q_delays, "") == SCPI_OK && strcmp(answer, own) == 0 && g.running && !g.during, "%s, %s before", answer, own);
    CHECK(ask(fpga_bench_q_pattern, "") == SCPI_OK && strcmp(answer, "0") == 0, "%s", answer);
}

// The gateware lost (gwfault.c), or another image found after it: the bench's commands write nothing, whatever the converter was at
static void refused(const char *when) {
    unsigned w = g.writes;
    CHECK(tell(fpga_bench_s_delays, "5,41") == SCPI_ERR_EXEC && tell(fpga_bench_s_delays, "STOC") == SCPI_ERR_EXEC, "%s", when);
    CHECK(tell(fpga_bench_s_pattern, "ON") == SCPI_ERR_EXEC && tell(fpga_bench_s_end, "") == SCPI_OK, "%s", when);
    CHECK(ask(fpga_bench_q_adc, "") == SCPI_OK && strncmp(answer, "0,0,0,", 6) == 0, "%s: %s", when, answer);
    CHECK(g.writes == w && adc_ls_state() == ADC_LS_OFF, "%s: %u writes, 50 is %X", when, g.writes - w, g.reg[0x50]);
}
static void test_gone(void) {
    boot(stock_record, OURS, LS);
    run(1200);
    CHECK(tell(fpga_bench_s_delays, "5,41") == SCPI_OK, "a hold");
    run(1200);
    scope_down();
    refused("on");
    scope_restore();
    run(1200);
    CHECK(g.running && adc_ls_state() == ADC_LS_ON && adc_ls_delay(1) == (CHIPS ? 27U : 40U), "again, with our delays");
    g.has_clock = false;
    run(6000);
    CHECK(adc_ls_state() == ADC_LS_FAILED, "given up");
    scope_down();
    refused("given up");
    g.has_clock = true;
    scope_restore();
    run(1200);
    unsigned was, is;
    (void)scope_adc_fault(&was);
    g.id0 = 0x1234, g.features = 0;  // stock's, after a reload: no fault said it went
    scope_restore();
    refused("stock's image");
    (void)scope_adc_fault(&is);
    CHECK(was > 0 && is == was, "stops %u, then %u: told as one more", was, is);
}

// Rolling, the ring is the record, whatever is set: a new gain and the ADC's clock lost and back leave it one
static void test_roll(void) {
    boot(stock_record, OURS, LS);
    unsigned tb = scope_timebase_count() - 1U;
    scope_set_timebase(tb);
    run(1200);
    CHECK((g.reg[0x11] & 0x40U) && g.running && scope_has_record(), "rolls at %s", scope_timebase_name_of(tb));
    scope_set_range_ch(1, 7);
    run(20);
    CHECK(g.running && scope_has_record(), "with the new gain");
    run(500);
    CHECK((g.reg[0x11] & 0x40U) && g.running && scope_has_record(), "from the start again");
    g.has_clock = false;
    run(20);
    g.has_clock = true;
    run(1200);
    CHECK(adc_ls_state() == ADC_LS_ON && g.running && scope_has_record(), "after the clock");
    scope_set_timebase(5);
}

// The ADC given up: said once, on the scope's screen; coming back to it tries again, and says it again
static char shown[200];
static unsigned shows;
static bool on_screen;
static void show(const char *text) { shows++, snprintf(shown, sizeof shown, "%s", text); }
static void nothing(void) {}
static enum scope_fpga_state fine(void) { return SCOPE_FPGA_OK; }
static bool seen(void) { return on_screen; }
static unsigned stops;
static void stopped(void) { stops++; }
static enum scope_adc_fault fault(void) {
    unsigned k;
    return scope_adc_fault(&k);
}
static void run_watched(unsigned ms) {
    while (ms--) run(1), gwfault_poll(now);
}
static void test_said(void) {
    static const struct gwfault_ops ops = {fine, nothing, nothing, show, scope_adc_fault, seen, show, stopped};
    gwfault_init(&ops);
    boot(stock_record, OURS, LS);
    run_watched(1200);
    CHECK(fault() == SCOPE_ADC_OK && shows == 0, "nothing to say");
    unsigned before = stops;  // those of the tests before
    g.has_clock = false;
    run_watched(6000);
    CHECK(fault() == SCOPE_ADC_NO_CLOCK && shows == 0, "another screen is on");
    CHECK(stops == before + 1U, "the clock that stopped is told at once, on any screen: %u", stops - before);
    on_screen = true;
    run_watched(2000);
    CHECK(shows == 1 && strstr(shown, "ADC"), "%u times: %s", shows, shown);
    scope_away();
    scope_resume(true);
    run_watched(1);
    CHECK(fault() == SCOPE_ADC_OK, "a new try");
    run_watched(6000);
    CHECK(fault() == SCOPE_ADC_NO_CLOCK && shows == 2 && stops == before + 1U, "%u times", shows);
    scope_away();
    g.has_clock = true;
    scope_resume(true);
    run_watched(1200);
    CHECK(g.running && shows == 2, "and it runs");
    ls_adc.late = 0x0400;  // its data wrong: another text, and no capture
    scope_away();
    boot(stock_record, OURS, LS);
    run_watched(6000);
    CHECK(fault() == SCOPE_ADC_BAD_DATA && shows == 3 && strstr(shown, "pattern") && !g.starts, "%u times: %s", shows, shown);
    CHECK(ask(fpga_bench_q_adc, "") == SCPI_OK && strncmp(answer, "3,0,", 4) == 0 && strstr(answer, ",2,1024,"), "%s", answer);
    ls_adc.late = 0;
}

int main(void) {
    test_start();
    test_ranges();
    test_one();
    test_lines();
    test_rates();
    test_hires(false);
    test_hires(true);
    test_average();
    test_fastest();
    run(1200);
    test_lost();
    test_away();
    test_roll();
    test_bench();
    test_gone();
    test_said();
    test_kinds();
    test_older();
    test_fallback();
    printf("test_ls_front: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
