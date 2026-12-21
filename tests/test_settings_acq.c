// settings.c's Acquire block under stock's gateware (real scope.c on a fake FPGA, the settings ring in RAM): a stored
// Hi-res that stock can't apply is kept while the mode stays, and given up for good once another mode is picked, so
// Sample, Peak, Sample stores Sample (review of 87afb7f9: Hi-res came back). The other modules are stubbed.
// Built with GW_HARNESS (ctest gw_settings): the trigger block under our gateware's Verilated core, applied through
// scope.c's setters into its registers and collected back unchanged, then changes stored (review of 3b7d0776).
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "beep.h"
#include "dataflash.h"
#include "decode_scpi.h"
#include "dflash_report.h"
#include "gen.h"
#include "genwave.h"
#include "logs_app.h"
#include "meter.h"
#include "meter_ui.h"
#include "meterloop.h"
#include "mlog.h"
#include "modes.h"
#include "powermgr.h"
#include "refs_app.h"
#include "scheme.h"
#include "scope.h"
#include "scope_ui.h"
#include "scpi.h"
#include "settings.h"
#include "settings_log.h"
#include "settings_level.h"
#include "settings_record.h"
#include "spi_hw.h"
#include "sysmenu.h"
#include "textwin.h"
#include "trigout.h"
#include "uart_scpi.h"
#ifdef GW_HARNESS
#include "gw_model.h"
#endif

static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

uint8_t rec_image[0x674];
fake_dwt_t fake_dwt;
fake_coredebug_t fake_coredebug;
static uint32_t now;
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }
#ifdef GW_HARNESS
// Our gateware's core: the scope's time is the model's; settings_poll gets the test's own `now`
uint32_t board_millis(void) { return gw_millis(); }
void fpga_write(uint8_t r, uint16_t v) { gw_write(r, v); }
uint16_t fpga_read(uint8_t r) { return gw_read(r); }
#else
// The board and stock's gateware as test_scope_hw's fake answers: ready flags set, no IDs
uint32_t board_millis(void) { return now++; }  // a millisecond a call: stock's waits end
void fpga_write(uint8_t r, uint16_t v) { (void)r, (void)v; }
uint16_t fpga_read(uint8_t r) { return r == 0x3B || r == 0x4E ? 1 : 0; }
#endif
uint32_t rcu_ck_sys(void) { return 120000000U; }

// The data flash: two 4 KB units of the settings ring in RAM
#define UNIT 4096U
static uint8_t ring[2 * UNIT];
static bool ring_erase(uint32_t a) {
    memset(ring + a, 0xFF, UNIT);
    return true;
}
static bool ring_program(uint32_t a, const void *d, size_t n) {
    for (size_t i = 0; i < n; i++) ring[a + i] &= ((const uint8_t *)d)[i];
    return true;
}
static const struct slog_flash ring_fl = {.mem = ring, .page = UNIT, .erase = ring_erase, .program = ring_program};
static struct df_info info = {.state = DF_READY};
const struct df_bus spi_hw_bus;
void spi_hw_init(void) {}
uint32_t spi_hw_hz(void) { return 0; }
void df_init(const struct df_bus *bus) { (void)bus; }
enum df_state df_open(void) { return DF_READY; }
const struct df_info *df_info(void) { return &info; }
const char *df_state_name(enum df_state s) { return (void)s, "ready"; }
const struct slog_flash *df_ring(void) { return &ring_fl; }
bool df_busy(void) { return false; }
size_t dflash_report(char *buf, size_t cap, const char *store, uint32_t sck_hz) {
    return (void)buf, (void)cap, (void)store, (void)sck_hz, 0;
}

