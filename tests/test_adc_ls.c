// The HDS2202S's converter and clock chip brought up over a fake of the gateware's serial ports (adc_ls.v), against what
// stock's firmware sends them (ls_stock.h): the same words in the same order, no closer together than stock's; the core
// moved to the ADC's clock once that is good, asked for again if it stops, given up if it never comes; the gain words.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "adc_ls.h"
#include "fake_ls_adc.h"
#ifdef LS100  // the HDS2102's (docs/hds2102.md): its clock from our gateware first, no chip's words, stock's delays from the record
#include "ls100_stock.h"
#define CHIP_WORDS 0U
#define OURS_1 0xF151U
#define OURS_2 0xF151U
#define FIRST 6U         // the control lines, once its clock runs
#define SAME_REC 0x2000U  // register 29's bit 13 on CH2's half too
#else
#include "ls_stock.h"
#define CHIP_WORDS 16U
#define OURS_1 0xD137U
#define OURS_2 0xD137U
#define FIRST stock_boot[0].word
#define SAME_REC 0U
#endif

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); } } while (0)

static uint32_t now;
static uint32_t us;                       // the fake's own clock, for the words' time on the wires
static struct { uint32_t at; int to; uint32_t word; } got[2000];
static unsigned n;
static uint16_t low, ctl, ls_clock;
static uint32_t busy_until;
static bool has_clock = true, clobbered;  // the ADC's clock comes; a word was sent while one was on its way
static uint32_t core_at;                  // since when the core has been asked onto it
static bool early;                        // the converter told something with no clock of ours: the HDS2102's alone
static unsigned blinks;                   // so many asks that find the clock gone for a moment 10 us later, and good again
static bool fell;                         // then the core stays off it until asked anew
static bool steady = true;

static void add(int to, uint32_t word) {
    if (n < sizeof got / sizeof got[0]) got[n].at = now, got[n].to = to, got[n++].word = word;
}
void fpga_write(uint8_t r, uint16_t v) {
    early = early || (!CHIP_WORDS && r >= 0x53 && !(ls_clock & 1U));
    if (r == 0x58) low = v;
    else if (r == 0x59 || r == 0x5A) {
        clobbered = clobbered || us < busy_until;
        busy_until = us + (r == 0x5A ? 109U : 83U);
        add(r == 0x5A ? STOCK_CHIP : STOCK_ADC, (uint32_t)v << 16 | low);
        if (r == 0x59) ls_adc_word((uint32_t)v << 16 | low);
    } else if (r == 0x53) ctl = v, add(STOCK_CTL, v);
    else if (r == 0x50) {
        if ((v & 3U) == 3U && (ls_clock & 3U) != 3U) core_at = us, fell = blinks > 0, blinks -= fell;
        ls_clock = v;
    } else CHECK(!"a register that isn't the converter's");
}
uint16_t fpga_read(uint8_t r) {
    us += 1;
    if (r == 0x53) return (uint16_t)((us < busy_until ? 0x8000U : 0U) | ctl);
    if (r == 0x52) return ls_adc_live();
    if (r != 0x50) return 0xFFFFU;
    uint16_t v = ls_clock & 3U;
    if (has_clock && (v & 1U)) v |= 0x30U;                                       // locked, good
    if (has_clock && (v & 2U) && us - core_at > 3U && !(fell && us - core_at > 10U)) v |= steady ? 0xC0U : 0x40U;  // taken, steady
    return v;
}
uint32_t board_millis(void) { return now; }
static char logged[4000];
void log_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t k = strlen(logged);
    vsnprintf(logged + k, sizeof logged - k, fmt, ap);
    va_end(ap);
}

static void run(unsigned ms) {  // main-loop passes, four a millisecond
    while (ms--) {
        for (int i = 0; i < 4; i++) us += 250U, adc_ls_poll();
        now++;
    }
}

static void begin(void) {
    n = 0, clobbered = early = false, logged[0] = 0;
    ls_clock = 0;
    adc_ls_start();
}

