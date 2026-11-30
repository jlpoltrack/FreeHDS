// Host tests for the UI toolkit: pixel layout, clipping, text width, dirty rows, menu and number editor keys.
#include <stdio.h>
#include <string.h>

#include "keys.h"
#include "ui/fonts.h"
#include "ui/gen_screen.h"
#include "ui/gfx.h"
#include "ui/menu.h"
#include "ui/menu_scope.h"
#include "ui/meter_screen.h"
#include "ui/widgets.h"

static int failures;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            failures++;                                                \
        }                                                              \
    } while (0)

static uint8_t frame[GFX_FRAME_BYTES + 16];  // guard bytes after the frame

static int count(uint8_t c) {
    int n = 0;
    for (int y = 0; y < GFX_H; y++) {
        for (int x = 0; x < GFX_W; x++) {
            n += gfx_get(x, y) == c;
        }
    }
    return n;
}

static void test_layout(void) {
    gfx_clear(0);
    gfx_pixel(0, 0, 0xA);
    gfx_pixel(1, 0, 0x5);
    gfx_pixel(3, 1, 0xC);
    CHECK(frame[0] == 0xA5);  // even column in the high nibble
    CHECK(frame[GFX_W / 2 + 1] == 0x0C);
    CHECK(gfx_get(0, 0) == 0xA && gfx_get(1, 0) == 0x5 && gfx_get(3, 1) == 0xC);
    gfx_pixel(0, 0, 0x13);  // only the low nibble counts
    CHECK(gfx_get(0, 0) == 3);
}

// The FPGA colours its trace and grid from C2 and C7 (fpgashot of image 3): those must stay stock's
static void test_palette(void) {
    CHECK(gfx_rgb565(UI_CH1) == 0xFF20 && UI_CH1 == 5);    // C2
    CHECK(gfx_rgb565(UI_CH2) == 0x6E3E && UI_CH2 == 6);    // C3
    CHECK(gfx_rgb565(UI_FRAME) == 0x4A69 && UI_FRAME == 10);  // C7
    CHECK(gfx_rgb565(UI_WHITE) == 0xFFFF && gfx_rgb565(UI_BLACK) == 0 && gfx_rgb565(UI_PINK) == 0xF396);
}

static void test_fill_edges(void) {
    // Odd and even starts and ends, against plotting pixel by pixel
    for (int x = 0; x < 6; x++) {
        for (int w = 0; w < 7; w++) {
            gfx_clear(0);
            gfx_fill(x, 5, w, 2, 7);
            int ok = 1;
            for (int i = 0; i < 16; i++) {
                ok &= gfx_get(i, 5) == ((i >= x && i < x + w) ? 7 : 0);
                ok &= gfx_get(i, 4) == 0 && gfx_get(i, 7) == 0;
            }
            CHECK(ok);
        }
    }
}

static void test_clipping(void) {
    memset(frame + GFX_FRAME_BYTES, 0x55, 16);
    gfx_clear(0);
    gfx_fill(-50, -50, 1000, 1000, 4);  // whole screen, no overrun
    CHECK(count(4) == GFX_W * GFX_H);
    CHECK(frame[GFX_FRAME_BYTES] == 0x55 && frame[GFX_FRAME_BYTES + 15] == 0x55);
    gfx_clear(0);
    gfx_pixel(-1, 0, 5);
    gfx_pixel(GFX_W, 0, 5);
    gfx_pixel(0, GFX_H, 5);
    gfx_line(-100, -100, 400, 300, 5);
    gfx_hline(-10, 239, 20, 6);
    gfx_vline(319, -5, 10, 6);
    CHECK(count(6) == 10 + 5);  // hline x 0-9 on the last row, vline y 0-4
    CHECK(frame[GFX_FRAME_BYTES] == 0x55);

    gfx_clear(0);
    gfx_clip(10, 20, 30, 40);
    gfx_fill(0, 0, GFX_W, GFX_H, 3);
    CHECK(count(3) == 30 * 40);
    CHECK(gfx_get(10, 20) == 3 && gfx_get(39, 59) == 3 && gfx_get(9, 20) == 0 && gfx_get(40, 59) == 0);
    gfx_line(0, 0, 100, 100, 9);  // diagonal: only x 20-39 inside
    CHECK(count(9) == 20);
    gfx_text(0, 30, "WWWWWWWWWW", &font_medium, 8);
    for (int y = 0; y < GFX_H; y++) {
        CHECK(gfx_get(9, y) != 8 && gfx_get(40, y) != 8);
    }
    gfx_rect_t saved = gfx_clip_get();
    gfx_clip_reset();
    gfx_pixel(0, 0, 1);
    CHECK(gfx_get(0, 0) == 1);
    gfx_clip_set(saved);
    gfx_pixel(0, 0, 2);
    CHECK(gfx_get(0, 0) == 1);
    gfx_clip_reset();

    gfx_clear(0);  // text box cuts at its edges
    gfx_text_box(100, 100, 20, 13, "MMMMMMMM", &font_medium, 5, GFX_LEFT);
    for (int y = 0; y < GFX_H; y++) {
        CHECK(gfx_get(99, y) == 0 && gfx_get(120, y) == 0);
    }
    CHECK(count(5) > 0);
    CHECK(gfx_clip_get().x1 == GFX_W - 1);  // clip restored
}

