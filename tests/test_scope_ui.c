// scope_ui.c on scope.c and scope_keys.c with a fake FPGA (as test_scope_keys); Auto Setup, Self calibration, decode,
// generator and menus stubbed, refs_app.c real on references in RAM. Its ui_scope_draw is spy_scope_draw here: the test
// sees each view drawn, every band of a frame alike. Span Record read again after a pan; under our backend (the fake's
// IDs) the references in the gateware's slots, and all on the frame with its trace layer off.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "autoset.h"
#include "battery.h"
#include "decode_scpi.h"
#include "deepread.h"
#include "gen.h"
#include "gen_ui.h"
#include "keys.h"
#include "lcd.h"
#include "modes.h"
#include "powermgr.h"
#include "refs.h"
#include "refs_app.h"
#include "res.h"
#include "scope.h"
#include "scope_ui.h"
#include "selfcal.h"
#include "selfcal_ui.h"
#include "settings.h"
#include "sysmenu.h"
#include "uart_scpi.h"
#include "ui/menu_scope.h"
#include "ui/scope_screen.h"
#include "ui_time.h"
#include "usb.h"
#include "wav_calc.h"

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

// The fake FPGA and board (test_scope_keys.c's)
uint8_t rec_image[0x674];
static uint16_t regs[256];
static bool ours;          // our gateware's IDs and map: scope_init picks its backend
static unsigned ref_data;  // REF_DATA (DB) writes
static uint16_t acq_status;  // ours: ACQ_STATUS (1A); 0 never ready
void fpga_write(uint8_t index, uint16_t value) {
    regs[index] = value;
    ref_data += index == 0xDB;
}
uint16_t fpga_read(uint8_t index) {
    if (ours && (index == 0x00 || index == 0x04 || index == 0x49 || index == 0x05))
        return index == 0x00 ? 0x4648 : index == 0x04 ? 0x4453 : 1;
    if (ours && index == 0x1A) return acq_status;
    return index == 0x3B || index == 0x4E ? 1 : index == 0x62 || index == 0x63 || index == 0x03 ? regs[index] : 0;
}
static uint32_t clock_ms;  // a millisecond a call; a test may jump it
uint32_t board_millis(void) { return clock_ms++; }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

// What the screen drew last; a band whose view differs from its frame's first (paint must be pure)
static ui_scope_view_t drawn;
static const ui_menu_t *drawn_menu;
static unsigned draws, band, bands_differ;
void spy_scope_draw(const ui_scope_view_t *v, const ui_menu_t *menu) {
    if (band++ && memcmp(&drawn, v, sizeof drawn)) bands_differ++;
    drawn = *v;
    drawn_menu = menu;
    draws++;
    ui_scope_draw(v, menu);
}

// The stubbed neighbours: what the tests steer
static bool autoset_on, selfcal_on, selfcal_box;
static int autoset_cancels, selfcal_keys;
static enum decode_proto proto;

bool autoset_active(void) { return autoset_on; }
void autoset_cancel(void) {
    autoset_on = false;
    autoset_cancels++;
}
void autoset_start(uint32_t now) { (void)now, autoset_on = true; }
bool autoset_poll(uint32_t now, char *toast, size_t n) { return (void)now, (void)toast, (void)n, false; }
int autoset_progress(void) { return 500; }
bool selfcal_active(void) { return selfcal_on; }
void selfcal_cancel(void) { selfcal_on = false; }
bool selfcal_poll(uint32_t now) { return (void)now, false; }
int selfcal_progress(void) { return 500; }
const char *selfcal_title(void) { return "Zero offset 1/10"; }
void selfcal_ui_ask(void) {}
void selfcal_ui_results(void) {}
void selfcal_ui_reset_ask(void) {}
bool selfcal_ui_shown(void) { return selfcal_box; }
void selfcal_ui_key(int key, uint32_t now) { (void)key, (void)now, selfcal_keys++; }
bool selfcal_ui_start(enum selfcal_step step, uint32_t now, bool from_menu) {
    return (void)step, (void)now, (void)from_menu, false;
}
void selfcal_ui_finished(uint32_t now) { (void)now; }
void selfcal_ui_cancelled(void) {}