// Stock's list, each with its pause to the next: the clock chip's, then from F9's first
static unsigned stock_list(uint32_t (*out)[3]) {
    unsigned k = 0, m = sizeof stock_boot / sizeof stock_boot[0], c = 0;
    while (stock_boot[c].to != STOCK_CTL) c++;
    for (unsigned i = 0; i < m; i++) {
        if (i < c && stock_boot[i].to == STOCK_ADC) continue;  // gains, lost at the reset: stock sends them again after it
        uint32_t w = stock_boot[i].word, reg = stock_boot[i].to == STOCK_ADC ? w >> 16 & 0xFFU : 0U;
        // The pattern stock checks its FPGA's lanes with, on: ours is started without it (both its register pairs go off again)
        if ((reg == 0x6CU && (w & 0xFFFFU)) || reg == 0x70U || (reg == 0x1EU && (w & 0x8000U))) continue;
        if (reg == 0x29U) w = (w & 0xFFFF0000U) | (w >> 24 ? OURS_1 : OURS_2);  // the clock's delays: ours, for our image's paths (test_delays)
        out[k][0] = i + 1U < m ? stock_boot[i + 1U].at - stock_boot[i].at : 0U, out[k][1] = (uint32_t)stock_boot[i].to, out[k++][2] = w;
    }
    return k;
}

// Stock's words that switch the pattern on, and off
static const uint32_t pattern_ends[4] = {0x006C0000U, 0x016C0000U, 0x001E0127U, 0x011E0127U};
static unsigned pattern_words(uint32_t to[6]) {
    unsigned m = 0;
    for (unsigned i = 0; i < sizeof stock_boot / sizeof stock_boot[0] && m < 6; i++) {
        uint32_t w = stock_boot[i].word, reg = w >> 16 & 0xFFU;
        if (stock_boot[i].to == STOCK_ADC && ((reg == 0x6CU && (w & 0xFFFFU)) || reg == 0x70U || (reg == 0x1EU && (w & 0x8000U)))) to[m++] = w;
    }
    return m;
}

// The record's gain of a channel at a range
static uint16_t trim_at(int ch, unsigned range) {
    const uint8_t *p = stock_record + (ch == 1 ? 0x282U : 0x2A2U) + 2U * range;
    return (uint16_t)(p[0] | p[1] << 8);
}

static void test_start(void) {
    uint32_t want[200][3];
    unsigned m = stock_list(want);
    CHECK(m == CHIP_WORDS + 3 + 32 + 4 + 12);
    begin();
    adc_ls_gain(1, trim_at(1, 3));  // both at their boot range, 100 mV: before the start, so sent at its end
    adc_ls_gain(2, trim_at(2, 3));
    CHECK(adc_ls_state() == ADC_LS_STARTING && adc_ls_busy());
    uint32_t t0 = now;
    while (adc_ls_state() == ADC_LS_STARTING && now - t0 < 3000U) run(1);
    CHECK(adc_ls_state() == ADC_LS_ON && !adc_ls_busy() && !clobbered && !early);
    CHECK((ls_clock & 3U) == 3U && ctl == 0U);
    printf("up after %u ms, %u words\n", (unsigned)(now - t0), n);
    CHECK(now - t0 < 1100U);
    // Stock's, then a look at the pattern once the core has the ADC's clock: on and off in stock's words
    CHECK(n == m + 10U && adc_ls_fault() == ADC_LS_FINE && adc_ls_wires() == 0U && ls_adc.on == 0U);
    uint32_t on[6];
    CHECK(pattern_words(on) == 6U);
    for (unsigned i = 0; i < 10 && m + i < n; i++) CHECK(got[m + i].to == STOCK_ADC && got[m + i].word == (i < 6 ? on[i] : pattern_ends[i - 6U]));
    for (unsigned i = 0; i < n && i < m; i++) {
        if (got[i].to != (int)want[i][1] || got[i].word != want[i][2]) {
            printf("  %u: %d %08X, stock's %u %08X\n", i, got[i].to, (unsigned)got[i].word, (unsigned)want[i][1], (unsigned)want[i][2]);
            CHECK(!"stock's words");
            break;
        }
    }
    // Each pause as long as stock's, up to the gains (they need none: registers of a converter that runs). The last of
    // those before is not stock's: it takes a picture's time to look at the pattern
    for (unsigned i = 1; i < n && i < CHIP_WORDS + 3 + 32; i++)
        if (got[i].at - got[i - 1].at < want[i - 1][0]) {
            printf("  %u: %u ms after the last, stock %u\n", i, (unsigned)(got[i].at - got[i - 1].at), (unsigned)want[i - 1][0]);
            CHECK(!"stock's pauses");
        }
    unsigned quiet = n;
    run(500);
    CHECK(n == quiet && adc_ls_state() == ADC_LS_ON && !logged[0]);
}

