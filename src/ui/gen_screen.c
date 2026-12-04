#include "gen_screen.h"

#include "../genwave.h"
#include "menu_scope.h"

// Preview panel under the status bar, settings rows below it, card keys at the bottom (the editor's need them)
#define PREV_X 4
#define PREV_Y 22
#define PREV_W (GFX_W - 8)
#define PREV_H 73
#define PLOT_X (PREV_X + 42)              // left of it: the volt labels ("-500mV")
#define PLOT_W (PREV_X + PREV_W - 6 - PLOT_X)
#define PLOT_Y (PREV_Y + 16)              // a text row above and below the plot: the wave never runs through text
#define PLOT_H (PREV_H - 32)
#define ROWS_Y (PREV_Y + PREV_H + 3)
#define ROW_H 16                          // seven rows end above UI_KEYS_Y
#define MARGIN 4
_Static_assert(ROWS_Y + UI_GEN_ROWS_MAX * ROW_H <= UI_KEYS_Y, "generator rows run into the keys");

int ui_gen_rows(const ui_gen_view_t *v, uint8_t rows[UI_GEN_ROWS_MAX]) {
    int n = 0;
    rows[n++] = UI_GEN_ROW_SHAPE;
    rows[n++] = UI_GEN_ROW_FREQ;
    rows[n++] = UI_GEN_ROW_AMP;
    rows[n++] = UI_GEN_ROW_OFFSET;
    if (v->shape == UI_GEN_PULSE) rows[n++] = UI_GEN_ROW_DUTY;
    if (v->shape == UI_GEN_RAMP) rows[n++] = UI_GEN_ROW_SYM;
    if (v->shape == UI_GEN_ARB) rows[n++] = UI_GEN_ROW_WAVE;
    rows[n++] = UI_GEN_ROW_LOAD;
    rows[n++] = UI_GEN_ROW_OUTPUT;
    return n;
}

// sin(2 pi p) by Bhaskara's formula per half period (error under 0.2 %): no libm on the target
static float sine(float p) {
    float u = p < 0.5f ? 2 * p : 2 * p - 1, q = u * (1 - u);
    float s = 16 * q / (5 - 4 * q);
    return p < 0.5f ? s : -s;
}

float ui_gen_wave(uint8_t shape, float p, uint8_t duty, uint8_t symmetry, uint8_t arb) {
    switch (shape) {
    case UI_GEN_ARB: return 2 * genwave_value(arb, p) - 1;
    case UI_GEN_SQUARE: return p < 0.5f ? 1 : -1;
    case UI_GEN_PULSE: return p < duty / 100.0f ? 1 : -1;
    case UI_GEN_RAMP: {
        float r = symmetry / 100.0f;  // rising part of the period
        if (p < r) return -1 + 2 * p / r;
        return 1 - 2 * (p - r) / (1 - r);
    }
    default: return sine(p);
    }
}

const char *ui_gen_shape_label(const ui_gen_view_t *v) {
    if (v->shape == UI_GEN_ARB) return genwave_names[v->arb < GENWAVE_COUNT ? v->arb : 0];
    return ui_shape_names[v->shape < UI_GEN_SHAPES ? v->shape : 0];
}

// The preview's full scale: the smallest 1-2-5 step from 20 mV to 5 V that holds both levels
static int32_t plot_mv(const ui_gen_view_t *v) {
    static const int32_t steps[] = {20, 50, 100, 200, 500, 1000, 2000, 5000};
    int32_t hi = v->offset_mv + v->amp_mv / 2, lo = v->offset_mv - v->amp_mv / 2, peak = hi > -lo ? hi : -lo;
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        if (peak <= steps[i]) return steps[i];
    }
    return 5000;
}

static int mv_y(int32_t mv, int32_t full) {
    if (mv > full) mv = full;
    if (mv < -full) mv = -full;
    return PLOT_Y + PLOT_H / 2 - (int)((int64_t)mv * (PLOT_H / 2) / full);
}

static float view_hz(const ui_gen_view_t *v) { return (float)v->freq_hz + (float)v->freq_mhz / 1000.0f; }