static uint32_t stat_baud;  // the last decode's rate, for the tag
enum decode_proto decode_proto(void) { return proto; }
void decode_set_proto(enum decode_proto p) { proto = p; }
static unsigned decodes;  // decode_capture calls
int decode_capture(void) {
    decodes++;
    return 0;
}
void decode_status(struct decode_status *s) {
    memset(s, 0, sizeof *s);
    s->proto = proto;
    s->baud = stat_baud;
}
unsigned decode_items(const struct dec_item **items) { return *items = 0, 0; }
void decode_item_text(char *out, size_t cap, const struct dec_item *it, enum decode_proto p) {
    (void)cap, (void)it, (void)p, out[0] = 0;
}
void decode_label_text(char *out, size_t cap, const struct dec_label *l, enum decode_proto p) {
    (void)cap, (void)l, (void)p, out[0] = 0;
}
unsigned decode_labels(struct dec_label *out, unsigned max) { return (void)out, (void)max, 0; }
uint32_t decode_baud(void) { return 0; }
void decode_set_baud(uint32_t baud) { (void)baud; }
int decode_source(void) { return 1; }
void decode_set_source(int ch) { (void)ch; }
bool decode_rx(void) { return false; }
void decode_set_rx(bool rx) { (void)rx; }
static int8_t deep[DEEP_BUF_LEN];
static bool may_read;  // the record buffer free
static unsigned deep_reads;
static uint32_t shown_first, read_first;  // a longer record's 8000 on the screen (deep_shown_first); the last read's
int8_t *deep_buffer(void) { return deep; }
int deep_read_at(int ch, int8_t *dst, uint32_t first, unsigned n) {
    (void)ch, (void)dst;
    deep_reads++;
    read_first = first;
    return (int)n;
}
uint32_t deep_shown_first(unsigned n) { return (void)n, shown_first; }
bool res_record_may_read(void) { return may_read; }
void wav_measure(const int8_t *rec, uint32_t first, uint32_t end, float rate, float vdiv, int pos, struct wav_meas *m) {
    (void)rec, (void)first, (void)end, (void)rate, (void)vdiv, (void)pos;
    memset(m, 0, sizeof *m);
}

// refs.h over RAM (test_refs.c covers the flash)
static int8_t ref_pts[REF_SLOTS][REF_POINTS];
static struct ref_info ref_inf[REF_SLOTS];
static bool ref_held[REF_SLOTS];
static uint32_t ref_sig = 1;
bool refs_valid(unsigned n) { return n < REF_SLOTS && ref_held[n]; }
bool refs_info(unsigned n, struct ref_info *i) {
    if (!refs_valid(n)) return false;
    *i = ref_inf[n];
    return true;
}
enum ref_result refs_save(unsigned n, const struct ref_info *i, const int8_t *pts) {
    memcpy(ref_pts[n], pts, REF_POINTS);
    ref_inf[n] = *i;
    ref_held[n] = true;
    ref_sig++;
    return REF_OK;
}
enum ref_result refs_clear(unsigned n) {
    ref_held[n] = false;
    ref_sig++;
    return REF_OK;
}
bool refs_read(unsigned n, unsigned off, int8_t *buf, unsigned len) {
    if (!refs_valid(n) || off + len > REF_POINTS) return false;
    memcpy(buf, ref_pts[n] + off, len);
    return true;
}
uint32_t refs_signature(void) { return ref_sig; }

enum gen_shape gen_shape_now(void) { return GEN_SINE; }
bool gen_set_arb(int w) { return (void)w, true; }
int gen_arb(void) { return 0; }
bool gen_set_user(void) { return false; }  // no host table here
bool gen_user(void) { return false; }
double gen_out_freq(void) { return 1000; }
bool gen_set_load(unsigned ohm) { return (void)ohm, true; }
unsigned gen_load_ohm(void) { return 0; }
void gen_output(bool on) { (void)on; }
bool gen_is_on(void) { return false; }
bool gen_present(void) { return true; }
bool gen_levels_fixed(void) { return false; }
double gen_freq(void) { return 1000; }
long gen_amplitude_mv(void) { return 1000; }
long gen_offset_mv(void) { return 0; }
int32_t gen_ui_value(uint8_t row) { return (void)row, 0; }
void gen_ui_apply(uint8_t row, int32_t v) { (void)row, (void)v; }
void gen_ui_shape(enum gen_shape s) { (void)s; }

