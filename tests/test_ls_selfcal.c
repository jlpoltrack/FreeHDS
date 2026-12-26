// Self calibration on the HDS2202S: selfcal.c, selfcal_hw.c, scope.c, scope_hw_fh.c, adc_ls.c, deepread.c and gen.c on a
// fake of its gateware's registers with a made-up record (ls_stock.h), whose captures hold what the front end was at. The
// offsets are those PR #7's tester measured: CH2 0.7 div low at 10 mV/div, 0.3 at 20. A record that began under another
// range's gain, or saw the front end change, is a mess, so nothing may be read too early.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "adc_ls.h"
#include "fake_ls_adc.h"
#include "autoset.h"
#include "fpga_bench.h"
#include "gen.h"
#include "gwfault.h"
#include "gwfault_hw.h"
#include "lcd.h"
#include "ls_stock.h"
#include "meter.h"
#include "modes.h"
#include "powermgr.h"
#include "refs_app.h"
#include "scope.h"
#include "scope_hw.h"
#include "scope_ui.h"
#include "scpi.h"
#include "selfcal.h"
#include "selfcal_hw.h"
#include "settings_record.h"
#include "trigout.h"
#include "zoyi_scpi.h"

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

// ---- the unit: offsets in counts at 0 V, which the position DAC moves; its inputs ----

static struct {
    double off[2][10], dc[2], sig_pp[2], noise[10], dpc;  // dpc: the DAC's true size against the record's
    unsigned long long rng;
} u;
static double uni(void) {
    u.rng ^= u.rng << 13, u.rng ^= u.rng >> 7, u.rng ^= u.rng << 17;
    return (double)(u.rng >> 11) / 9007199254740992.0;
}
static double gauss(void) { return sqrt(-2 * log(uni() + 1e-300)) * cos(2 * M_PI * uni()); }
static int8_t conv(double v) { return (int8_t)(v > 127 ? 127 : v < -128 ? -128 : floor(v + 0.5)); }
static uint16_t rec16(unsigned at) { return (uint16_t)(rec_image[at] | rec_image[at + 1] << 8); }
static double middle(int ch, int r) { return (rec16((ch == 1 ? 0x202U : 0x222U) + 2U * r) + rec16((ch == 1 ? 0x242U : 0x262U) + 2U * r)) / 2; }

static void unit(void) {  // as measured: within 0.1 div but for CH2 at 10 and 20 mV/div
    static const double ch1[10] = {2.5, 1.5, -1, 2, -2, 2.5, 1, -1.5, 2, -2.5}, ch2[10] = {-17.5, -7.5, -2.5, -1.5, -1, -2.5, 2, 1, -2, 1.5};
    memset(&u, 0, sizeof u);
    u.rng = 88172645463325252ULL, u.dpc = 1.05;
    for (int r = 0; r < 10; r++) u.off[0][r] = ch1[r], u.off[1][r] = ch2[r], u.noise[r] = 0.9;
}

// ---- its gateware ----

static struct {
    uint16_t id0, features, reg[256], low, att, pos;
    uint32_t us, busy_until, word[2][6];
    unsigned writes, bad_trims, chips;
    bool has_clock, running, done, mess, shown_mess;
    uint32_t start_at;
    double level[2];
    int range[2];
    int8_t rec[2][8192];
} g;
static uint32_t now;