static void test_gains(void) {
    uint16_t held[3] = {0, trim_at(1, 3), trim_at(2, 3)};
    for (unsigned i = 0; i < sizeof stock_range / sizeof stock_range[0]; i++) {
        n = 0;
        uint16_t trim = trim_at(stock_range[i].ch, stock_range[i].range);
        bool same = trim == held[stock_range[i].ch];
        held[stock_range[i].ch] = trim;
        adc_ls_gain(stock_range[i].ch, trim);
        CHECK(adc_ls_busy() == !same);
        if (same) continue;  // sent already, with the range before
        run(3);
        CHECK(!adc_ls_busy() && n == 6);
        for (unsigned k = 0; k < 6; k++) CHECK(got[k].to == STOCK_ADC && got[k].word == stock_range[i].adc[k]);
    }
    // The same again: nothing to send. Past the last: the last
    n = 0;
    adc_ls_gain(2, 200U);
    run(3);
    CHECK(n == 6 && got[0].word == 0x00020647U);
    n = 0;
    adc_ls_gain(2, 127U);
    CHECK(!adc_ls_busy());
    run(3);
    CHECK(n == 0);
    // Another while its words go out: the new one's six follow whole, the other channel's too
    adc_ls_gain(1, 0U);
    adc_ls_gain(2, 0U);
    us += 250U, adc_ls_poll();
    us += 250U, adc_ls_poll();
    adc_ls_gain(1, 3U);
    run(8);
    CHECK(!adc_ls_busy() && !clobbered);
    uint32_t last[2][18] = {0};
    for (unsigned i = 0; i < n; i++) last[got[i].word >> 24 & 1U][got[i].word >> 16 & 0x1FU] = got[i].word & 0xFFFFU;
    for (unsigned r = 2; r <= 14; r += 3) CHECK(last[1][r] == 0x0608U && last[0][r] == 0x0638U);
    CHECK(last[1][17] == 0x210EU && last[0][17] == 0x270EU);
}

static unsigned count(int to, uint32_t word) {
    unsigned k = 0;
    for (unsigned i = 0; i < n; i++) k += got[i].to == to && got[i].word == word;
    return k;
}

static void test_no_clock(void) {
    has_clock = false;
    begin();
    run(12000);
    CHECK(adc_ls_state() == ADC_LS_FAILED && strstr(logged, "no clock") != NULL);
    CHECK((ls_clock & 2U) == 0);  // the core was never asked onto a clock that isn't there
    unsigned chips = 0, all = n;
    for (unsigned i = 0; i < n; i++) chips += got[i].to == STOCK_CHIP;
    CHECK(chips == 3 * CHIP_WORDS && count(STOCK_CTL, 6U) == 3U);
    run(3000);
    CHECK(n == all);
    has_clock = true;
    begin();
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON);
}