int battery_percent(void) { return 80; }
bool battery_charging(void) { return false; }
bool powermgr_battery_low(void) { return false; }
bool usb_configured(void) { return false; }
bool uart_scpi_host_recent(uint32_t now_ms) { return (void)now_ms, false; }
enum app_mode modes_current(void) { return MODE_SCOPE; }
void modes_send_palette(uint16_t cd) { (void)cd; }
void ui_time_begin(int screen) { (void)screen; }
void ui_time_end(int screen) { (void)screen; }
void lcd_frame_begin(void) { band = 0; }
void lcd_frame_rows(const uint8_t *rows, unsigned bytes) { (void)rows, (void)bytes; }
void lcd_frame_end(void) {}
void settings_defaults(void) {}
const char sysmenu_defaults_text[] = "Restore defaults?";
void sysmenu_init(const char *version) { (void)version; }
const char *sysmenu_about(void) { return ""; }
bool sysmenu_about_tick(const char *shown) { return (void)shown, false; }
bool sysmenu_get(uint16_t id, int32_t *v) { return (void)id, (void)v, false; }
bool sysmenu_set(uint16_t id, int32_t v) { return (void)id, (void)v, false; }

static uint32_t now = 10000;

// The next frame: past the screen's 50 ms between draws, redrawn even when nothing changed
static void frame(void) {
    now += 60;
    scope_ui_redraw();
    unsigned before = draws;
    scope_ui_poll(now);
    CHECK(draws > before, "a frame at %u ms", (unsigned)now);
}

static void key(int k) {
    now += 60;
    scope_ui_key(k, now);
}

// Back closes the decode table (View back to Strip); Auto Setup and a decoder that is off keep it
static void test_back_table(void) {
    proto = DECODE_UART;
    scope_ui_set_dec_table(true);
    frame();
    CHECK(drawn.dec_table && drawn.key_sel == 0, "the table is shown and owns the arrows");
    key(KEY_BACK);
    frame();
    CHECK(!scope_ui_dec_table() && !drawn.dec_table, "Back: View is Strip again");
    CHECK(drawn.key_sel != 0, "the arrows are the soft key's again");

    scope_ui_set_dec_table(true);
    autoset_on = true;
    key(KEY_BACK);
    CHECK(autoset_cancels == 1 && scope_ui_dec_table(), "Back stops Auto Setup first, the table stays");
    key(KEY_BACK);
    CHECK(!scope_ui_dec_table(), "the next Back closes it");

    scope_ui_set_dec_table(true);
    proto = DECODE_OFF;
    key(KEY_BACK);
    CHECK(scope_ui_dec_table(), "no decoder: no table shown, Back leaves the setting");
    scope_ui_set_dec_table(false);
}

// The tag: UART's baud in full, CAN's bit rate as the Bit rate menu has it
static void test_tag(void) {
    static const struct {
        enum decode_proto p;
        uint32_t baud;
        const char *tag;
    } t[] = {{DECODE_UART, 115200, "UART 115200"}, {DECODE_CAN, 500000, "CAN 500k"}, {DECODE_CAN, 83333, "CAN 83.333k"},
             {DECODE_CAN, 1000000, "CAN 1M"}, {DECODE_CAN, 1250000, "CAN 1.25M"}, {DECODE_CAN, 0, "CAN"}};
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        proto = t[i].p, stat_baud = t[i].baud;
        frame();
        CHECK(!strcmp(drawn.decode, t[i].tag), "tag \"%s\", want \"%s\"", drawn.decode, t[i].tag);
    }
    proto = DECODE_OFF, stat_baud = 0;
}