static void lines_moved(void) { g.mess = g.running; }
static void capture(void) {  // begun: the levels are these from now on
    g.running = true, g.done = false, g.mess = false, g.start_at = now;
    for (int ch = 1; ch <= 2; ch++) {
        struct scope_channel c;
        scope_channel(ch, &c);
        const uint32_t *want = stock_range[0].adc;
        for (unsigned k = 0; k < sizeof stock_range / sizeof stock_range[0]; k++)
            if (stock_range[k].ch == ch && stock_range[k].range == c.range) want = stock_range[k].adc;
        g.mess = g.mess || memcmp(g.word[ch == 1], want, sizeof g.word[0]) != 0 || (g.att >> (ch - 1) & 1U) != (c.range >= 5);
        g.range[ch - 1] = c.range;
        g.level[ch - 1] = u.off[ch - 1][c.range] + u.dc[ch - 1] - (g.reg[0x61 + ch] - middle(ch, c.range)) / ((double)scope_dac_per_count(ch, c.range) * u.dpc);
    }
}
#define TAKES_MS 285U  // 160 of the record, Auto's wait of 12 divisions, 120, and some
static void captured(void) {
    if (!g.running || g.done || now - g.start_at < TAKES_MS) return;
    g.done = true;
    g.shown_mess = g.mess;
    bool pattern = ls_adc.on == 3;
    for (int k = 0; k < 2; k++) {
        for (unsigned i = 0; i < 8192; i++) {
            double v = g.level[k] + u.sig_pp[k] / 2 * sin(2 * M_PI * 11 * i / 8000) + (g.mess ? 40 : u.noise[g.range[k]]) * gauss();
            g.rec[k][i] = pattern ? (int8_t)(i % 10 < 5 ? 2 : -3) : conv(v);
        }
    }
}
void fpga_write(uint8_t r, uint16_t v) {
    g.writes++;
    g.reg[r] = v;
    if (r >= 0x60 && r <= 0x63) lines_moved();
    if (r == 0x58) g.low = v;
    if (r == 0x59) {
        uint32_t w = (uint32_t)v << 16 | g.low, *to = g.word[w >> 24 & 1U], reg = w >> 16 & 0xFFU;
        if (reg == 2 || reg == 5 || reg == 8 || reg == 0x0B || reg == 0x0E || reg == 0x11) memmove(to, to + 1, 5 * sizeof *to), to[5] = w;
        ls_adc_word(w);
        lines_moved();
        g.busy_until = g.us + 83U;
    }
    if (r == 0x5A) g.busy_until = g.us + 109U;
    if (r == 0x60) g.att = (uint16_t)((g.att & ~(v >> 8 & 3U)) | (v & v >> 8 & 3U));
    if (r == 0x70) g.pos = v;
    if (r == 0x10 && v == 1) capture();
    if (r == 0x10 && v == 2) g.running = false;
    g.chips += r == 0x5A;
    g.bad_trims += ((r == 0x64 || r == 0x65) && v != 1024) || (r == 0x66 && v != 0);  // the other boards' 5A and B3
}
uint16_t fpga_read(uint8_t r) {
    g.us++;
    captured();
    switch (r) {
        case 0x00: return g.id0;
        case 0x04: return SCOPE_HW_ID1_IS;
        case 0x05: case 0x49: return 1;
        case 0x08: return 3;
        case 0x0D: return g.reg[0x0D];
        case 0x0F: return g.features;
        case 0x1A: return g.done ? 0x0D : g.running ? 3 : 0;
        case 0x53: return (uint16_t)(g.us < g.busy_until ? 0x8000U : 0U);
        case 0x50: return (uint16_t)((g.reg[0x50] & 3U) | (g.has_clock && (g.reg[0x50] & 1U) ? 0x30U : 0U) |
                                     (g.has_clock && (g.reg[0x50] & 2U) ? 0xC0U : 0U));
        case 0x52: return ls_adc_live();
        case 0x60: return g.att;
        case 0x71: {
            unsigned at = g.pos++ & 8191U;
            return (uint16_t)((uint8_t)g.rec[1][at] << 8 | (uint8_t)g.rec[0][at]);
        }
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
bool res_replying(void) { return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }

// ---- what gwfault_hw.c asks of the others ----

static char toast[64];
void modes_toast(const char *text, uint32_t at) { (void)at, snprintf(toast, sizeof toast, "%s", text); }
enum app_mode modes_current(void) { return MODE_SCOPE; }
bool modes_set(enum app_mode m, uint32_t at) { return (void)at, m == MODE_SCOPE; }
uint16_t modes_palette_cd(void) { return 0; }
void modes_send_palette(uint16_t cd) { (void)cd; }
void autoset_cancel(void) {}
void fpga_bench_end(void) {}
bool fpga_bench_full_map(void) { return false; }
void zoyi_scpi_release(void) {}
void lcd_init(void) {}
void powermgr_light_again(void) {}
void refs_app_layer_forget(void) {}
void meter_gateware_again(void) {}
void scope_ui_msg(const char *title, const char *text, const ui_key_t *keys) { (void)title, (void)text, (void)keys; }

// ---- the main loop: a pass each PASS ms ----

static unsigned pass = 5;
static bool cal_first;
static void one(void) {
    now += pass;
    g.us += 1000U * pass;
    if (cal_first) selfcal_poll(now);  // either may be the first to see a fault
    gwfault_poll(now);
    gen_poll();
    scope_poll();
    if (!cal_first) selfcal_poll(now);
}
static void run(unsigned ms) {
    for (uint32_t t0 = now; now - t0 < ms;) one();
}
static bool finish(void) {  // the step's own end, within two minutes
    for (uint32_t t0 = now; selfcal_active() && now - t0 < 120000U;) one();
    return !selfcal_active();
}
static void boot(const uint8_t *rec, uint16_t id0, uint16_t features) {
    memset(&g, 0, sizeof g);
    memset(&ls_adc, 0, sizeof ls_adc);
    g.id0 = id0, g.features = features, g.has_clock = true;
    memcpy(rec_image, rec, sizeof rec_image);
    scope_init();
    gen_set_group(scope_gen_group());
    gen_init();
    selfcal_hw_init();
    gwfault_hw_init();
    scope_settled();
}
static void power_on(void) {
    static const struct ilv_cal none;
    CHECK(scope_set_ilv(&none), "the module's boot state");
    boot(stock_record, SCOPE_HW_ID0_IS, SCOPE_HW_FEATURES_LS);
}

// ---- everything a step changes ----

struct snap {
    struct scope_channel c[2];
    struct scope_trigger t;
    int32_t level[2], level2[2];
    unsigned tb, load;
    bool running, gen_on;
    enum scope_acq acq;
    uint32_t depth;
    enum gen_shape shape;
    double freq;
    long amp, off;
    struct ilv_cal trims;
    uint16_t lines[4];  // FE_ATT, FE_LINES, both positions: the front end itself is back
    uint32_t word[2][6];
};
static struct snap take(void) {
    struct snap s;
    struct scope_info si;
    memset(&s, 0, sizeof s);
    scope_channel(1, &s.c[0]), scope_channel(2, &s.c[1]);
    for (int k = 0; k < 2; k++) s.level[k] = scope_level_dc_uv(k + 1), s.level2[k] = scope_level2_dc_uv(k + 1);
    scope_trigger(&s.t);
    scope_info(&si);
    s.tb = si.timebase, s.running = si.running, s.gen_on = gen_is_on();
    s.acq = scope_acq(), s.depth = scope_depth();
    s.shape = gen_shape_now(), s.freq = gen_freq(), s.amp = gen_amplitude_mv(), s.off = gen_offset_mv(), s.load = gen_load_ohm();
    s.trims = *scope_ilv();
    s.lines[0] = g.att;
    memcpy(s.lines + 1, &g.reg[0x61], 3 * sizeof g.reg[0]);
    memcpy(s.word, g.word, sizeof s.word);
    return s;
}
static bool same(const struct snap *a, const struct snap *b, bool trims) {
    bool ok = a->tb == b->tb && a->running == b->running && a->gen_on == b->gen_on && a->acq == b->acq && a->depth == b->depth &&
              a->shape == b->shape && a->freq == b->freq && a->amp == b->amp && a->off == b->off && a->load == b->load &&
              a->t.kind == b->t.kind && a->t.hold_ns == b->t.hold_ns && a->t.sweep == b->t.sweep && a->t.source == b->t.source &&
              a->lines[0] == b->lines[0] && a->lines[1] == b->lines[1] && memcmp(a->word, b->word, sizeof a->word) == 0;
    for (int k = 0; k < 2; k++) {
        const struct scope_channel *x = &a->c[k], *y = &b->c[k];
        ok = ok && x->range == y->range && x->uv == y->uv && x->pos == y->pos && x->on == y->on && x->input == y->input && x->bwl == y->bwl &&
             a->level[k] == b->level[k] && a->level2[k] == b->level2[k];
        int z = trims ? 0 : b->trims.r[y->range].zero[k] - a->trims.r[x->range].zero[k];  // new trims: the DAC has them
        ok = ok && (uint16_t)(a->lines[2 + k] + z) == b->lines[2 + k];
    }
    return ok && (!trims || memcmp(&a->trims, &b->trims, sizeof a->trims) == 0);
}

static void user_state(unsigned kind) {
    CHECK(scope_set_display(2, kind != 1) && scope_set_vdiv_uv(1, kind ? 83000 : 20000) && scope_set_vdiv_uv(2, kind ? 1000000 : 10000), "V/div");
    scope_set_timebase(kind == 1 ? 12 : 5);
    scope_set_input(1, SCOPE_IN_AC), scope_set_bwl(2, true);
    scope_set_pos(1, 25), scope_set_pos(2, -50);
    CHECK(scope_set_acq(kind == 1 ? SCOPE_ACQ_HRES : SCOPE_ACQ_PEAK) && scope_set_depth(kind ? 32768 : 65536), "the record");
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE) && scope_set_holdoff(1000000), "the trigger");
    CHECK(gen_set_load(50) && gen_set_amplitude(700) && gen_set_offset(200) && gen_set_freq(50000) && gen_shape(GEN_SQUARE), "Gen Out");
    if (kind == 1) scope_stop_now();
    if (kind == 2) scope_set_sweep(SCOPE_SWEEP_NORMAL), scope_set_source(2);
    run(1500);
}