// The frequency as set: "1kHz", "12.345kHz", "1.234567MHz", below 1 kHz to the millihertz ("0.4Hz", "50.25Hz")
static char *freq_exact(char *out, int32_t hz, unsigned mhz) {
    static const char *const units[] = {"Hz", "kHz", "MHz"};
    uint32_t f = hz < 0 ? 0 : (uint32_t)hz, div = 1;
    int u = 0;
    while (u < 2 && f >= div * 1000U) div *= 1000U, u++;
    int n = 0;
    char digits[12];
    for (uint32_t ip = f / div; ip || !n; ip /= 10) digits[n++] = (char)('0' + ip % 10);
    char *o = out;
    while (n) *o++ = digits[--n];
    uint32_t frac = f % div;
    if (div == 1) frac = mhz, div = 1000;  // hertz: the millihertz are the fraction
    if (frac) {
        *o++ = '.';
        for (uint32_t d = div / 10; d && frac; d /= 10) {
            *o++ = (char)('0' + frac / d);
            frac %= d;
        }
    }
    for (const char *s = units[u]; *s; s++) *o++ = *s;
    *o = 0;
    return out;
}

static int bar_y(const gfx_font_t *f) { return (UI_STATUS_H - 1 - f->height) / 2 + 1; }

static void status_bar(const ui_gen_view_t *v) {
    gfx_fill(0, 0, GFX_W, UI_STATUS_H - 1, UI_BG);
    gfx_hline(0, UI_STATUS_H - 1, GFX_W, UI_FRAME);
    int x = ui_tag(2, 2, 14, "GEN", &font_medium, UI_ACCENT, UI_BLACK) + 4;
    x = ui_tag(x, 2, 14, v->on ? "ON" : "OFF", &font_medium, v->on ? UI_GREEN : UI_FRAME,
               v->on ? UI_BLACK : UI_TEXT) + 6;
    char f[24];
    x = gfx_text(x, bar_y(&font_medium), ui_gen_shape_label(v), &font_medium, UI_TEXT) + 6;
    x = gfx_text(x, bar_y(&font_medium), freq_exact(f, v->freq_hz, v->freq_mhz), &font_medium, UI_TEXT) + 6;
    if (v->load50) gfx_text(x, bar_y(&font_medium), "50" UI_OHM, &font_medium, UI_ACCENT);  // the figures are at 50 ohm

    int r = GFX_W - 2 - 17;
    ui_battery(r, 5, v->battery, v->battery_low, v->battery_charging);
    r -= 4;
    if (v->usb) {
        r -= gfx_text_width("USB", &font_small);
        gfx_text(r, bar_y(&font_small), "USB", &font_small, UI_TEXT);
        r -= 6;
    }
    if (v->ble) {
        r -= gfx_text_width("BLE", &font_small);
        gfx_text(r, bar_y(&font_small), "BLE", &font_small, UI_CH2);
    }
}