static void test_clock_lost(void) {
    adc_ls_gain(1, 5U);
    run(5);
    unsigned before = n;
    has_clock = false;
    run(30);
    CHECK(adc_ls_state() == ADC_LS_STARTING && adc_ls_busy() && strstr(logged, "stopped") != NULL);
    has_clock = true;
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && !adc_ls_busy() && !clobbered);
    CHECK(n > before + 44U + CHIP_WORDS);
    bool gain = false;  // and the gains, lost with the reset
    for (unsigned i = before; i < n; i++) gain = gain || got[i].word == 0x01020639U;
    CHECK(gain);
}

// It stops right after the core went onto it: counted like any other stop, so the generator's end is told, though the clock
// is good again at the next look; samples that never line up are no stop
static void test_lost_at_once(void) {
    unsigned stops = adc_ls_stops();
    begin();
    blinks = 1;
    run(1000);
    CHECK(adc_ls_stops() == stops + 1U && strstr(logged, "stopped") && adc_ls_state() == ADC_LS_STARTING);
    run(1000);
    CHECK(adc_ls_stops() == stops + 1U && adc_ls_state() == ADC_LS_ON);
    steady = false;
    begin();
    run(5000);
    CHECK(adc_ls_stops() == stops + 1U && adc_ls_state() == ADC_LS_FAILED && adc_ls_fault() == ADC_LS_NO_CLOCK && strstr(logged, "steady"));
    steady = true;
    begin();
    run(1500);
}

// The look at the converter's pattern: a wire stuck, or a sample behind the others, on either channel fails the start, at
// whatever clocks of the pattern the reads fall; three starts, then given up, saying which; one good look is enough
static void test_wires(void) {
    for (unsigned k = 0; k < 32; k++) {
        ls_adc.stuck = (uint16_t)(k < 16 ? 1U << k : 0U), ls_adc.late = (uint16_t)(k < 16 ? 0U : 1U << (k - 16U));
        ls_adc.step = 1U + k;
        if (ls_adc.step % 5U == 0) ls_adc.step++;  // a read's time that is a whole pattern: the passes' own times differ
        begin();
        unsigned stops = adc_ls_stops();
        run(6000);
        CHECK(adc_ls_state() == ADC_LS_FAILED && adc_ls_fault() == ADC_LS_BAD_DATA && !adc_ls_busy() && ls_clock == 0U);
        CHECK(adc_ls_wires() == 1U << (k & 15U) && adc_ls_stops() == stops && strstr(logged, "pattern") != NULL);
        CHECK(count(STOCK_CTL, 6U) == 3U && !clobbered);
        unsigned all = n;
        run(3000);
        CHECK(n == all);
    }
    ls_adc.step = 0, ls_adc.late = 0;
    ls_adc.stuck = 0xFFFFU;  // nothing comes at all: every wire
    begin();
    run(6000);
    CHECK(adc_ls_state() == ADC_LS_FAILED && adc_ls_wires() == 0xFFFFU);
    // The bench's delays are taken all the same, and not looked at: a sweep starts from here. Ours again: looked at
    CHECK(!adc_ls_pattern(true) && adc_ls_delays(5, 41));
    n = 0;
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && adc_ls_fault() == ADC_LS_FINE && count(STOCK_ADC, 0x001E8127U) == 0U);
    CHECK(count(STOCK_ADC, 0x01290000U | (OURS_1 & ~0x7EU) | 5U << 1) == 1U && count(STOCK_ADC, 0x00290000U | (OURS_2 & ~0x7EU) | 41U << 1) == 1U);
    adc_ls_bench_end();
    run(6000);
    CHECK(adc_ls_state() == ADC_LS_FAILED && adc_ls_fault() == ADC_LS_BAD_DATA);
    // Good at the second start: up, and nothing of it left
    begin();
    run(1000);
    CHECK(adc_ls_state() == ADC_LS_STARTING && strstr(logged, "pattern") != NULL);
    ls_adc.stuck = 0;
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && adc_ls_wires() == 0U && adc_ls_fault() == ADC_LS_FINE && !adc_ls_busy());
    // The clock stops during the look
    begin();
    while (ls_adc.on != 3U) run(1);
    unsigned stops = adc_ls_stops();
    has_clock = false;
    run(30);
    has_clock = true;
    CHECK(adc_ls_stops() == stops + 1U && adc_ls_state() == ADC_LS_STARTING);
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON);
}