static bool start(void) { return selfcal_start(SELFCAL_ZERO, now); }

// The step whole, from each user's state: 0 V reads 0 on both channels at every range, on the DAC alone
static void whole(void) {
    for (unsigned kind = 0; kind < 3; kind++) {
        power_on();
        unit();
        run(1200);
        user_state(kind);
        struct snap before = take();
        uint32_t t0 = now;
        CHECK(scope_can_selfcal() && start() && !gen_is_on(), "starts: %s", selfcal_message());
        CHECK(finish() && selfcal_state() == SELFCAL_DONE, "ends: %s", selfcal_message());
        run(1500);
        struct snap after = take();
        CHECK(same(&before, &after, false), "state %u: every setting and the front end back", kind);
        double worst = 0;
        for (int r = 0; r < 10; r++) {
            for (int ch = 1; ch <= 2; ch++) {
                double left = u.off[ch - 1][r] - after.trims.r[r].zero[ch - 1] / ((double)scope_dac_per_count(ch, r) * u.dpc);
                worst = fabs(left) > worst ? fabs(left) : worst;
            }
            CHECK(after.trims.r[r].d5a == 0 && after.trims.r[r].db3 == 0, "range %d: no trim of halves", r);
        }
        CHECK(worst < 0.5, "%.2f counts left at worst", worst);
        CHECK(g.bad_trims == 0, "%u writes of a gain or offset trim", g.bad_trims);
        CHECK(selfcal_report()->zero_done && !selfcal_report()->image_done, "the report");
        printf("state %u: %lu ms; CH2's trims at 10 and 20 mV %d and %d; %s\n", kind, (unsigned long)(now - t0), after.trims.r[0].zero[1],
               after.trims.r[1].zero[1], selfcal_message());
    }
}

