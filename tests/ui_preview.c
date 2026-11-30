// Renders mock screens with the UI toolkit to PNG, so layouts can be reviewed without the scope.
// Usage: ui_preview <out dir> [scale]. Pixel value 0 shows a mock FPGA layer (graticule, two traces).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "keys.h"
#include "ui/fonts.h"
#include "ui/gen_screen.h"
#include "ui/gfx.h"
#include "ui/menu.h"
#include "ui/menu_scope.h"
#include "ui/meter_screen.h"
#include "ui/scope_screen.h"
#include "ui/widgets.h"

static uint8_t frame[GFX_FRAME_BYTES];
static uint32_t fpga[GFX_H][GFX_W];  // mock FPGA layer, RGB888
static int scale = 2;

static uint32_t rgb888(uint16_t c) {
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

static void trace(int x, int from, int to, uint32_t c) {
    for (int k = from < to ? from : to; k <= (from < to ? to : from); k++) {
        fpga[k][x] = c;
    }
}

// Stock-like graticule: 12 x 8 divisions of 25 px, dots every 5 px; grid and trace colours from palette regs
// C7, CD, C2 and C3, as the FPGA takes them (which grey is which part: a guess)
static void mock_fpga(void) {
    uint32_t edge_c = rgb888(GFX_PALETTE_CD), dot_c = rgb888(gfx_rgb565(UI_FRAME));
    uint32_t ch1_c = rgb888(gfx_rgb565(UI_CH1)), ch2_c = rgb888(gfx_rgb565(UI_CH2));
    memset(fpga, 0, sizeof fpga);
    for (int y = UI_GRID_Y; y < UI_GRID_Y + UI_GRID_H; y++) {
        for (int x = UI_GRID_X; x < UI_GRID_X + UI_GRID_W; x++) {
            int gx = x - UI_GRID_X - 1, gy = y - UI_GRID_Y - 1;
            bool edge = x == UI_GRID_X || x == UI_GRID_X + UI_GRID_W - 1 || y == UI_GRID_Y ||
                        y == UI_GRID_Y + UI_GRID_H - 1;
            bool div = (gx % 25 == 0 && gy % 5 == 0) || (gy % 25 == 0 && gx % 5 == 0);
            if (edge || div) {
                fpga[y][x] = edge ? edge_c : dot_c;
            }
        }
    }
    int py = -1, qy = -1;
    for (int x = UI_GRID_X + 1; x < UI_GRID_X + UI_GRID_W - 1; x++) {
        double t = (x - UI_GRID_X) / 25.0;
        int y = (int)(UI_GRID_Y + 70 - 45 * sin(t * 2 * M_PI / 4.0));
        int q = UI_GRID_Y + 160 + ((int)(t * 2) % 2 ? -25 : 25);
        trace(x, py < 0 ? y : py, y, ch1_c);
        trace(x, qy < 0 ? q : qy, q, ch2_c);
        py = y;
        qy = q;
    }
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    put32(hdr, len);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (len) {
        fwrite(data, 1, len, f);
    }
    uint32_t crc = (uint32_t)crc32(0, hdr + 4, 4);
    crc = (uint32_t)crc32(crc, data, len);
    uint8_t c[4];
    put32(c, crc);
    fwrite(c, 1, 4, f);
}

static void save(const char *dir, const char *name) {
    int w = GFX_W * scale, h = GFX_H * scale;
    size_t raw_len = (size_t)h * (1 + 3 * (size_t)w);
    uint8_t *raw = malloc(raw_len);
    uint8_t *p = raw;
    for (int y = 0; y < h; y++) {
        *p++ = 0;  // filter: none
        for (int x = 0; x < w; x++) {
            int sx = x / scale, sy = y / scale;
            uint8_t v = gfx_get(sx, sy);
            uint32_t c = v ? rgb888(gfx_rgb565(v)) : fpga[sy][sx];
            *p++ = (uint8_t)(c >> 16);
            *p++ = (uint8_t)(c >> 8);
            *p++ = (uint8_t)c;
        }
    }
    uLongf zlen = compressBound(raw_len);
    uint8_t *z = malloc(zlen);
    compress2(z, &zlen, raw, raw_len, 9);
    char path[512];
    snprintf(path, sizeof path, "%s/%s.png", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    uint8_t ihdr[13];
    put32(ihdr, (uint32_t)w);
    put32(ihdr + 4, (uint32_t)h);
    memcpy(ihdr + 8, "\x08\x02\x00\x00\x00", 5);  // 8-bit RGB
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, (uint32_t)zlen);
    chunk(f, "IEND", 0, 0);
    fclose(f);
    free(raw);
    free(z);
    printf("%s\n", path);
}

// Mock settings store behind the menu
static int32_t store[256];
static int32_t get(uint16_t id) { return store[id & 0xFF]; }
static void set(uint16_t id, int32_t v) { store[id & 0xFF] = v; }
static bool enabled(uint16_t id) { return id != UI_ACQ_AVERAGES || store[UI_ACQ_MODE] == 2; }
static const ui_menu_ops_t ops = {get, set, 0, enabled};

static void defaults(void) {
    store[UI_CH1_ON] = 1;
    store[UI_CH1_VDIV] = 6;  // 1V
    store[UI_CH1_PROBE] = 1;
    store[UI_CH2_ON] = 1;
    store[UI_CH2_VDIV] = 5;
    store[UI_TB_SCALE] = 16;  // 1ms
    store[UI_TRIG_LEVEL] = 480;
    store[UI_MEAS_FREQ] = store[UI_MEAS_PKPK] = store[UI_MEAS_RMS] = 1;
    store[UI_DISP_READOUTS] = 1;
    store[UI_SYS_BRIGHTNESS] = 7;
    store[UI_SYS_POWERKEY] = 20;
    store[UI_SYS_BEEP] = 1;
}

// Image 3's screen (src/ui/scope_screen.c) from a made-up view: CH1 sine at 1 V/div, CH2 square at 500 mV/div
static ui_scope_view_t view;

static void mock_view(void) {
    memset(&view, 0, sizeof view);
    ui_scope_view_t *v = &view;
    v->running = true;
    v->state = "TRIG";
    strcpy(v->timebase, "1.0ms");  // stock's names, as scope.c gives them
    strcpy(v->rate, "500kS/s");
    v->trig_ch = 1;
    v->trig_rising = true;
    strcpy(v->trig_level, "480mV");
    v->trig_y = 50 + 12;  // CH1 at +2 div, level 480 mV at 1 V/div = 12 counts
    v->battery = -1;
    v->usb = true;
    v->ch[0] = (ui_scope_ch_t){true, "1V", "DC", "1X", 50};
    v->ch[1] = (ui_scope_ch_t){true, "500mV", "DC", "1X", -40};
    v->sweep = "Auto";
    v->readouts = true;
    v->meas_ch = 1;
    static const char *const names[] = {"Freq", "Pk-pk", "Max", "Min"};
    static const char *const values[] = {"250.0Hz", "3.600V", "1.800V", "-1.800V"};
    for (int i = 0; i < 4; i++) {
        v->meas_name[i] = names[i];
        strcpy(v->meas_value[i], values[i]);
    }
    v->nmeas = 4;
    static const char *const titles[] = {"CH1", "CH2", "Trig", "Gen"};
    static const char *const kv[] = {"1V DC", "500mV", "Auto", "OFF"};
    for (int i = 0; i < 4; i++) {
        v->key_title[i] = titles[i];
        strcpy(v->key_value[i], kv[i]);
    }
    v->key_colour[0] = UI_CH1;
    v->key_colour[1] = UI_CH2;
}

static void scope_screen(void) { ui_scope_draw(&view, NULL); }

// Image 2's screen (src/ui/meter_screen.c) in a few states, as meter_ui.c fills the view
static ui_meter_view_t mv;

// A made-up history of N points (4 a second) around MID: slow drift of SWING plus noise of NOISE
#define TREND_SLOTS 240
static float hist[TREND_SLOTS];

static void history(int n, float mid, float swing, float noise, unsigned seed) {
    for (int i = 0; i < n; i++) {
        seed = seed * 1103515245U + 12345U;
        float r = (float)((seed >> 16) & 0x7FFF) / 32767.0f - 0.5f;
        hist[(i + 17) % TREND_SLOTS] = mid + swing * sinf((float)i / 70.0f) + noise * r;
    }
    mv.trend = (ui_trend_t){hist, TREND_SLOTS, 17 % TREND_SLOTS, n, TREND_SLOTS, 0.01f, "V", "60 s", UI_CH2};
}

static void meter_view(const char *func, const char *title, int sel, const char *range, const char *reading,
                       const char *unit, int bar) {
    static const char *const titles[4] = {"DC", "AC", "Ohm", "Cap"};
    memset(&mv, 0, sizeof mv);
    strcpy(mv.func, func);
    mv.title = title;
    mv.have_frame = mv.have = mv.autorange = mv.usb = true;
    mv.link = UI_LINK_OK;
    mv.battery = 72;
    strcpy(mv.range, range);
    strcpy(mv.reading, reading);
    strcpy(mv.unit, unit);
    mv.bar = (int16_t)bar;
    strcpy(mv.min, "12.301 V");
    strcpy(mv.max, "12.377 V");
    strcpy(mv.avg, "12.344 V");
    mv.n = 57;
    mv.frames = 1234;
    strcpy(mv.frame_hex, "32 30 39 08 00 00 00 00 00");
    for (int i = 0; i < 4; i++) {
        mv.key_title[i] = titles[i];
    }
    mv.key_value[0] = mv.key_value[1] = "V/mV";
    mv.key_value[2] = UI_OHM;
    mv.key_value[3] = "F";
    mv.key_sel = (int8_t)sel;
}

static void meter_screens(const char *dir) {
    meter_view("DC V", "DC voltage", 0, "20V", "12.345", "V", ui_meter_permille(12.345, "20V"));
    mv.key_value[0] = "V";
    history(TREND_SLOTS, 12.34f, 0.03f, 0.006f, 1);
    mv.trend_seq = 1;
    ui_meter_draw(&mv);
    save(dir, "meter");

    mv.debug = true;
    ui_meter_draw(&mv);
    save(dir, "meter-debug");

    meter_view(UI_OHM, "Resistance", 2, "20M" UI_OHM, "OL", "M" UI_OHM, 1000);
    mv.ol = true;
    mv.autorange = false;
    strcpy(mv.min, "4.702 k" UI_OHM);
    strcpy(mv.max, "4.718 k" UI_OHM);
    strcpy(mv.avg, "4.710 k" UI_OHM);
    mv.n = 98;
    mv.battery = -1;
    mv.usb = false;
    history(160, 4710.0f, 4.0f, 3.0f, 2);  // a resistor, then the leads lifted: OL for the last 15 s
    for (int i = 100; i < 160; i++) hist[(i + 17) % TREND_SLOTS] = i < 104 ? __builtin_nanf("") : INFINITY;
    mv.trend.unit = UI_OHM;
    mv.trend.min_span = 1.0f;
    ui_meter_draw(&mv);
    save(dir, "meter-ohm-ol");

    meter_view("DC A", "DC, 10 A input", -1, "10A", "0.512", "A", ui_meter_permille(0.512, "10A"));
    strcpy(mv.min, "0.498 A");
    strcpy(mv.max, "0.530 A");
    strcpy(mv.avg, "0.511 A");
    mv.current = true;
    mv.bad = 2;
    mv.battery = 12;
    history(90, 0.512f, 0.012f, 0.004f, 3);
    mv.trend.unit = "A";
    mv.trend.min_span = 0.01f;
    mv.trend.colour = UI_RED;
    ui_meter_draw(&mv);
    save(dir, "meter-current");

    meter_view("DC mV", "DC millivolts", 0, "200mV", "-0.42", "mV", ui_meter_permille(-0.42e-3, "200mV"));
    mv.key_value[0] = "mV";
    mv.hold = mv.rel = true;
    strcpy(mv.rel_ref, "48.31 mV");
    strcpy(mv.min, "-0.51 mV");
    strcpy(mv.max, "0.37 mV");
    strcpy(mv.avg, "-0.05 mV");
    mv.note = "SWITCHING";
    history(60, -0.00005f, 0.0003f, 0.0003f, 4);
    mv.trend.min_span = 0.0002f;
    ui_meter_draw(&mv);
    save(dir, "meter-hold-rel");

    meter_view("AC V", "AC voltage", 1, "200V", "-199.99", "mV", ui_meter_permille(230.4, "200V"));
    strcpy(mv.reading, "230.4");
    strcpy(mv.unit, "V");
    mv.key_value[1] = "V";
    strcpy(mv.min, "226.1 V");
    strcpy(mv.max, "234.9 V");
    strcpy(mv.avg, "230.3 V");
    mv.n = 1873;
    history(TREND_SLOTS, 230.3f, 0.8f, 7.0f, 5);
    mv.trend.min_span = 1.0f;
    ui_meter_draw(&mv);
    save(dir, "meter-ac-noisy");

    meter_view("DC mV", "DC millivolts", 0, "200mV", "-199.99", "mV", 1000);  // widest reading
    mv.key_value[0] = "mV";
    mv.bad = 1;
    mv.note = "MISMATCH";
    strcpy(mv.min, "-199.99 mV");
    strcpy(mv.max, "-185.02 mV");
    strcpy(mv.avg, "-190.47 mV");
    mv.n = 20;
    history(20, -0.19f, 0.002f, 0.004f, 6);
    ui_meter_draw(&mv);
    save(dir, "meter-widest");

    meter_view("DC V", "DC voltage", 0, "", "", "", -1);
    mv.have = mv.have_frame = false;
    mv.link = UI_LINK_DOWN;
    mv.armed = true;
    mv.n = 0;
    mv.frames = 0;
    mv.frame_hex[0] = 0;
    strcpy(mv.min, "----");
    strcpy(mv.max, "----");
    strcpy(mv.avg, "----");
    ui_meter_draw(&mv);
    save(dir, "meter-nolink-armed");
}

// The generator screen (src/ui/gen_screen.c) as gen_ui.c fills it
static void gen_screens(const char *dir) {
    ui_gen_view_t g;
    memset(&g, 0, sizeof g);
    g.on = true;
    g.usb = true;
    g.battery = 80;
    g.shape = UI_GEN_SINE;
    g.freq_hz = 1000;
    g.amp_mv = 1000;
    g.duty = 50;
    g.symmetry = 100;
    g.sel = 1;
    ui_gen_draw(&g);
    save(dir, "gen");

    g.shape = UI_GEN_PULSE;  // duty row, editing the frequency in place
    g.freq_hz = 25000;
    g.amp_mv = 3300;
    g.offset_mv = 1650;
    g.duty = 25;
    g.editing = true;
    ui_numedit_begin(&g.edit, 25000, 1, 10000000, 0, 8, "Hz");
    ui_numedit_key(&g.edit, KEY_LEFT);
    ui_gen_draw(&g);
    save(dir, "gen-pulse-edit");

    memset(&g, 0, sizeof g);  // off, a ramp at 25 % symmetry, negative offset, the toast after F4
    g.battery = -1;
    g.shape = UI_GEN_RAMP;
    g.freq_hz = 10000000;
    g.amp_mv = 2000;
    g.offset_mv = -1500;
    g.symmetry = 25;
    g.duty = 50;
    g.sel = 5;
    strcpy(g.toast, "Output OFF");
    ui_gen_draw(&g);
    save(dir, "gen-ramp-off");

    g.toast[0] = 0;
    g.shape = UI_GEN_SQUARE;  // a fallback record: amplitude and offset fixed
    g.levels_fixed = true;
    g.amp_mv = 1000;
    g.offset_mv = 0;
    g.freq_hz = 1;
    g.on = true;
    g.sel = 2;
    ui_gen_draw(&g);
    save(dir, "gen-square-fixed");
}

static void press(ui_menu_t *m, const int *keys, int n) {
    for (int i = 0; i < n; i++) {
        ui_menu_key(m, keys[i]);
    }
}

static void palette_screen(void) {
    static const char *const names[16] = {"0 clear", "1 white", "2 black", "3 bg", "4 panel", "5 frame",
                                          "6 select", "7 text", "8 muted", "9 accent", "10 ch1", "11 ch2",
                                          "12 green", "13 red", "14 violet", "15 pink"};
    gfx_clear(UI_BG);
    for (int i = 0; i < 16; i++) {
        int x = 8 + (i % 4) * 78, y = 6 + (i / 4) * 32;
        gfx_fill(x, y, 70, 16, (uint8_t)i);
        gfx_rect(x, y, 70, 16, UI_FRAME);
        gfx_text(x, y + 18, names[i], &font_small, UI_TEXT);
    }
    gfx_text(8, 136, "small 6x10: AaBb 0123 " UI_MICRO UI_OHM UI_DEGREE UI_PLUSMINUS " " UI_EDGE_RISE UI_EDGE_FALL
             UI_TRI_UP UI_TRI_DOWN UI_TRI_RIGHT UI_ARROW_LEFT UI_ARROW_RIGHT, &font_small, UI_TEXT);
    gfx_text(8, 150, "medium 7x13B: AaBb 0123 " UI_MICRO "s " UI_OHM " " UI_EDGE_RISE UI_EDGE_FALL UI_TRI_UP
             UI_TRI_DOWN UI_TRI_RIGHT, &font_medium, UI_TEXT);
    gfx_text(8, 172, "large (own):", &font_small, UI_MUTED);
    gfx_text(8, 186, "-0.123 OL 45:E", &font_large, UI_ACCENT);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <out dir> [scale]\n", argv[0]);
        return 2;
    }
    if (argc > 2) {
        scale = atoi(argv[2]) > 0 ? atoi(argv[2]) : 1;
    }
    gfx_init(frame);
    mock_fpga();
    defaults();
    mock_view();

    scope_screen();
    save(argv[1], "scope");

    ui_menu_t m;
    ui_menu_open(&m, &ui_scope_menu, &ops);
    static const int to_level[] = {KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_RIGHT, KEY_DOWN, KEY_DOWN};
    press(&m, to_level, 6);
    ui_scope_draw(&view, &m);
    save(argv[1], "menu-trigger");

    static const int edit[] = {KEY_RIGHT, KEY_RIGHT, KEY_UP, KEY_UP};
    press(&m, edit, 4);
    ui_scope_draw(&view, &m);
    save(argv[1], "menu-edit");

    ui_menu_open(&m, &ui_scope_menu, &ops);
    static const int to_meas[] = {KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_RIGHT,
                                  KEY_UP, KEY_UP, KEY_UP};
    press(&m, to_meas, 9);
    ui_scope_draw(&view, &m);
    save(argv[1], "menu-measure");

    ui_menu_open(&m, &ui_scope_menu, &ops);
    ui_scope_draw(&view, &m);
    save(argv[1], "menu-root");

    ui_menu_open(&m, &ui_gen_menu, &ops);
    ui_scope_draw(&view, &m);
    save(argv[1], "menu-gen");

    // CH2 off, stopped, generator on, the slowest timebase (widest status-bar text), from the emulator only
    strcpy(view.timebase, "1000s");
    strcpy(view.rate, "500mS/s");
    view.ch[1].on = false;
    view.running = false;
    view.state = "STOP";
    view.gen = true;
    view.emu = true;
    view.sweep = "Single";
    strcpy(view.key_value[1], "OFF");
    strcpy(view.key_value[3], "ON");
    view.key_colour[3] = UI_GREEN;
    scope_screen();
    save(argv[1], "scope-stopped");
    mock_view();

    scope_screen();
    ui_msgbox("Restore defaults?", "All scope and meter settings\ngo back to factory values.\nF1 Restore   F4 Cancel",
              UI_ACCENT);
    ui_key_t k[4] = {{"Defaults", "Restore", UI_RED, true}, {0}, {0}, {"Dialog", "Cancel", 0, true}};
    ui_softkeys(k, UI_KEYS_Y, UI_KEYS_H, -1);
    save(argv[1], "dialog");

    strcpy(view.toast, "Trigger level 480mV");
    scope_screen();
    save(argv[1], "toast");

    meter_screens(argv[1]);
    gen_screens(argv[1]);

    palette_screen();
    save(argv[1], "palette");
    return 0;
}