// Register 29 as stock makes it of a record (its code run in an emulator with these, V8.6.4 as an HDS2202S; the usual form's
// first is what V2.5.1 sent for ls_stock.h's record), sent whole by a start, ours back at the bench's end
static void test_stock_words(void) {
    static const struct { uint8_t ea, form; uint16_t ch2, ch1; } want[] = {
        {0x15, 0, 0xD151, 0xF151}, {0x2B, 0, 0xD131, 0xF131}, {0x28, 0, 0xD101, 0xF101}, {0x07, 0, 0xD171, 0xF171},
        {0x1D, 0x55, 0xD131, 0xD13B}, {0x05, 0x55, 0xD101, 0xD10B}, {0x2B, 0x55, 0xD151, 0xD157}, {0x28, 0x55, 0xD151, 0xD151}};
    uint8_t rec[0x674];
    memcpy(rec, stock_record, sizeof rec);
    CHECK(rec[0x1EA] == want[0].ea);
    uint16_t a, b;
    for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) {
        rec[0x1EA] = want[i].ea, rec[0x670] = want[i].form;
        adc_ls_stock_words(rec, &a, &b);
        CHECK(a == want[i].ch1 && b == (want[i].ch2 | SAME_REC));
    }
    begin();
    run(1500);
    adc_ls_stock_words(stock_record, &a, &b);
    CHECK(count(STOCK_ADC, 0x01290000U | a) == (a == OURS_1));
    n = 0;
    CHECK(adc_ls_words(a, b));
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && count(STOCK_ADC, 0x0129F151U) == 1U && count(STOCK_ADC, 0x0029D151U | SAME_REC) == 1U);
    CHECK(adc_ls_word(1) == 0xF151U && adc_ls_word(2) == (0xD151U | SAME_REC));
    adc_ls_bench_end();
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && adc_ls_word(1) == OURS_1 && adc_ls_word(2) == OURS_2);
}

// Register 29 takes setting 27 on both halves, the middle of what our image reads cleanly (measured), whatever the record has;
// on the HDS2102, where nothing was measured, the record's
static void test_delays(void) {
    begin();
    run(1500);
    unsigned seen = 0;
    for (unsigned k = 0; k < n; k++) seen += got[k].word == (0x00290000U | OURS_2) || got[k].word == (0x01290000U | OURS_1);
    CHECK(seen == 2 && adc_ls_state() == ADC_LS_ON && adc_ls_delay(1) == (OURS_1 >> 1 & 63U) && adc_ls_delay(2) == (OURS_2 >> 1 & 63U));
}

// The pattern is 82 five times, then 7D five times, from any phase, a record's pieces one behind the other
static void test_lanes(void) {
    for (unsigned phase = 0; phase < 10; phase++) {
        int8_t v[1280];
        uint32_t wrong[8] = {0};
        for (unsigned i = 0; i < sizeof v; i++) v[i] = (int8_t)(((i + phase) % 10U < 5U ? 0x82 : 0x7D) ^ 0x80);
        for (unsigned at = 0; at < sizeof v; at += 128U) adc_ls_lanes(v + at, 128, at, wrong);
        for (unsigned b = 0; b < 8; b++) CHECK(wrong[b] == 0);
        v[700] ^= 0x10, v[7] ^= 0x01, v[900] ^= 0x10;
        for (unsigned at = 0; at < sizeof v; at += 128U) adc_ls_lanes(v + at, 128, at, wrong);
        for (unsigned b = 0; b < 8; b++) CHECK(wrong[b] == (b == 4 ? 2U : b == 0 ? 1U : 0U));
    }
}