static void preview(const ui_gen_view_t *v) {
    ui_panel(PREV_X, PREV_Y, PREV_W, PREV_H);
    int32_t full = plot_mv(v);  // scaled to the signal, so 1 Vpp is not a flat line
    for (int i = -1; i <= 1; i++) {
        int y = mv_y(i * full, full);
        gfx_hdots(PLOT_X, y, PLOT_W, i ? 4 : 2, UI_FRAME);
        char m[16] = "+";
        if (i) ui_fmt_si_short(i > 0 ? m + 1 : m, (float)(i * full) / 1000.0f, "V");  // "+500mV", "-500mV"
        const char *label = i ? m : "0";
        int w = gfx_text_width(label, &font_small);
        gfx_text(PLOT_X - 4 - w, y - font_small.height / 2, label, &font_small, UI_MUTED);
    }
    uint8_t c = v->on ? UI_ACCENT : UI_MUTED;
    int py = 0;
    for (int i = 0; i < PLOT_W && gfx_rows_visible(PREV_Y, PREV_H); i++) {  // two periods; bands that miss it skip the maths
        float p = (float)(2 * i % PLOT_W) / PLOT_W;
        float w = ui_gen_wave(v->shape, p, v->duty, v->symmetry, v->arb);
        int y = mv_y(v->offset_mv + (int32_t)(w * v->amp_mv / 2), full);
        if (i) gfx_line(PLOT_X + i - 1, py, PLOT_X + i, y, c);
        py = y;
    }

    // Levels at the load, right-aligned: "High 500mV  Low -500mV"
    char a[24];
    int32_t level[2] = {v->offset_mv - v->amp_mv / 2, v->offset_mv + v->amp_mv / 2};
    static const char *const names[2] = {"Low ", "High "};
    int r = PREV_X + PREV_W - 6, ty = PREV_Y + 3;
    for (int i = 0; i < 2; i++) {
        r -= gfx_text_width(ui_fmt_si_short(a, (float)level[i] / 1000.0f, "V"), &font_small);
        gfx_text(r, ty, a, &font_small, UI_TEXT);
        r -= gfx_text_width(names[i], &font_small);
        gfx_text(r, ty, names[i], &font_small, UI_MUTED);
        r -= 10;
    }

    if (view_hz(v) > 0) {
        char t[24];
        ui_fmt_si_short(t, 1.0f / view_hz(v), "s");
        int x = PREV_X + PREV_W - 6 - gfx_text_width(t, &font_small);
        int y = PREV_Y + PREV_H - 3 - font_small.height;
        gfx_text(x, y, t, &font_small, UI_TEXT);
        gfx_text(x - gfx_text_width("Period ", &font_small), y, "Period ", &font_small, UI_MUTED);
    }
    if (!v->on) {
        gfx_text(PLOT_X + 4, PREV_Y + 3, "Output off", &font_small, UI_MUTED);
    }
    if (v->load50) {  // Gen Out is a 50 ohm source: with nothing connected the jack carries twice the figures
        ui_fmt_si_short(a, (float)v->amp_mv / 500.0f, "Vpp");
        int x = gfx_text(PLOT_X + 4, PREV_Y + PREV_H - 3 - font_small.height, "Open circuit ", &font_small, UI_MUTED);
        gfx_text(x, PREV_Y + PREV_H - 3 - font_small.height, a, &font_small, UI_ACCENT);
    }
}

static const char *row_name(uint8_t row) {
    static const char *const names[] = {"Shape", "Frequency", "Amplitude", "Offset", "Duty",
                                        "Symmetry", "Output", "Load", "Wave"};
    return names[row];
}

static bool row_live(const ui_gen_view_t *v, uint8_t row) {
    return !(v->levels_fixed && (row == UI_GEN_ROW_AMP || row == UI_GEN_ROW_OFFSET || row == UI_GEN_ROW_LOAD));
}

static const char *row_value(const ui_gen_view_t *v, uint8_t row, char *buf) {
    switch (row) {
    case UI_GEN_ROW_SHAPE: return ui_shape_names[v->shape < UI_GEN_SHAPES ? v->shape : 0];
    case UI_GEN_ROW_WAVE: return genwave_names[v->arb < GENWAVE_COUNT ? v->arb : 0];
    case UI_GEN_ROW_FREQ: return freq_exact(buf, v->freq_hz, v->freq_mhz);
    case UI_GEN_ROW_AMP: return ui_fmt_si_short(buf, (float)v->amp_mv / 1000.0f, "Vpp");
    case UI_GEN_ROW_OFFSET: return ui_fmt_si_short(buf, (float)v->offset_mv / 1000.0f, "V");
    case UI_GEN_ROW_LOAD: return v->load50 ? "50" UI_OHM : "High-Z";
    case UI_GEN_ROW_DUTY:
    case UI_GEN_ROW_SYM: {
        ui_fmt_fixed(buf, row == UI_GEN_ROW_DUTY ? v->duty : v->symmetry, 0);
        int n = 0;
        while (buf[n]) n++;
        buf[n] = '%';
        buf[n + 1] = 0;
        return buf;
    }
    default: return "";
    }
}