// The other modules at their boot state
void beep_set(bool on) { (void)on; }
bool beep_enabled(void) { return false; }
void beep_stop(void) {}
enum decode_proto decode_proto(void) { return DECODE_OFF; }
void decode_set_proto(enum decode_proto p) { (void)p; }
uint32_t decode_baud(void) { return 0; }
void decode_set_baud(uint32_t b) { (void)b; }
int decode_source(void) { return 1; }
void decode_set_source(int ch) { (void)ch; }
bool decode_rx(void) { return false; }
void decode_set_rx(bool rx) { (void)rx; }
long gen_amplitude_mv(void) { return 1000; }
int gen_arb(void) { return 0; }
int gen_duty(void) { return 50; }
double gen_freq(void) { return 1000; }
bool gen_is_on(void) { return false; }
enum trigout_err trigout_set(enum trigout_to to) { return (void)to, TRIGOUT_OK; }
unsigned gen_load_ohm(void) { return 0; }
long gen_offset_mv(void) { return 0; }
void gen_output(bool on) { (void)on; }
static enum gen_shape shape_now = GEN_SINE;
static bool ascii;
bool gen_select_shape(enum gen_shape s) { return shape_now = s, true; }
bool decode_ascii(void) { return ascii; }
void decode_set_ascii(bool on) { ascii = on; }
bool gen_set_amplitude(long mv) { return (void)mv, true; }
bool gen_set_arb(int w) { return (void)w, true; }
bool gen_set_duty(int p) { return (void)p, true; }
bool gen_set_freq(double hz) { return (void)hz, true; }
bool gen_set_load(unsigned ohm) { return (void)ohm, true; }
bool gen_set_offset(long mv) { return (void)mv, true; }
bool gen_set_symmetry(int p) { return (void)p, true; }
enum gen_shape gen_shape_now(void) { return shape_now; }
int gen_symmetry(void) { return 50; }
const char *const genwave_names[] = {"sine", 0};
unsigned logs_app_interval(void) { return 0; }
void logs_app_set_interval(unsigned i) { (void)i; }
bool meter_diode_beep(void) { return false; }
bool meter_is_current(enum meter_func f) { return (void)f, false; }
enum meter_func meter_saved_func(void) { return METER_DCV; }
void meter_set_diode_beep(bool on) { (void)on; }
void meter_set_resume(enum meter_func f) { (void)f; }
unsigned meter_ui_dbm_ref(void) { return 0; }
unsigned meter_ui_hv_colour(void) { return 0; }
bool meter_ui_hv_on(void) { return true; }
unsigned meter_ui_hv_volts(bool ac) { return ac ? METER_HV_AC : METER_HV_DC; }
static struct meterloop loop_cfg = METERLOOP_DEFAULT;
const struct meterloop *meter_ui_loop_settings(void) { return &loop_cfg; }
void meter_ui_set_loop_settings(const struct meterloop *c) { loop_cfg = *c; }
bool meter_ui_set_dbm_ref(unsigned r) { return (void)r, true; }
bool meter_ui_set_hv_colour(unsigned c) { return (void)c, true; }
void meter_ui_set_hv_on(bool on) { (void)on; }
bool meter_ui_set_hv_volts(bool ac, unsigned v) { return (void)ac, (void)v, true; }
void meter_ui_set_trend_span(uint8_t s) { (void)s; }
uint8_t meter_ui_trend_span(void) { return METER_SPAN_DEFAULT; }
const char *mlog_interval_name(unsigned i) { return (void)i, "1 s"; }
enum app_mode modes_current(void) { return MODE_SCOPE; }
const char *modes_name(enum app_mode m) { return (void)m, "OSC"; }
int powermgr_autooff(void) { return 0; }
int powermgr_brightness(void) { return 5; }
int powermgr_dim(void) { return 0; }
void powermgr_set_autooff(int c) { (void)c; }
void powermgr_set_brightness(int l) { (void)l; }
void powermgr_set_dim(int c) { (void)c; }
void powermgr_set_wake(int c) { (void)c; }
int powermgr_wake(void) { return 0; }
void refs_app_restore(uint16_t v) { (void)v; }
uint16_t refs_app_state(void) { return 0; }
bool scheme_contrast(void) { return false; }
bool scope_ui_dec_table(void) { return false; }
bool scope_ui_grid(void) { return true; }
bool scope_ui_meas_both(void) { return false; }
void scope_ui_prefs(uint16_t *m, uint8_t *ch, bool *r) { *m = 0, *ch = 1, *r = false; }
void scope_ui_set_dec_table(bool on) { (void)on; }
void scope_ui_set_grid(bool on) { (void)on; }
void scope_ui_set_meas_both(bool on) { (void)on; }
void scope_ui_set_prefs(uint16_t m, uint8_t ch, bool r) { (void)m, (void)ch, (void)r; }
void scope_ui_set_single_save(bool on) { (void)on; }
void scope_ui_set_span_record(bool on) { (void)on; }
bool scope_ui_single_save(void) { return false; }
bool scope_ui_span_record(void) { return false; }
uint32_t scpi_lines(void) { return 0; }
void sysmenu_set_scheme(bool c) { (void)c; }
uint32_t uart_scpi_lines(void) { return 0; }