// The first range's words take twelve passes of the main loop: with long ones no record is in when the step first asks
static void slow_loop(void) {
    power_on();
    unit();
    run(1200);
    pass = 90;
    CHECK(start() && finish() && selfcal_state() == SELFCAL_DONE, "passes of 90 ms: %s", selfcal_message());
    pass = 5;
}

// What the step takes for an open input here: more offset than elsewhere, and noise above the other boards' limit
static void limits(void) {
    power_on();
    unit();
    run(1200);
    u.off[1][0] = -24, u.noise[5] = 2.2;
    CHECK(start() && finish() && selfcal_state() == SELFCAL_DONE, "a div low, noise at 500 mV: %s", selfcal_message());
    const struct ilv_cal found = *scope_ilv();
    static const struct { double sig[2], dc[2]; const char *says; } in[] = {
        {{0, 40}, {0, 0}, "CH2 10mV: signal"}, {{40, 0}, {0, 0}, "CH1 10mV: signal"},
        {{0, 0}, {0, -30}, "CH2 10mV: input is not at 0 V"}, {{0, 0}, {45, 0}, "CH1 10mV: input is not at 0 V"},
        {{0, 0}, {200, 0}, "CH1 10mV: input clips"}};
    for (unsigned k = 0; k < sizeof in / sizeof in[0]; k++) {
        unit();
        user_state(k % 3);
        memcpy(u.sig_pp, in[k].sig, sizeof u.sig_pp), memcpy(u.dc, in[k].dc, sizeof u.dc);
        struct snap before = take();
        CHECK(start() && finish() && selfcal_state() == SELFCAL_FAILED && selfcal_result() == SELFCAL_R_INPUT &&
                  strncmp(selfcal_message(), in[k].says, strlen(in[k].says)) == 0, "%s, not %s", in[k].says, selfcal_message());
        run(1500);
        struct snap after = take();
        CHECK(same(&before, &after, true) && memcmp(scope_ilv(), &found, sizeof found) == 0, "%s: all back", in[k].says);
    }
}