// The cards: 4 s after an F-key or arrow, on whatever the clock reads, never after 2^31 ms without a key
static void test_cards_timer(void) {
    frame();
    CHECK(!drawn.cards, "no key yet: no cards");
    key(KEY_F1);
    uint32_t t0 = now;
    frame();
    CHECK(drawn.cards, "F1: the cards");
    now = t0 + 3950 - 60;  // frames 50 ms apart at least
    frame();
    CHECK(drawn.cards, "still at 3.95 s");
    now = t0 + 4000 - 60;
    frame();
    CHECK(!drawn.cards, "gone at 4 s");

    now = t0 + 0x80000000U;  // 24.8 days on, no key meanwhile
    frame();
    CHECK(!drawn.cards, "no cards by themselves after 2^31 ms");
    now = t0 + 0xC0000000U;
    frame();
    CHECK(!drawn.cards, "nor later");

    now = 0xFFFFF800U;  // a key 2 s before the clock wraps
    key(KEY_UP);
    t0 = now;
    now = 0xFFFFFFF0U;
    frame();
    CHECK(drawn.cards, "the cards before the wrap");
    now = t0 + 3000;  // past zero
    frame();
    CHECK(drawn.cards, "and after it");
    now = t0 + 4100;
    frame();
    CHECK(!drawn.cards, "gone 4 s after the key across the wrap");
    now = 10000;
}

// No cards under a message or progress box: the trim results' table reaches into their rows (UI_KEYS_Y)
static void test_cards_boxes(void) {
    selfcal_box = true;  // Trim results: selfcal_ui.c takes the keys, the box stays
    scope_ui_msg("Trim results", "CH1 ...", NULL);
    frame();
    int before = selfcal_keys;
    key(KEY_UP);
    key(KEY_F2);
    frame();
    CHECK(selfcal_keys == before + 2 && drawn.msg_title, "the box has the keys");
    CHECK(!drawn.cards, "an arrow or F-key under the box brings no cards");

    scope_ui_msg_close();
    selfcal_box = false;
    key(KEY_F1);
    frame();
    CHECK(drawn.cards, "the cards up");
    selfcal_box = true;
    scope_ui_msg("Trim results", "CH1 ...", NULL);
    frame();
    CHECK(drawn.msg_title && !drawn.cards, "a box opening takes the cards away");
    scope_ui_msg_close();
    selfcal_box = false;
    frame();
    CHECK(!drawn.cards, "and they stay away once it closes");

    scope_ui_msg("About", "", NULL);  // any key closes this one: that key brings no cards either
    frame();
    key(KEY_F1);
    frame();
    CHECK(!drawn.msg_title && !drawn.cards, "the key that closed the box");

    autoset_on = true;  // the progress box
    key(KEY_F1);
    key(KEY_RIGHT);
    frame();
    CHECK(drawn.prog_title[0] && !drawn.cards, "Auto Setup's box: no cards");
    autoset_on = false;
    frame();
    CHECK(!drawn.cards, "none after it");
}

// Span Record: the stopped record's 8000 shown read once, again after a pan moved them (a longer record's), not before
static void test_span_pan(void) {
    scope_run(false);
    scope_ui_set_span_record(true);
    may_read = true;
    deep_reads = 0;
    shown_first = 0;
    for (int k = 0; k < 3; k++, now += 500) frame();
    CHECK(deep_reads == 1 && read_first == 0 && drawn.meas_record, "the record read once: %u reads", deep_reads);
    shown_first = 25000;  // panned: other values on the screen, same stop, channel and V/div
    for (int k = 0; k < 3; k++, now += 500) frame();
    CHECK(deep_reads == 2 && read_first == 25000, "the pan's 8000 read: %u reads, from %u", deep_reads,
          (unsigned)read_first);
    scope_ui_set_span_record(false);
    may_read = false;
    shown_first = 0;
    scope_run(true);
}