// Off as stock switches it off: its words and pauses, the core on its own clock first. Nothing more goes out then, a gain
// asked meanwhile comes with the next start; a start in the middle of it is one from the beginning
static void test_sleep(void) {
    begin();
    adc_ls_sleep();
    CHECK(adc_ls_state() == ADC_LS_STARTING);  // not from a start under way
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON);
    n = 0, logged[0] = 0;
    adc_ls_sleep();
    CHECK(adc_ls_state() == ADC_LS_OFF && ls_clock == !CHIP_WORDS);  // a clock of ours runs until the converter is off
    run(400);
    unsigned from = CHIP_WORDS ? 0U : 8U, m = sizeof stock_down / sizeof stock_down[0] - from;  // ours sends the HDS2102's chip nothing
    CHECK(!early);
    CHECK(n == m && !clobbered && adc_ls_state() == ADC_LS_OFF && ls_clock == 0U && !logged[0]);
    for (unsigned i = 0; i < n && i < m; i++)
        if (got[i].to != stock_down[from + i].to || got[i].word != stock_down[from + i].word ||
            (i && got[i].at - got[i - 1].at < stock_down[from + i].at - stock_down[from + i - 1U].at)) {
            printf("  %u: %d %08X after %u ms\n", i, got[i].to, (unsigned)got[i].word, i ? (unsigned)(got[i].at - got[i - 1].at) : 0U);
            CHECK(!"stock's words to switch it off");
        }
    adc_ls_gain(2, 9U);
    run(50);
    CHECK(n == m);
    n = 0;
    adc_ls_start();
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && !adc_ls_busy() && !clobbered && ls_clock == 3U && ctl == 0U);
    bool gain = false;
    for (unsigned i = 0; i < n; i++) gain = gain || got[i].word == 0x00020619U;
    CHECK(gain && got[0].word == FIRST);
    adc_ls_sleep();
    run(40);
    n = 0;
    adc_ls_start();
    run(1500);
    unsigned chips = 0;
    for (unsigned i = 0; i < n; i++) chips += got[i].to == STOCK_CHIP;
    CHECK(chips == CHIP_WORDS && adc_ls_state() == ADC_LS_ON && ls_clock == 3U);
}