// A value of settings_text, KEY ending in '='
static const char *text_value(const char *key) {
    static uint8_t text[4096];
    static char v[32];
    struct tw w;
    memset(text, 0, sizeof text);
    tw_init(&w, text, 0, sizeof text - 1);
    settings_text(&w);
    const char *p = strstr((const char *)text, key);
    size_t n = 0;
    for (p = p ? p + strlen(key) : ""; p[n] && p[n] != '\n' && n + 1 < sizeof v; n++) v[n] = p[n];
    v[n] = 0;
    return v;
}

static const char *mode_text(void) { return text_value("acquire_mode="); }

// The newest record in the ring, its Acquire byte and its trigger block
static struct settings stored_rec(void) {
    struct settings s;
    uint16_t len;
    memset(&s, 0, sizeof s);
    CHECK(slog_read_any(&ring_fl, SETTINGS_VERSION, &s, sizeof s, &len) && len == sizeof s);
    return s;
}
static uint8_t stored_acq(void) {
    struct settings s = stored_rec();
    return settings_acq(&s);
}
static struct settings_trig stored_trig(void) { return stored_rec().trig; }

// Self calibration's trims of the newest record in the ring: found under stock's gateware, and under ours
static void stored_trims(struct ilv_cal *stock, struct ilv_cal *ours) {
    struct settings s;
    uint16_t len;
    memset(&s, 0, sizeof s);
    CHECK(slog_read_any(&ring_fl, SETTINGS_VERSION, &s, sizeof s, &len) && len == sizeof s);
    *stock = s.ilv;
    CHECK(settings_own_trims(&s, ours));
}

// A save: SETTINGS_SAVE_MS without a change, quiet
static void settle(void) {
    for (int k = 0; k < 20; k++) {
        now += 500;
        settings_poll(now, true);
    }
}

// A record as our gateware leaves it: the core, Hi-res and 32K
static void base_record(struct settings *s) {
    memset(s, 0, sizeof *s);
    s->timebase = 16, s->ch1_range = 6, s->ch2_range = 3, s->trig_source = 1, s->meas_ch = 1, s->brightness = 5;
    s->gen_duty = 50, s->gen_symmetry = 50, s->gen_freq_hz = 1000, s->gen_amp_mv = 1000, s->dec_source = 1;
    s->trend_span = METER_SPAN_DEFAULT;
    settings_set_acq(s, 3 | SETTINGS_A_HRES);
    s->persist = 1;
    s->avg = 5;  // 32 averages, not the mode
    s->segs = 7;  // 200 segments
    // Trims of both gatewares on this unit, different on purpose
    struct ilv_cal ours = {0};
    uint32_t tag = scope_unit_tag();
    for (int i = 0; i < 3; i++) s->ilv.unit[i] = ours.unit[i] = (uint8_t)(tag >> 8 * i);
    s->ilv.r[6] = (struct ilv_trim){.d5a = 13, .zero = {40, -60}};
    ours.r[6] = (struct ilv_trim){.d5a = -5, .zero = {-7, 9}};
    settings_set_own_trims(s, &ours);
}