// Under our backend: scope_ui.c's fill through refs_app_layer puts R1 and R2 in the slots (600 REF_DATA writes,
// REF_SHOW 3) and R3 on the frame; a Single armed turns the trace layer off: all three on the frame, REF_SHOW 0,
// nothing loaded; back on, the slots again without a load
static void test_refs_ours(void) {
    ours = true;
    scope_init();
    scope_ui_init("test");
    for (unsigned n = 0; n < 3; n++) {
        int8_t pts[REF_POINTS];
        memset(pts, (int)(20 * n) - 20, sizeof pts);
        struct ref_info i = {0, 1, 4, 0, 9, 0, 0};
        CHECK(refs_save(n, &i, pts) == REF_OK, "R%u saved", n + 1);
        refs_app_show(n, true);
    }
    ref_data = 0;
    frame();
    CHECK(drawn.refs == 7 && drawn.ref_below == 3 && regs[0xD9] == 3 && ref_data == 600,
          "R1-R3: below %02X, REF_SHOW %u, %u REF_DATA writes", drawn.ref_below, regs[0xD9], ref_data);
    scope_set_sweep(SCOPE_SWEEP_SINGLE);
    frame();
    CHECK(regs[0x03] == 1 && drawn.ref_below == 0 && regs[0xD9] == 0 && ref_data == 600,
          "the layer off: below %02X, REF_SHOW %u", drawn.ref_below, regs[0xD9]);
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    frame();
    CHECK(regs[0x03] == 3 && drawn.ref_below == 3 && regs[0xD9] == 3 && ref_data == 600,
          "the layer on: below %02X, REF_SHOW %u, %u writes", drawn.ref_below, regs[0xD9], ref_data);
    for (unsigned n = 0; n < 3; n++) refs_app_show(n, false);
    ours = false;
}

// Review of 316c12f7: the decoder's tick reads no record while a capture over the shown one runs (ours, 64K) or a Stop
// waits for it; the fake's ACQ_STATUS never says ready, so it does run once the scope is stopped
static void test_decode_busy(void) {
    ours = true;
    scope_init();
    scope_settled();
    scope_ui_init("test");
    proto = DECODE_UART;
    CHECK(scope_set_depth(65536), "64K");
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    for (int k = 0; k < 2000 && !scope_busy_ms(); k++) scope_poll();  // the attenuators settle (a ms a clock read)
    decodes = 0;
    for (int k = 0; k < 6; k++, now += 500) frame();
    CHECK(scope_busy_ms() && decodes == 0, "running: %u decodes during the capture", decodes);
    scope_run(false);
    struct scope_info si;
    scope_info(&si);
    for (int k = 0; k < 4; k++, now += 500) frame();
    CHECK(si.stopping && decodes == 0, "a Stop waiting: %u decodes", decodes);
    scope_run(false);
    for (int k = 0; k < 2; k++, now += 500) frame();
    CHECK(decodes > 0, "stopped: %u decodes", decodes);
    proto = DECODE_OFF;
    scope_set_depth(8000);
    ours = false;
}

// Review of c322ef60: a Stop that waits says so, armed with no trigger (Normal past its time) or finishing a capture
static void test_stop_toast(void) {
    ours = true;
    scope_init();
    scope_settled();
    scope_ui_init("test");
    CHECK(scope_set_depth(65536), "64K");
    scope_set_sweep(SCOPE_SWEEP_NORMAL);
    acq_status = 3;  // armed, no trigger
    for (int k = 0; k < 2000 && !scope_busy_ms(); k++) scope_poll();
    clock_ms += scope_fresh_ms() + 100;
    CHECK(scope_busy_ms() == UINT32_MAX, "armed past its time: %u ms", (unsigned)scope_busy_ms());
    scope_run(false);
    frame();
    CHECK(!strcmp(drawn.toast, "Waiting for trigger: Stop again to end"), "toast '%s'", drawn.toast);
    scope_run(false);
    frame();
    scope_set_sweep(SCOPE_SWEEP_AUTO);  // runs: the capture's own time, so the Stop says it is finishing
    for (int k = 0; k < 2000 && !scope_busy_ms(); k++) scope_poll();
    now += 2000;  // the last toast gone
    frame();
    scope_run(false);
    frame();
    CHECK(!strcmp(drawn.toast, "Waiting for capture: Stop again to end"), "toast '%s'", drawn.toast);
    scope_run(false);
    acq_status = 0;
    scope_set_depth(8000);
    ours = false;
}