// Cancelled at every stage (range changes, waits, reads, corrections), as Back, a screen change and power-off do: what the
// settings would store then is what they held
static void cancels(void) {
    power_on();
    unit();
    run(1200);
    CHECK(start() && finish() && selfcal_state() == SELFCAL_DONE, "trims to keep: %s", selfcal_message());
    unsigned n = 0, bad = 0;
    for (uint32_t at = 0; at < 40000; at += at < 3000 ? 130 : 1370) {
        user_state(n % 3);
        struct snap before = take();
        struct settings was, is;
        memset(&was, 0, sizeof was), memset(&is, 0, sizeof is);
        settings_set_own_trims(&was, scope_ilv());
        CHECK(start(), "at %lu", (unsigned long)at);
        run(at);
        if (!selfcal_active()) break;
        selfcal_cancel();
        settings_set_own_trims(&is, scope_ilv());
        run(1500);
        struct snap after = take();
        bool ok = same(&before, &after, true) && memcmp(&was, &is, sizeof was) == 0 && selfcal_state() == SELFCAL_CANCELLED;
        if (!ok) printf("cancelled after %lu ms: not all back\n", (unsigned long)at);
        bad += !ok, n++;
    }
    CHECK(n > 30 && bad == 0, "%u of %u cancels", bad, n);
}

// The converter's clock stops within the step, for a moment and for good: the step ends, nothing kept. All is back with the
// clock but the generator, which stays off and is said to be, whichever of gwfault.c and the step sees it first
static void clock_stops(void) {
    power_on();
    unit();
    run(1200);
    const struct ilv_cal found = *scope_ilv();
    static const uint32_t at[] = {30, 600, 1100, 1700, 9000};
    for (unsigned k = 0; k < 6 * sizeof at / sizeof at[0]; k++) {
        bool for_good = k & 1U, played = k / 10 != 2;
        cal_first = k / 10 == 1;
        user_state(k % 3);
        if (!played) gen_output(false), run(50);
        struct snap before = take();
        CHECK(before.gen_on == played && start(), "%s", selfcal_message());
        run(at[k / 2 % 5]);
        CHECK(selfcal_active(), "under way");
        uint32_t t0 = now;
        g.has_clock = false;
        toast[0] = 0;
        unsigned was, stops;
        (void)scope_adc_fault(&was), stops = was;
        for (unsigned n = 0; stops == was && n < 100; n++) one(), (void)scope_adc_fault(&stops);  // not while a range's words go out
        run(20);
        g.has_clock = !for_good;
        CHECK(finish() && selfcal_state() == SELFCAL_FAILED && selfcal_result() == SELFCAL_R_TIMEOUT && now - t0 < 2500,
              "stopped after %lu ms: %s, %lu ms later", (unsigned long)at[k / 2 % 5], selfcal_message(), (unsigned long)(now - t0));
        run(6000);
        CHECK(!gen_is_on() && strcmp(toast, played ? "ADC clock lost: output turned off" : "ADC clock lost: started again") == 0, "case %u: %s", k, toast);
        if (for_good) {
            unsigned n;
            CHECK(scope_adc_fault(&n) == SCOPE_ADC_NO_CLOCK && !start() && strstr(selfcal_message(), "ADC"), "%s", selfcal_message());
            g.has_clock = true;
            scope_away();
            scope_resume(before.running);
            run(2500);
        }
        CHECK(memcmp(scope_ilv(), &found, sizeof found) == 0, "no trims");
        before.gen_on = false;
        struct snap after = take();
        CHECK(adc_ls_state() == ADC_LS_ON && same(&before, &after, true), "all else back with the clock, case %u", k);
    }
    cal_first = false;
    user_state(0);  // the next step gives a generator turned on again back
    CHECK(start(), "%s", selfcal_message());
    run(300);
    selfcal_cancel();
    CHECK(gen_is_on(), "back after a cancel");
}

// Its test pattern reads as a quiet input half a count off
static void pattern(void) {
    power_on();
    unit();
    run(1200);
    CHECK(adc_ls_pattern(true), "on");
    run(200);
    CHECK(!start() && strstr(selfcal_message(), "pattern"), "%s", selfcal_message());
    CHECK(adc_ls_pattern(false), "off");
    run(200);
    CHECK(start(), "%s", selfcal_message());
    run(300);
    CHECK(adc_ls_pattern(true), "on within the step");
    CHECK(finish() && selfcal_state() == SELFCAL_FAILED && ilv_is_zero(scope_ilv()), "%s", selfcal_message());
}