// The running gateware's trims applied, changed, stored; the other's never applied and stored as they were, over a
// save and Restore defaults
static void trims_kept_apart(const struct settings *was) {
    bool own = scope_own_trims();
    struct ilv_cal stock, ours, set = *scope_ilv();
    CHECK(scope_ilv()->r[6].d5a == (own ? -5 : 13) && scope_ilv()->r[6].zero[1] == (own ? 9 : -60));
    set.r[6].d5a = 2;
    CHECK(scope_set_ilv(&set));
    settle();
    stored_trims(&stock, &ours);
    printf("trims stored: stock's %d, ours %d\n", stock.r[6].d5a, ours.r[6].d5a);
    CHECK((own ? ours : stock).r[6].d5a == 2);
    struct ilv_cal other;
    settings_own_trims(was, &other);
    if (own) CHECK(memcmp(&stock, &was->ilv, sizeof stock) == 0);
    else CHECK(memcmp(&ours, &other, sizeof ours) == 0);
    settings_defaults();
    struct ilv_cal stock2, ours2;
    stored_trims(&stock2, &ours2);
    CHECK(memcmp(&stock, &stock2, sizeof stock) == 0 && memcmp(&ours, &ours2, sizeof ours) == 0);
    CHECK(scope_ilv()->r[6].d5a == 2);
}

// The blocks after the trims: set through their modules, stored, loaded; a 232-byte record of the build before gives the
// defaults, which are stored as zeros
static void later_blocks(struct settings s) {
    static const struct settings zero;
    const size_t at = offsetof(struct settings, loop_low), n = sizeof s - at;
    loop_cfg = (struct meterloop){-400, 1250, 3, METERLOOP_F_NAMUR};
    shape_now = GEN_TRI, ascii = true;  // stored as the ramp for older builds, with the switch
    settle();
    struct settings got = stored_rec();
    CHECK(got.loop_low == -400 && got.loop_high == 250 && got.loop_unit == 3 && got.loop_flags == METERLOOP_F_NAMUR);
    CHECK(strcmp(text_value("meter_loop_high_tenths="), "1250") == 0);
    CHECK(got.gen_shape == GEN_RAMP && got.gen_tri == 1 && got.dec_ascii == 1);
    CHECK(strcmp(text_value("generator_shape="), "triangle") == 0 && strcmp(text_value("decode_format="), "ascii") == 0);
    shape_now = GEN_SINE, ascii = false;
    loop_cfg = (struct meterloop)METERLOOP_DEFAULT;  // a power-on: the module's boot state, then the record
    settings_init(MODE_SCOPE);
    CHECK(loop_cfg.low == -400 && loop_cfg.high == 1250 && loop_cfg.unit == 3 && loop_cfg.flags == METERLOOP_F_NAMUR);
    CHECK(shape_now == GEN_TRI && ascii);
    settings_defaults();
    got = stored_rec();
    CHECK(loop_cfg.low == 0 && loop_cfg.high == 1000 && memcmp((char *)&got + at, (const char *)&zero + at, n) == 0);
    CHECK(shape_now == GEN_SINE && !ascii);
    s.gen_shape = GEN_RAMP, s.gen_tri = 1, s.dec_ascii = 1;  // past the 232 bytes written: the ramp, hex
    CHECK(slog_write(&ring_fl, SETTINGS_VERSION, &s, 232));
    loop_cfg = (struct meterloop)METERLOOP_DEFAULT;
    settings_init(MODE_SCOPE);
    CHECK(loop_cfg.low == 0 && loop_cfg.high == 1000 && shape_now == GEN_RAMP && !ascii);
    scope_set_range_ch(1, 4);  // a change stores this build's length
    settle();
    got = stored_rec();
    CHECK(got.ch1_range == 4 && memcmp(&got.own, &s.own, sizeof s.own) == 0 && memcmp((char *)&got + at, (const char *)&zero + at, n) == 0);
}

#ifdef GW_HARNESS
static uint32_t reg32(uint8_t lo) { return fpga_read(lo) | (uint32_t)fpga_read((uint8_t)(lo + 1)) << 16; }