static void test_text_width(void) {
    CHECK(gfx_text_width("", &font_small) == 0);
    CHECK(gfx_text_width("A", &font_small) == 6);
    CHECK(gfx_text_width("Hello", &font_small) == 30);
    CHECK(gfx_text_width("Hello", &font_medium) == 35);
    CHECK(gfx_text_width(UI_MICRO "s", &font_small) == 12);
    CHECK(gfx_text_width("\x7F", &font_small) == 6);  // unknown: a space's width
    // Proportional large font: digits 36 + 5 spacing, '.' 8 + 5, '-' 30, no spacing after the last glyph
    CHECK(gfx_text_width("8", &font_large) == 36);
    CHECK(gfx_text_width("88", &font_large) == 77);
    CHECK(gfx_text_width("1.5", &font_large) == 36 + 5 + 8 + 5 + 36);
    CHECK(gfx_text_width("-", &font_large) == 30);
    CHECK(gfx_text_scaled(0, 0, "ab", &font_small, 1, 2) == 24);
    int end = gfx_text(10, 10, "Hello", &font_small, 1);
    CHECK(end == 40);
    gfx_clear(0);
    gfx_text(0, 0, "1", &font_large, 7);
    CHECK(count(7) > 100);  // two segments
    gfx_clear(0);
    gfx_text(0, 0, " ", &font_large, 7);
    CHECK(count(7) == 0);
}

static void test_dirty(void) {
    int a, b;
    gfx_dirty_clear();
    CHECK(!gfx_dirty_span(&a, &b));
    gfx_fill(0, 30, 5, 3, 2);
    gfx_pixel(100, 200, 2);
    gfx_pixel(100, 300, 2);  // off screen: no mark
    CHECK(gfx_dirty_span(&a, &b) && a == 30 && b == 200);
    CHECK(gfx_row_dirty(31) && !gfx_row_dirty(33) && !gfx_row_dirty(199) && gfx_row_dirty(200));
    gfx_dirty_clear();
    gfx_clip(0, 0, 10, 10);
    gfx_fill(0, 50, 10, 10, 1);  // fully clipped: no mark
    CHECK(!gfx_dirty_span(0, 0));
    gfx_clip_reset();
    gfx_clear(0);
    CHECK(gfx_dirty_span(&a, &b) && a == 0 && b == GFX_H - 1);
}