// The bench's delays, which no start looks at: refused while they are in force, and the step under way ends
static void delays(void) {
    power_on();
    unit();
    run(1200);
    CHECK(adc_ls_delays(3, 3) && adc_ls_delays_on() && !scope_can_selfcal(), "set");
    for (unsigned k = 0; k < 2; k++, run(1500)) CHECK(!start() && strstr(selfcal_message(), "delays"), "%s", selfcal_message());
    CHECK(adc_ls_state() == ADC_LS_ON, "up with them");
    adc_ls_bench_end();
    run(1500);
    CHECK(!adc_ls_delays_on() && scope_can_selfcal() && start(), "%s", selfcal_message());
    run(300);
    CHECK(adc_ls_delays(27, 27), "within the step");
    CHECK(finish() && selfcal_state() == SELFCAL_FAILED && ilv_is_zero(scope_ilv()), "%s", selfcal_message());
}

// The image step has nothing to match here: refused before anything is touched, as are trims of halves
static void no_image(void) {
    power_on();
    unit();
    run(1200);
    user_state(0);
    struct snap before = take();
    unsigned w = g.writes;
    CHECK(!selfcal_start(SELFCAL_IMAGE, now) && selfcal_result() == SELFCAL_R_BUSY && strstr(selfcal_message(), "zero step"), "%s", selfcal_message());
    struct ilv_cal c = *scope_ilv();
    c.r[3].d5a = 2;
    CHECK(!scope_set_ilv(&c), "a gain trim");
    c = *scope_ilv(), c.r[3].db3 = 1;
    CHECK(!scope_set_ilv(&c), "an offset trim");
    struct snap after = take();
    CHECK(g.writes == w && gen_is_on() && same(&before, &after, true), "%u writes", g.writes - w);
}

// Stored, applied at the next start before the first capture, on this unit and under this board's image alone
static void restart(void) {
    power_on();
    unit();
    run(1200);
    CHECK(start() && finish() && selfcal_state() == SELFCAL_DONE, "%s", selfcal_message());
    const struct ilv_cal found = *scope_ilv();
    struct settings s;
    memset(&s, 0, sizeof s);
    settings_set_own_trims(&s, &found);
    power_on();
    struct ilv_cal c;
    CHECK(settings_own_trims(&s, &c) && scope_set_ilv(&c) && memcmp(scope_ilv(), &found, sizeof found) == 0, "the record");
    CHECK(scope_set_display(2, true) && scope_set_pos(1, 0) && scope_set_pos(2, 0), "both in the middle");
    for (int r = 0; r < 10; r++) {
        CHECK(scope_set_range_ch(1, r) && scope_set_range_ch(2, r), "range %d", r);
        for (int ch = 1; ch <= 2; ch++)
            CHECK(fabs(g.reg[0x61 + ch] - middle(ch, r) - found.r[r].zero[ch - 1]) <= 1, "CH%d range %d: %04X", ch, r, g.reg[0x61 + ch]);
    }
    scope_set_range_ch(2, 0);
    run(2500);
    CHECK(g.done || g.running, "captures go on");
    CHECK(fabs(g.level[1]) < 0.5 && !g.mess, "CH2 at 10 mV reads %.2f counts", g.level[1]);
    selfcal_reset_trims();
    run(1000);
    CHECK(ilv_is_zero(scope_ilv()) && fabs(g.level[1] + 17.5) < 0.6, "reset: %.2f", g.level[1]);

    static uint8_t other[0x674];  // another unit: refused
    memcpy(other, stock_record, sizeof other);
    other[0x300] ^= 1;
    boot(other, SCOPE_HW_ID0_IS, SCOPE_HW_FEATURES_LS);
    CHECK(scope_ilv_foreign(&c) && !scope_set_ilv(&c), "another unit's");
    static const struct { uint16_t id0, features; } img[] = {{0x1234, 0}, {SCOPE_HW_ID0_IS, 0x01FF}};  // stock's, the HDS25's
    for (unsigned k = 0; k < 2; k++) {
        boot(stock_record, img[k].id0, img[k].features);
        run(20);  // the generator's own at its start, and gwfault.c's: the count of stops goes on here over a start
        unsigned w = g.writes;
        CHECK(scope_set_ilv(&c) && memcmp(scope_ilv(), &found, sizeof found) == 0, "kept to be stored");
        run(100);
        CHECK(!scope_can_selfcal() && !start() && strstr(selfcal_message(), "FPGA image") && g.writes == w, "%u writes: %s", g.writes - w,
              selfcal_message());
    }
}

int main(void) {
    whole();
    slow_loop();
    limits();
    cancels();
    clock_stops();
    pattern();
    delays();
    no_image();
    restart();
    printf("test_ls_selfcal: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