// Under our gateware: a stored Runt applied into the trigger's registers and collected back byte for byte; then each
// field changed through the setters and stored, and the defaults stored as zeros
int main(void) {
    CHECK(gw_open(NULL));
    while (fpga_read(0x49) != 1) {}  // fpga_wait_ready
    scope_init();
    CHECK(scope_can_trig_kinds());
    memset(ring, 0xFF, sizeof ring);
    struct settings s;
    base_record(&s);
    s.trig = (struct settings_trig){.kind = SCOPE_TK_RUNT, .when = SCOPE_WHEN_INSIDE, .nth = 3, .low_ns = 400,
                                    .up_ns = 9000, .hold_ns = 1000000, .level2 = -12};
    s.trig_ac = 1;
    s.trig_mv = SL_ZERO + 12;  // LF reject's level is AC's
    settings_trig_set_more(&s.trig, SETTINGS_T_ALL);
    settings_trig_seal(&s.trig);
    const struct settings_trig trig_was = s.trig;
    CHECK(slog_write(&ring_fl, SETTINGS_VERSION, &s, sizeof s));
    now = 1000;
    settings_init(MODE_SCOPE);
    struct scope_trigger t;
    scope_trigger(&t);
    CHECK(t.nrej && strcmp(text_value("trigger_noise_reject="), "on") == 0);
    CHECK(t.coupling == SCOPE_TC_LFREJ && fpga_read(0x30) >> 8 == 9 && (int8_t)fpga_read(0x31) == 12 &&
          strcmp(text_value("trigger_coupling="), "lf_reject") == 0);
    CHECK(t.edge == SCOPE_EDGE_EITHER && (fpga_read(0x30) & 3) == 2 && strcmp(text_value("trigger_edge="), "either") == 0);
    CHECK(t.kind == SCOPE_TK_RUNT && t.when == SCOPE_WHEN_INSIDE && t.nth == 3 && t.low_ns == 400 &&
          t.up_ns == 9000 && t.hold_ns == 1000000);
    struct scope_channel c;
    scope_channel(1, &c);
    int64_t count_uv = (int64_t)scope_range_mv(c.range) * c.probe * 1000 / 25;  // a count at the probe tip
    CHECK(t.level2_uv == -12 * count_uv);
    printf("applied: TRG_MODE %04X, HOLD %lu, COUNT %u, LEVEL2 %d, level 2 %lld uV\n", fpga_read(0x30),
           (unsigned long)reg32(0x39), fpga_read(0x3B), (int8_t)fpga_read(0x33), (long long)t.level2_uv);
    CHECK((fpga_read(0x30) >> 4 & 7) == 2 && reg32(0x39) == 125000 && fpga_read(0x3B) == 3);
    CHECK(strcmp(text_value("trigger_type="), "runt") == 0);
    settle();
    struct settings_trig got = stored_trig();
    CHECK(memcmp(&got, &trig_was, sizeof got) == 0);  // nothing changed: collected as applied
    CHECK(scope_acq() == SCOPE_ACQ_HRES && strcmp(mode_text(), "high_resolution") == 0);
    CHECK(stored_acq() == (3 | SETTINGS_A_HRES));  // ours takes the Acquire block too
    CHECK(scope_persist() && stored_rec().persist == 1 && strcmp(text_value("persistence="), "infinite") == 0);
    CHECK(fpga_read(0xDC) & 1);
    CHECK(scope_set_persist(false));
    settle();
    CHECK(stored_rec().persist == 0 && !(fpga_read(0xDC) & 1) && strcmp(text_value("persistence="), "off") == 0);
    CHECK(scope_averages() == 5 && stored_rec().avg == 5 && strcmp(text_value("averages="), "32") == 0);
    CHECK(scope_set_acq(SCOPE_ACQ_AVG) && scope_set_averages(1) && !scope_set_averages(0) && !scope_set_averages(6));
    settle();
    CHECK(stored_rec().avg == (SETTINGS_V_ON | 1) && stored_acq() == 3 && strcmp(mode_text(), "average") == 0);
    CHECK(fpga_read(0x11) & 0x200 && fpga_read(0x28) == 1);
    settings_init(MODE_SCOPE);
    CHECK(scope_acq() == SCOPE_ACQ_AVG && scope_averages() == 1);
    CHECK(scope_set_averages(SCOPE_AVG_LOG2) && scope_set_acq(SCOPE_ACQ_SAMPLE));
    settle();
    CHECK(stored_rec().avg == 0 && !(fpga_read(0x11) & 0x200));  // the default is a zero
    CHECK(scope_segments_value(scope_segments()) == 200 && !scope_segments_on() && stored_rec().segs == 7);
    CHECK(strcmp(text_value("segments="), "200") == 0 && scope_set_segments_n(0) && scope_set_segments(true));
    settle();
    CHECK(stored_rec().segs == 1);
    settings_init(MODE_SCOPE);  // the number kept, the mode not
    CHECK(scope_segments() == 0 && !scope_segments_on() && scope_set_segments_n(SCOPE_SEGS_DEFAULT));
    settle();
    CHECK(stored_rec().segs == 0);
    // Each field through its setter, stored (the limits as set, swapped ones too)
    CHECK(scope_set_trig_kind(SCOPE_TK_SLOPE) && scope_set_trig_when(SCOPE_WHEN_OUTSIDE));
    CHECK(scope_set_trig_time(false, 2500) && scope_set_trig_time(true, 700) && scope_set_holdoff(0) &&
          scope_set_nth(7) && scope_set_trigger2_uv(20 * count_uv));
    settle();
    got = stored_trig();
    printf("stored: kind %u when %u low %lu up %lu hold %lu nth %u level2 %d\n", got.kind, got.when,
           (unsigned long)got.low_ns, (unsigned long)got.up_ns, (unsigned long)got.hold_ns, got.nth, got.level2);
    CHECK(settings_trig_valid(&got) && got.kind == SCOPE_TK_SLOPE && got.when == SCOPE_WHEN_OUTSIDE &&
          got.low_ns == 2500 && got.up_ns == 700 && got.hold_ns == 0 && got.nth == 7 && got.level2 == 20);
    CHECK(fpga_read(0x34) == 3 && reg32(0x35) == 88 && reg32(0x37) == 313);  // 700 ns, 2500 ns sorted
    // The defaults: a block of zeros
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE) && scope_set_trig_when(SCOPE_WHEN_GREATER));
    CHECK(scope_set_trig_time(false, SCOPE_TRIG_LOW_NS) && scope_set_trig_time(true, SCOPE_TRIG_UP_NS) &&
          scope_set_nth(SCOPE_TRIG_NTH_DEFAULT) && scope_set_trigger2_uv(0) && scope_set_noise_reject(false) && scope_set_coupling(SCOPE_TC_DC));
    settle();
    got = stored_trig();
    static const struct settings_trig zero;
    CHECK(memcmp(&got, &zero, sizeof got) == 0);
    trims_kept_apart(&s);
    later_blocks(s);
    gw_close();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