static void test_fmt(void) {
    char b[16];
    CHECK(!strcmp(ui_fmt_fixed(b, 0, 0), "0"));
    CHECK(!strcmp(ui_fmt_fixed(b, -1234, 2), "-12.34"));
    CHECK(!strcmp(ui_fmt_fixed(b, 5, 3), "0.005"));
    CHECK(!strcmp(ui_fmt_fixed(b, -5, 1), "-0.5"));
    CHECK(!strcmp(ui_fmt_fixed(b, 2147483647, 0), "2147483647"));
    CHECK(!strcmp(ui_fmt_fixed(b, -2147483647 - 1, 0), "-2147483648"));
    char s[24];
    CHECK(!strcmp(ui_fmt_si(s, 0.48, "V"), "480.0mV"));
    CHECK(!strcmp(ui_fmt_si(s, 1.2346, "V"), "1.235V"));
    CHECK(!strcmp(ui_fmt_si(s, -0.64, "V"), "-640.0mV"));
    CHECK(!strcmp(ui_fmt_si(s, 999.4, "Hz"), "999.4Hz"));
    CHECK(!strcmp(ui_fmt_si(s, 12346, "Hz"), "12.35kHz"));
    CHECK(!strcmp(ui_fmt_si(s, 9.99996, "V"), "10.00V"));  // rounding carries into the next digit
    CHECK(!strcmp(ui_fmt_si(s, 999.96, "Hz"), "1.000kHz"));  // and into the next prefix
    CHECK(!strcmp(ui_fmt_si(s, 2.5e-3, "s"), "2.500ms"));
    CHECK(!strcmp(ui_fmt_si(s, 1e-6, "s"), "1.000" UI_MICRO "s"));
    CHECK(!strcmp(ui_fmt_si(s, 4e-7, "s"), "400.0ns"));
    CHECK(!strcmp(ui_fmt_si(s, 125e6, "S/s"), "125.0MS/s"));
    CHECK(!strcmp(ui_fmt_si(s, 0, "V"), "0.000V"));
    CHECK(!strcmp(ui_fmt_si(s, 1e-16, 0), "0.000"));
    CHECK(!strcmp(ui_fmt_si_short(s, 500e3, "S/s"), "500kS/s"));
    CHECK(!strcmp(ui_fmt_si_short(s, 12.5e6, "S/s"), "12.5MS/s"));
    CHECK(!strcmp(ui_fmt_si_short(s, 1.25, "V"), "1.25V"));
    CHECK(!strcmp(ui_fmt_si_short(s, -0.48, "V"), "-480mV"));
    CHECK(!strcmp(ui_fmt_si_short(s, 0, "V"), "0V"));
    CHECK(!strcmp(ui_fmt_si_short(s, 1000, "Hz"), "1kHz"));
}

static void test_numedit(void) {
    ui_numedit_t e;
    // Trigger level 480 mV: one Down gave -520 mV when the cursor started on the volts digit
    ui_numedit_begin(&e, 480, -10000, 10000, 3, 5, "V");
    CHECK(e.cursor == 1);  // 10 mV, one below the leading digit
    CHECK(ui_numedit_key(&e, KEY_DOWN) == UI_EDIT_CHANGED && e.value == 470);
    CHECK(ui_numedit_key(&e, KEY_LEFT) == UI_EDIT_CHANGED && e.cursor == 2);  // Left: more significant
    CHECK(ui_numedit_key(&e, KEY_LEFT) == UI_EDIT_CHANGED && e.cursor == 3);
    CHECK(ui_numedit_key(&e, KEY_UP) == UI_EDIT_CHANGED && e.value == 1470);
    CHECK(ui_numedit_key(&e, KEY_RIGHT) == UI_EDIT_CHANGED && e.cursor == 2);  // Right: less significant
    ui_numedit_key(&e, KEY_DOWN);
    CHECK(e.value == 1370);
    for (int i = 0; i < 20; i++) {
        ui_numedit_key(&e, KEY_RIGHT);
    }
    CHECK(e.cursor == 0 && ui_numedit_key(&e, KEY_RIGHT) == UI_EDIT_NONE);
    ui_numedit_key(&e, KEY_UP);
    CHECK(e.value == 1371);
    for (int i = 0; i < 20; i++) {
        ui_numedit_key(&e, KEY_LEFT);
    }
    CHECK(e.cursor == 4 && ui_numedit_key(&e, KEY_LEFT) == UI_EDIT_NONE);
    for (int i = 0; i < 20; i++) {
        ui_numedit_key(&e, KEY_UP);
    }
    CHECK(e.value == 10000);  // clamped at max
    CHECK(ui_numedit_key(&e, KEY_UP) == UI_EDIT_NONE);
    ui_numedit_key(&e, KEY_F2);
    CHECK(e.value == -10000);
    CHECK(ui_numedit_key(&e, KEY_MODE) == UI_EDIT_NONE);
    CHECK(ui_numedit_key(&e, KEY_BACK) == UI_EDIT_CANCEL && e.value == 480);
    ui_numedit_begin(&e, 7, 1, 10, 0, 2, 0);
    ui_numedit_key(&e, KEY_F2);  // no sign: unchanged
    CHECK(e.value == 7);
    CHECK(ui_numedit_key(&e, KEY_F1) == UI_EDIT_DONE);
    // Start digit: from 0 two below the limits' leading digit; never past the digits the limits reach
    ui_numedit_begin(&e, 0, -2500, 2500, 3, 4, "V");
    CHECK(e.cursor == 1);  // 10 mV
    ui_numedit_begin(&e, 1000, 1, 10000000, 0, 8, "Hz");
    CHECK(e.cursor == 2);  // 100 Hz
    ui_numedit_begin(&e, 5, 1, 10, 0, 2, 0);
    CHECK(e.cursor == 0);
    for (int i = 0; i < 5; i++) {
        ui_numedit_key(&e, KEY_LEFT);
    }
    CHECK(e.cursor == 1);
    ui_numedit_begin(&e, 300, 0, 400, 0, 6, 0);
    for (int i = 0; i < 9; i++) {
        ui_numedit_key(&e, KEY_LEFT);
    }
    CHECK(e.cursor == 2);  // max 400: the thousands digit can't change anything
    ui_numedit_begin(&e, -2147483647 - 1, -2147483647 - 1, 2147483647, 0, 9, 0);
    CHECK(e.cursor == 8);
}