// As the menu's rows (menu.c): name left, value right; the selected row highlighted, a number edited in place
static void row(const ui_gen_view_t *v, uint8_t id, int y, bool sel) {
    const int x = MARGIN, w = GFX_W - 2 * MARGIN;
    if (sel) {
        gfx_fill(x, y, w, ROW_H, UI_SELECT);
        gfx_fill(x, y, 2, ROW_H, UI_ACCENT);
    }
    bool live = row_live(v, id);
    gfx_text_box(x + 6, y, 120, ROW_H, row_name(id), &font_medium, live ? UI_TEXT : UI_MUTED, GFX_LEFT);
    int vx = x + w - 6;
    if (id == UI_GEN_ROW_OUTPUT) {
        int tw = gfx_text_width("OFF", &font_small) + 6;
        gfx_round_fill(vx - tw, y + 2, tw, ROW_H - 4, v->on ? UI_GREEN : UI_FRAME);
        gfx_text_box(vx - tw, y + 2, tw, ROW_H - 4, v->on ? "ON" : "OFF", &font_small, v->on ? UI_BLACK : UI_MUTED,
                     GFX_CENTRE);
        return;
    }
    if (sel && v->editing) {
        ui_numedit_draw(&v->edit, vx - 140, y, 140, ROW_H, &font_medium);
        return;
    }
    char buf[24];
    const char *s = row_value(v, id, buf);
    uint8_t vc = !live ? UI_MUTED : sel ? UI_ACCENT : UI_TEXT;
    if (sel && (id == UI_GEN_ROW_SHAPE || id == UI_GEN_ROW_LOAD || id == UI_GEN_ROW_WAVE)) {  // a choice: Left and Right
        int r = gfx_text(vx - gfx_char_width('>', &font_medium), y + 2, ">", &font_medium, UI_MUTED);
        int l = r - gfx_char_width('>', &font_medium) - 3 - gfx_text_width(s, &font_medium);
        gfx_text(l, y + 2, s, &font_medium, vc);
        gfx_text(l - 3 - gfx_char_width('<', &font_medium), y + 2, "<", &font_medium, UI_MUTED);
        return;
    }
    gfx_text_box(vx - 140, y, 140, ROW_H, s, &font_medium, vc, GFX_RIGHT);
    if (!live && sel) {
        gfx_text(x + 96, y + 3, "fixed: calibration", &font_small, UI_MUTED);
    }
}

void ui_gen_draw(const ui_gen_view_t *v) {
    gfx_clip_reset();
    gfx_clear(UI_BG);  // never 0: the FPGA layer stays hidden on this screen
    status_bar(v);
    if (gfx_rows_visible(PREV_Y, PREV_H)) preview(v);  // its wave costs a float evaluation per column: only its bands
    uint8_t rows[UI_GEN_ROWS_MAX];
    int n = ui_gen_rows(v, rows);
    for (int i = 0; i < n; i++) {
        if (gfx_rows_visible(ROWS_Y + i * ROW_H, ROW_H)) row(v, rows[i], ROWS_Y + i * ROW_H, i == v->sel);
    }

    ui_key_t k[4];
    char f[24], a[24];
    if (v->editing) {
        ui_numedit_keys(&v->edit, k);
    } else {
        k[0] = (ui_key_t){"Shape", ui_gen_shape_label(v), 0, true};
        k[1] = (ui_key_t){"Freq", ui_fmt_si_short(f, view_hz(v), "Hz"), 0, true};
        k[2] = (ui_key_t){"Ampl", ui_fmt_si_short(a, (float)v->amp_mv / 1000.0f, "Vpp"), 0, !v->levels_fixed};
        k[3] = (ui_key_t){"Output", v->on ? "ON" : "OFF", v->on ? UI_GREEN : 0, true};
    }
    ui_softkeys(k, UI_KEYS_Y, UI_KEYS_H, -1);
    if (v->toast[0]) {
        ui_toast_at(v->toast, UI_ACCENT, PREV_Y + PREV_H - 24);
    }
}