#else
// Persistence: kept as stored where the gateware has none (stock's), till Restore defaults
static void persist_kept(void) {
    CHECK(!scope_can_persist() && !scope_set_persist(true) && !scope_persist() && !scope_clear_display());
    CHECK(stored_rec().persist == 1);
    CHECK(!scope_can_segments() && !scope_set_segments(true) && stored_rec().segs == 7);  // the segments' number too
}

// Average stored as the mode: kept the same way, given up once another mode is picked; its number stays
static void average_kept(struct settings s) {
    CHECK(!scope_can_average() && !scope_set_acq(SCOPE_ACQ_AVG) && !scope_set_averages(2));
    settings_set_acq(&s, 0);
    s.avg = SETTINGS_V_ON | 4;
    CHECK(slog_write(&ring_fl, SETTINGS_VERSION, &s, sizeof s));
    settings_init(MODE_SCOPE);
    scope_set_range_ch(1, 5);
    settle();
    CHECK(scope_acq() == SCOPE_ACQ_SAMPLE && stored_rec().avg == (SETTINGS_V_ON | 4) && strcmp(mode_text(), "average") == 0);
    CHECK(scope_set_acq(SCOPE_ACQ_PEAK));
    settle();
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    settle();
    CHECK(stored_rec().avg == 4 && strcmp(mode_text(), "sample") == 0);
}