// Meter screen helpers: unit glyphs and the bar graph's share of the range
static void test_meter_screen(void) {
    char b[16];
    ui_meter_text(b, sizeof b, "kOHM");
    CHECK(!strcmp(b, "k" UI_OHM));
    ui_meter_text(b, sizeof b, "2M\xCE\xA9");
    CHECK(!strcmp(b, "2M" UI_OHM));
    ui_meter_text(b, sizeof b, "2.000 uF");
    CHECK(!strcmp(b, "2.000 " UI_MICRO "F"));
    ui_meter_text(b, 4, "200mV");
    CHECK(!strcmp(b, "200"));
    CHECK(ui_meter_permille(12.345, "20V") == 617);
    CHECK(ui_meter_permille(-0.1, "200mV") == 500);
    CHECK(ui_meter_permille(1500, "2k\xCE\xA9") == 750);
    CHECK(ui_meter_permille(5e-6, "20uF") == 250);
    CHECK(ui_meter_permille(30, "10A") == 1000);
    CHECK(ui_meter_permille(0.5, " ") == -1 && ui_meter_permille(0.5, 0) == -1);
    CHECK(ui_meter_permille(__builtin_nan(""), "2V") == -1);

    ui_meter_view_t v;
    memset(&v, 0, sizeof v);
    v.current = true;
    v.title = "DC, 10 A input";
    v.bar = -1;
    v.key_sel = -1;
    memset(frame + GFX_FRAME_BYTES, 0x55, 16);
    ui_meter_draw(&v);
    CHECK(frame[GFX_FRAME_BYTES] == 0x55);
    CHECK(count(UI_CLEAR) == 0);       // nothing shows the FPGA layer
    CHECK(gfx_get(GFX_W - 1, 30) == UI_RED);  // the current band spans the screen
    v.current = false;
    ui_meter_draw(&v);
    CHECK(count(UI_RED) == 0);
    v.bad = 3;  // bad frames: a red note, only when there are some
    ui_meter_draw(&v);
    CHECK(count(UI_RED) > 0);
    v.bad = 0;

    // Trend: a ramp then OL (top edge, accent) then a gap; nothing outside its box
    static float ring[8] = {1, 2, 3, 4, 5, 0, 0, 0};
    ring[5] = __builtin_inff();
    ring[6] = __builtin_nanf("");
    ring[7] = 6;
    v.trend = (ui_trend_t){ring, 8, 0, 8, 8, 0.1f, "V", 0, UI_CH2};
    gfx_clear(UI_BG);
    ui_trend(20, 100, 200, 50, &v.trend);
    int in = 0, out = 0;
    for (int y = 0; y < GFX_H; y++) {
        for (int x = 0; x < GFX_W; x++) {
            bool box = x >= 20 && x < 220 && y >= 100 && y < 150;
            in += box && gfx_get(x, y) == UI_CH2;
            out += !box && gfx_get(x, y) != UI_BG;
        }
    }
    CHECK(in > 20 && out == 0);
    CHECK(gfx_get(21 + 145 - 2 * 145 / 7, 101) == UI_ACCENT);  // OL point 5 of 8 at the top; plot x 21-166
    ui_meter_draw(&v);
    CHECK(count(UI_CLEAR) == 0);
}