// The bench's: the converter's own pattern instead of samples, in stock's words, and register 29's delays, each busy until
// its words are out. The pattern ends by itself after ADC_LS_BENCH_MS; a start clears it, the delays are ours again
static void test_bench(void) {
    begin();
    CHECK(!adc_ls_pattern(true) && !adc_ls_delays(1, 1));  // not while it starts
    run(1500);
    unsigned d0 = adc_ls_delay(1), d1 = adc_ls_delay(2);
    uint32_t w1 = 0, w2 = 0;
    for (unsigned i = 0; i < n; i++) {
        if (got[i].to != STOCK_ADC) continue;
        if (got[i].word >> 16 == 0x0129U) w1 = got[i].word;
        if (got[i].word >> 16 == 0x0029U) w2 = got[i].word;
    }
    CHECK(d0 == (w1 >> 1 & 0x3FU) && d1 == (w2 >> 1 & 0x3FU));
    n = 0;
    CHECK(adc_ls_pattern(true) && adc_ls_pattern_on() && adc_ls_busy());
    run(100);
    CHECK(!adc_ls_busy() && !clobbered);
    uint32_t want[6], m = pattern_words(want);
    CHECK(m == 6 && n == 6);
    for (unsigned i = 0; i < m && i < n; i++) CHECK(got[i].to == STOCK_ADC && got[i].word == want[i]);
    // New delays by a start of their own, or a wire can stay a sample off the others (measured); the pattern goes on after it
    n = 0;
    CHECK(adc_ls_delays(0x2A, 0x15) && adc_ls_busy() && adc_ls_state() == ADC_LS_STARTING && ls_clock == 0U);
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && !adc_ls_busy() && !clobbered && adc_ls_pattern_on());
    CHECK(n > 44U + CHIP_WORDS && got[0].word == FIRST);
    unsigned one = 0, two = 0, resets = 0;
    for (unsigned i = 0; i < n; i++) {
        if (got[i].to == STOCK_CTL) resets++;
        if (got[i].to != STOCK_ADC) continue;
        one += got[i].word == ((w1 & ~0x7EU) | 0x2AU << 1), two += got[i].word == ((w2 & ~0x7EU) | 0x15U << 1);
    }
    CHECK(one == 1U && two == 1U && resets == 3U);
    for (unsigned i = 0; i < m; i++) CHECK(n >= m && got[n - m + i].word == want[i]);
    CHECK(adc_ls_delay(1) == 0x2AU && adc_ls_delay(2) == 0x15U && !adc_ls_delays(64, 0) && !adc_ls_delays(0, 64));
    adc_ls_gain(1, 7U);  // a gain meanwhile goes out too
    n = 0;
    CHECK(adc_ls_pattern(false) && !adc_ls_pattern_on());
    run(100);
    const uint32_t *off = pattern_ends;
    unsigned k = 0, gain = 0;
    for (unsigned i = 0; i < n; i++) {
        if (k < 4 && got[i].word == off[k]) k++;
        else gain++;
    }
    CHECK(k == 4 && gain == 6 && !clobbered);
    CHECK(adc_ls_pattern(true));
    run(100);
    n = 0;
    run(ADC_LS_BENCH_MS - 200U);
    CHECK(n == 0 && adc_ls_pattern_on());
    run(300);
    CHECK(n == 4 && !adc_ls_pattern_on() && !adc_ls_busy() && got[0].word == off[0]);
    CHECK(adc_ls_delay(1) == 0x2AU);
    CHECK(adc_ls_pattern(true));
    run(100);
    n = 0;
    adc_ls_bench_end();  // our delays again, so a start
    CHECK(adc_ls_busy() && !adc_ls_pattern_on());
    run(1500);
    unsigned ours = 0;
    for (unsigned i = 0; i < n; i++) ours += got[i].to == STOCK_ADC && (got[i].word == w1 || got[i].word == w2);
    CHECK(ours == 2U && !adc_ls_pattern_on() && !adc_ls_busy() && adc_ls_delay(1) == d0 && adc_ls_delay(2) == d1);
    CHECK(adc_ls_pattern(true));
    run(100);
    n = 0;
    CHECK(adc_ls_delays(1, 1));
    run(30);
    adc_ls_bench_end();  // in the middle of that start
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && adc_ls_delay(1) == d0 && !adc_ls_pattern_on() && !adc_ls_busy());
    CHECK(adc_ls_pattern(true));
    run(100);
    n = 0;
    adc_ls_bench_end();  // with ours set, only the pattern's end
    run(100);
    CHECK(n == 4 && !adc_ls_pattern_on() && adc_ls_state() == ADC_LS_ON && got[0].word == off[0]);
    adc_ls_bench_end();
    CHECK(!adc_ls_busy());
    CHECK(adc_ls_pattern(true));
    run(3);
    adc_ls_start();
    run(1500);
    CHECK(adc_ls_state() == ADC_LS_ON && !adc_ls_pattern_on() && adc_ls_delay(1) == d0 && adc_ls_delay(2) == d1);
    n = 0;
    run(200);
    CHECK(n == 0 && !clobbered);  // nothing of it left over
}

int main(void) {
    adc_ls_board(!CHIP_WORDS, stock_record);
    test_bench();
    test_start();
    test_sleep();
    begin(), adc_ls_gain(1, trim_at(1, 3)), adc_ls_gain(2, trim_at(2, 3)), run(1500);  // as at the first start
    test_gains();
    test_no_clock();
    test_clock_lost();
    test_lost_at_once();
    test_wires();
    test_stock_words();
    test_delays();
    test_lanes();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