// Noise reject, Either and LF reject alone (every other field of the block at its default): kept through saves there too
static void choices_kept(struct settings s) {
    memset(&s.trig, 0, sizeof s.trig);
    settings_trig_set_more(&s.trig, SETTINGS_T_ALL);
    settings_trig_seal(&s.trig);
    CHECK(slog_write(&ring_fl, SETTINGS_VERSION, &s, sizeof s));
    settings_init(MODE_SCOPE);
    for (int k = 0; k < 2; k++) {
        scope_set_range_ch(1, k ? 5 : 3);
        settle();
        struct settings now_s = stored_rec();
        CHECK(now_s.ch1_range == (k ? 5 : 3) && memcmp(&now_s.trig, &s.trig, sizeof s.trig) == 0);
        CHECK(settings_trig_more(&now_s.trig) == SETTINGS_T_ALL && !now_s.trig_falling && now_s.trig_ac == 1);
    }
}

int main(void) {
    scope_init();
    // A record made under our gateware: Hi-res and 32K, saved, then the unit back on stock's
    memset(ring, 0xFF, sizeof ring);
    struct settings s;
    base_record(&s);
    // and our gateware's trigger: a negative runt between two levels, holdoff 1 ms
    s.trig = (struct settings_trig){.kind = SCOPE_TK_RUNT, .when = SCOPE_WHEN_INSIDE, .nth = 3, .low_ns = 400,
                                    .up_ns = 9000, .hold_ns = 1000000, .level2 = -12};
    s.trig_ac = 1;
    settings_trig_set_more(&s.trig, SETTINGS_T_ALL);
    settings_trig_seal(&s.trig);
    const struct settings_trig trig_was = s.trig;
    CHECK(slog_write(&ring_fl, SETTINGS_VERSION, &s, sizeof s));
    now = 1000;
    settings_init(MODE_SCOPE);
    CHECK(!scope_can_hires() && scope_acq() == SCOPE_ACQ_SAMPLE);
    CHECK(strcmp(mode_text(), "high_resolution") == 0);  // kept, not applied
    struct scope_trigger t;
    scope_trigger(&t);
    CHECK(!scope_can_trig_kinds() && t.kind == SCOPE_TK_EDGE && t.hold_ns == 0 && t.nth == SCOPE_TRIG_NTH_DEFAULT);
    CHECK(!t.nrej && !scope_set_noise_reject(true) && scope_set_noise_reject(false));
    CHECK(t.edge == SCOPE_EDGE_RISE && !scope_set_edge(SCOPE_EDGE_EITHER) && !scope_can_either());
    CHECK(t.coupling == SCOPE_TC_AC && !scope_set_coupling(SCOPE_TC_LFREJ));  // AC meanwhile
    settle();
    printf("under stock, the stored Hi-res and 32K: %s, Acquire byte %02X\n", mode_text(), stored_acq());
    CHECK(stored_acq() == (3 | SETTINGS_A_HRES));  // nothing changed: the ring keeps the record as it was
    // Peak picked: Hi-res given up; Sample again: it stays given up, saved as Sample with the length kept
    CHECK(scope_set_acq(SCOPE_ACQ_PEAK));
    CHECK(strcmp(mode_text(), "peak") == 0);
    settle();
    CHECK(stored_acq() == 3);
    CHECK(scope_set_acq(SCOPE_ACQ_SAMPLE));
    printf("Peak, then Sample: %s, Acquire byte %02X\n", mode_text(), stored_acq());
    CHECK(strcmp(mode_text(), "sample") == 0);
    settle();
    CHECK(stored_acq() == 3);
    // Stock's Edge was never stored over the trigger block: two saves later it is the record's, byte for byte
    struct settings_trig now_trig = stored_trig();
    CHECK(memcmp(&now_trig, &trig_was, sizeof now_trig) == 0);
    printf("under stock, the stored Runt trigger kept: kind %u, holdoff %u ns\n", now_trig.kind,
           (unsigned)now_trig.hold_ns);
    persist_kept();
    choices_kept(s);
    average_kept(s);
    trims_kept_apart(&s);
    later_blocks(s);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
#endif