// Review of c322ef60: a kind other than Edge at 100 ms/div takes triggered 8K records, which a read's restore (a full
// setup) restarts; the decoder's tick waits as the lease does, for a record begun after the last setup
static void test_decode_fresh(void) {
    ours = true;
    scope_init();
    scope_settled();
    scope_ui_init("test");
    struct scope_info si;
    scope_info(&si);
    unsigned tb = 0, tb0 = si.timebase;
    while (tb < scope_timebase_count() && strcmp(scope_timebase_name_of(tb), "100ms") != 0) tb++;
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE) && scope_set_timebase(tb), "Pulse at 100 ms/div");
    scope_set_sweep(SCOPE_SWEEP_AUTO);
    acq_status = 0x1D;  // done, ready, triggered
    for (int k = 0; k < 2000 && !scope_has_record(); k++) scope_poll();
    acq_status = 3;  // the next capture under way, not over the record (8K)
    scope_run(true);  // a full setup
    uint32_t fresh = scope_fresh_ms();
    CHECK(scope_has_record() && scope_busy_ms() == 0 && fresh > 2000, "a record, nothing busy, fresh %u ms",
          (unsigned)fresh);
    proto = DECODE_UART;
    decodes = 0;
    for (uint32_t t = 0; t + 1000 < fresh; t += 500, now += 500, clock_ms += 500) frame();
    CHECK(decodes == 0, "%u decodes before a record could be in", decodes);
    for (int k = 0; k < 4; k++, now += 500, clock_ms += 500) frame();
    CHECK(decodes > 0, "then %u decodes", decodes);
    proto = DECODE_OFF;
    acq_status = 0;
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE) && scope_set_timebase(tb0), "Edge again");
    ours = false;
}

// Review of 3b7d0776, under our backend: a host changing the trigger kind while Lower's number editor is open left it
// on another row of the new kind's page. The rows follow once the editor closes, on the same setting where it stays.
static void test_trig_rows_editing(void) {
    ours = true;
    scope_init();
    scope_ui_init("test");
    CHECK(scope_set_trig_kind(SCOPE_TK_PULSE), "Pulse");
    frame();
    key(KEY_SYSTEM);
    key(KEY_DOWN);
    key(KEY_DOWN);
    key(KEY_RIGHT);  // Trigger: Type, Source, Polarity, Level, When, Lower
    for (int k = 0; k < 5; k++) key(KEY_DOWN);
    key(KEY_RIGHT);
    frame();
    const ui_item_t *it = ui_menu_item(drawn_menu);
    CHECK(drawn_menu->editing && it && it->id == UI_TRIG_TLOW, "Lower's editor open: row %s", it ? it->name : "-");
    CHECK(scope_set_trig_kind(SCOPE_TK_TIMEOUT), "a host's Timeout");
    frame();
    it = ui_menu_item(drawn_menu);
    CHECK(drawn_menu->editing && it && it->id == UI_TRIG_TLOW && !strcmp(it->name, "Lower"),
          "still Lower's editor under it: row %s", it ? it->name : "-");
    key(KEY_UP);
    key(KEY_F1);  // done: the lower time a step up
    frame();
    it = ui_menu_item(drawn_menu);
    CHECK(!drawn_menu->editing && it && it->id == UI_TRIG_TLOW && !strcmp(it->name, "Time"),
          "then Timeout's rows, on Time: row %s", it ? it->name : "-");
    key(KEY_BACK);
    key(KEY_BACK);
    CHECK(scope_set_trig_kind(SCOPE_TK_EDGE) && scope_set_trig_time(false, SCOPE_TRIG_LOW_NS), "back to Edge");
    frame();
    ours = false;
}

int main(void) {
    scope_init();
    scope_ui_init("test");
    frame();
    test_back_table();
    test_tag();
    test_cards_timer();
    test_cards_boxes();
    test_span_pan();
    test_refs_ours();
    test_decode_busy();
    test_decode_fresh();
    test_stop_toast();
    test_trig_rows_editing();
    CHECK(bands_differ == 0, "%u bands drew another view than their frame's first", bands_differ);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