static void test_gen_screen(void) {
    ui_gen_view_t v;
    memset(&v, 0, sizeof v);
    uint8_t rows[UI_GEN_ROWS_MAX];
    CHECK(ui_gen_rows(&v, rows) == 5 && rows[4] == UI_GEN_ROW_OUTPUT);  // sine: no duty or symmetry row
    v.shape = UI_GEN_PULSE;
    CHECK(ui_gen_rows(&v, rows) == 6 && rows[4] == UI_GEN_ROW_DUTY);
    v.shape = UI_GEN_RAMP;
    CHECK(ui_gen_rows(&v, rows) == 6 && rows[4] == UI_GEN_ROW_SYM);

    float e = ui_gen_wave(UI_GEN_SINE, 0.25f, 0, 0) - 1, z = ui_gen_wave(UI_GEN_SINE, 0.5f, 0, 0);
    CHECK(e < 0.002f && e > -0.002f && z < 0.002f && z > -0.002f);
    CHECK(ui_gen_wave(UI_GEN_SINE, 0.75f, 0, 0) < -0.998f);
    CHECK(ui_gen_wave(UI_GEN_PULSE, 0.2f, 25, 0) == 1 && ui_gen_wave(UI_GEN_PULSE, 0.3f, 25, 0) == -1);
    CHECK(ui_gen_wave(UI_GEN_RAMP, 0.999f, 0, 100) > 0.99f);  // 100 %: a rising saw
    CHECK(ui_gen_wave(UI_GEN_RAMP, 0.25f, 0, 50) == 0 && ui_gen_wave(UI_GEN_RAMP, 0.75f, 0, 50) == 0);

    v.on = true;
    v.freq_hz = 1000;
    v.amp_mv = 5000;
    v.offset_mv = 2500;  // the highest level, +5 V: still inside the preview
    v.shape = UI_GEN_SQUARE;
    memset(frame + GFX_FRAME_BYTES, 0x55, 16);
    ui_gen_draw(&v);
    CHECK(frame[GFX_FRAME_BYTES] == 0x55);
    CHECK(count(UI_CLEAR) == 0);  // nothing shows the FPGA layer
    CHECK(count(UI_ACCENT) > 200);  // the trace, on: in the generator's colour
    v.on = false;
    ui_gen_draw(&v);
    CHECK(count(UI_GREEN) == 0);  // no ON tag, key or switch
    v.editing = true;
    ui_numedit_begin(&v.edit, 1000, 1, 10000000, 0, 8, "Hz");
    v.sel = 1;
    ui_gen_draw(&v);
    CHECK(count(UI_CLEAR) == 0);
}

static int32_t store[256];
static int actions;
static int32_t get(uint16_t id) { return store[id & 0xFF]; }
static void set(uint16_t id, int32_t v) { store[id & 0xFF] = v; }
static void act(uint16_t id) { actions += id == UI_SYS_DEFAULTS; }
static bool enabled(uint16_t id) { return id != UI_ACQ_AVERAGES; }
static const ui_menu_ops_t ops = {get, set, act, enabled};

static void test_menu(void) {
    ui_menu_t m;
    ui_menu_open(&m, &ui_scope_menu, &ops);
    CHECK(ui_menu_is_open(&m) && !strcmp(ui_menu_item(&m)->name, "Channel 1"));
    CHECK(ui_menu_key(&m, KEY_UP) == UI_MENU_REDRAW && !strcmp(ui_menu_item(&m)->name, "System"));  // wraps
    ui_menu_key(&m, KEY_DOWN);
    ui_menu_key(&m, KEY_RIGHT);  // Channel 1
    CHECK(m.depth == 2 && ui_menu_item(&m)->id == UI_CH1_ON);
    CHECK(ui_menu_key(&m, KEY_RIGHT) == UI_MENU_CHANGED && store[UI_CH1_ON] == 1);  // toggle
    ui_menu_key(&m, KEY_LEFT);
    CHECK(store[UI_CH1_ON] == 0 && m.depth == 2);  // Left flips a toggle, doesn't leave
    ui_menu_key(&m, KEY_DOWN);  // V/div
    store[UI_CH1_VDIV] = 0;
    ui_menu_key(&m, KEY_LEFT);
    CHECK(store[UI_CH1_VDIV] == 9);  // wraps to 10V
    char buf[24];
    CHECK(!strcmp(ui_menu_value(&m, ui_menu_item(&m), buf), "10V"));
    ui_menu_key(&m, KEY_F1);
    CHECK(store[UI_CH1_VDIV] == 0);
    ui_menu_key(&m, KEY_DOWN);
    ui_menu_key(&m, KEY_DOWN);
    ui_menu_key(&m, KEY_DOWN);  // Position
    store[UI_CH1_POS] = -125;
    CHECK(!strcmp(ui_menu_value(&m, ui_menu_item(&m), buf), "-1.25div"));
    ui_menu_key(&m, KEY_RIGHT);
    CHECK(m.editing);
    CHECK(ui_menu_key(&m, KEY_UP) == UI_MENU_CHANGED && store[UI_CH1_POS] == -115);  // 0.1 div, applied live
    CHECK(ui_menu_key(&m, KEY_BACK) == UI_MENU_CHANGED && !m.editing && store[UI_CH1_POS] == -125);
    ui_menu_key(&m, KEY_RIGHT);
    ui_menu_key(&m, KEY_UP);
    CHECK(ui_menu_key(&m, KEY_F1) == UI_MENU_CHANGED && !m.editing && store[UI_CH1_POS] == -115);
    CHECK(ui_menu_key(&m, KEY_BACK) == UI_MENU_REDRAW && m.depth == 1);
    CHECK(ui_menu_key(&m, KEY_PLAY) == UI_MENU_IGNORED);

    // Acquire > Averages is disabled: no change
    ui_menu_open(&m, &ui_scope_menu, &ops);
    for (int i = 0; i < 4; i++) {
        ui_menu_key(&m, KEY_DOWN);
    }
    ui_menu_key(&m, KEY_RIGHT);
    ui_menu_key(&m, KEY_DOWN);
    CHECK(ui_menu_item(&m)->id == UI_ACQ_AVERAGES);
    CHECK(ui_menu_key(&m, KEY_RIGHT) == UI_MENU_IGNORED && store[UI_ACQ_AVERAGES] == 0);
    CHECK(ui_menu_key(&m, KEY_LEFT) == UI_MENU_IGNORED);

    // Measure has more rows than fit: the first row shown follows the selection
    ui_menu_open(&m, &ui_scope_menu, &ops);
    for (int i = 0; i < 5; i++) {
        ui_menu_key(&m, KEY_DOWN);
    }
    ui_menu_key(&m, KEY_RIGHT);
    ui_menu_key(&m, KEY_UP);  // wraps to the last row
    CHECK(!strcmp(ui_menu_item(&m)->name, "Duty") && m.stack[1].top > 0);
    CHECK(m.stack[1].sel - m.stack[1].top < (UI_MENU_H - 18) / UI_MENU_ROW);
    ui_menu_key(&m, KEY_DOWN);
    CHECK(m.stack[1].sel == 0 && m.stack[1].top == 0);
    CHECK(ui_menu_key(&m, KEY_LEFT) == UI_MENU_CHANGED && m.depth == 2);  // Source is a choice: steps
    ui_menu_key(&m, KEY_F4);
    ui_menu_key(&m, KEY_F4);
    CHECK(!ui_menu_is_open(&m));

    // Generator, between Measure and Display; its pages open directly too
    ui_menu_open(&m, &ui_scope_menu, &ops);
    for (int i = 0; i < 6; i++) {
        ui_menu_key(&m, KEY_DOWN);
    }
    ui_menu_key(&m, KEY_RIGHT);
    CHECK(ui_menu_item(&m)->id == UI_GEN_OUTPUT && !strcmp(m.stack[1].page->title, "Generator"));
    store[UI_GEN_AMP] = 1000;
    CHECK(!strcmp(ui_menu_value(&m, &ui_gen_menu.items[3], buf), "1.000Vpp"));
    ui_menu_open(&m, &ui_ch2_menu, &ops);
    CHECK(ui_menu_item(&m)->id == UI_CH2_ON && ui_menu_key(&m, KEY_BACK) == UI_MENU_CLOSED);

    // System > Restore defaults runs the action; drawing a menu touches only the frame
    ui_menu_open(&m, &ui_scope_menu, &ops);
    ui_menu_key(&m, KEY_UP);
    ui_menu_key(&m, KEY_RIGHT);
    for (int i = 0; i < 5; i++) {
        ui_menu_key(&m, KEY_DOWN);
    }
    CHECK(ui_menu_key(&m, KEY_RIGHT) == UI_MENU_CHANGED && actions == 1);
    memset(frame + GFX_FRAME_BYTES, 0x55, 16);
    ui_menu_draw(&m);
    CHECK(frame[GFX_FRAME_BYTES] == 0x55);
    ui_key_t k[4];
    ui_menu_keys(&m, k);
    CHECK(!strcmp(k[0].value, "Run") && !strcmp(k[3].value, "Back"));
}

int main(void) {
    gfx_init(frame);
    test_layout();
    test_palette();
    test_fill_edges();
    test_clipping();
    test_text_width();
    test_dirty();
    test_fmt();
    test_numedit();
    test_meter_screen();
    test_gen_screen();
    test_menu();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("ui: all passed\n");
    return 0;
}
