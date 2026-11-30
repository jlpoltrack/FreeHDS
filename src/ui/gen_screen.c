#include "gen_screen.h"

#include "menu_scope.h"

// Preview panel under the status bar, settings rows below it, card keys at the bottom (the editor's need them)
#define PREV_X 4
#define PREV_Y 22
#define PREV_W (GFX_W - 8)
#define PREV_H 82
#define PLOT_X (PREV_X + 30)              // left of it: the volt labels
#define PLOT_W (PREV_X + PREV_W - 6 - PLOT_X)
#define PLOT_Y (PREV_Y + 8)
#define PLOT_H (PREV_H - 16)
#define PLOT_MV 5000                      // +-5 V full height: 5 Vpp at +-2.5 V offset fits
#define ROWS_Y (PREV_Y + PREV_H + 3)
#define ROW_H 16                          // six rows end above UI_KEYS_Y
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
    rows[n++] = UI_GEN_ROW_OUTPUT;
    return n;
}

// sin(2 pi p) by Bhaskara's formula per half period (error under 0.2 %): no libm on the target
static float sine(float p) {
    float u = p < 0.5f ? 2 * p : 2 * p - 1, q = u * (1 - u);
    float s = 16 * q / (5 - 4 * q);
    return p < 0.5f ? s : -s;
}

float ui_gen_wave(uint8_t shape, float p, uint8_t duty, uint8_t symmetry) {
    switch (shape) {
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

static int mv_y(int32_t mv) {
    if (mv > PLOT_MV) mv = PLOT_MV;
    if (mv < -PLOT_MV) mv = -PLOT_MV;
    return PLOT_Y + PLOT_H / 2 - (int)((int64_t)mv * (PLOT_H / 2) / PLOT_MV);
}

static int bar_y(const gfx_font_t *f) { return (UI_STATUS_H - 1 - f->height) / 2 + 1; }

static void status_bar(const ui_gen_view_t *v) {
    gfx_fill(0, 0, GFX_W, UI_STATUS_H - 1, UI_BG);
    gfx_hline(0, UI_STATUS_H - 1, GFX_W, UI_FRAME);
    int x = ui_tag(2, 2, 14, "GEN", &font_medium, UI_ACCENT, UI_BLACK) + 4;
    x = ui_tag(x, 2, 14, v->on ? "ON" : "OFF", &font_medium, v->on ? UI_GREEN : UI_FRAME,
               v->on ? UI_BLACK : UI_TEXT) + 6;
    char f[24];
    x = gfx_text(x, bar_y(&font_medium), ui_shape_names[v->shape & 3], &font_medium, UI_TEXT) + 6;
    gfx_text(x, bar_y(&font_medium), ui_fmt_si_short(f, v->freq_hz, "Hz"), &font_medium, UI_TEXT);

    int r = GFX_W - 2 - 17;
    ui_battery(r, 5, v->battery, v->battery_low, v->battery_charging);
    r -= 4;
    if (v->usb) {
        r -= gfx_text_width("USB", &font_small);
        gfx_text(r, bar_y(&font_small), "USB", &font_small, UI_TEXT);
    }
}

static void preview(const ui_gen_view_t *v) {
    ui_panel(PREV_X, PREV_Y, PREV_W, PREV_H);
    static const struct {
        int32_t mv;
        const char *label;
    } marks[] = {{PLOT_MV, "+5V"}, {0, "0"}, {-PLOT_MV, "-5V"}};
    for (unsigned i = 0; i < sizeof marks / sizeof marks[0]; i++) {
        int y = mv_y(marks[i].mv);
        gfx_hdots(PLOT_X, y, PLOT_W, marks[i].mv ? 4 : 2, UI_FRAME);
        int w = gfx_text_width(marks[i].label, &font_small);
        gfx_text(PLOT_X - 4 - w, y - font_small.height / 2, marks[i].label, &font_small, UI_MUTED);
    }
    uint8_t c = v->on ? UI_ACCENT : UI_MUTED;
    int py = 0;
    for (int i = 0; i < PLOT_W; i++) {  // two periods
        float p = (float)(2 * i % PLOT_W) / PLOT_W;
        float w = ui_gen_wave(v->shape, p, v->duty, v->symmetry);
        int y = mv_y(v->offset_mv + (int32_t)(w * v->amp_mv / 2));
        if (i) gfx_line(PLOT_X + i - 1, py, PLOT_X + i, y, c);
        py = y;
    }

    // Levels at a High-Z load, right-aligned: "High 500mV  Low -500mV"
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

    if (v->freq_hz > 0) {
        char t[24];
        ui_fmt_si_short(t, 1.0f / (float)v->freq_hz, "s");
        int x = PREV_X + PREV_W - 6 - gfx_text_width(t, &font_small);
        int y = PREV_Y + PREV_H - 3 - font_small.height;
        gfx_text(x, y, t, &font_small, UI_TEXT);
        gfx_text(x - gfx_text_width("Period ", &font_small), y, "Period ", &font_small, UI_MUTED);
    }
    if (!v->on) {
        gfx_text(PLOT_X + 4, PREV_Y + 3, "Output off", &font_small, UI_MUTED);
    }
}

static const char *row_name(uint8_t row) {
    static const char *const names[] = {"Shape", "Frequency", "Amplitude", "Offset", "Duty", "Symmetry", "Output"};
    return names[row];
}

static bool row_live(const ui_gen_view_t *v, uint8_t row) {
    return !(v->levels_fixed && (row == UI_GEN_ROW_AMP || row == UI_GEN_ROW_OFFSET));
}

static const char *row_value(const ui_gen_view_t *v, uint8_t row, char *buf) {
    switch (row) {
    case UI_GEN_ROW_SHAPE: return ui_shape_names[v->shape & 3];
    case UI_GEN_ROW_FREQ: return ui_fmt_si_short(buf, v->freq_hz, "Hz");
    case UI_GEN_ROW_AMP: return ui_fmt_si_short(buf, (float)v->amp_mv / 1000.0f, "Vpp");
    case UI_GEN_ROW_OFFSET: return ui_fmt_si_short(buf, (float)v->offset_mv / 1000.0f, "V");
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
    if (sel && id == UI_GEN_ROW_SHAPE) {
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
    preview(v);
    uint8_t rows[UI_GEN_ROWS_MAX];
    int n = ui_gen_rows(v, rows);
    for (int i = 0; i < n; i++) {
        row(v, rows[i], ROWS_Y + i * ROW_H, i == v->sel);
    }

    ui_key_t k[4];
    char f[24], a[24];
    if (v->editing) {
        ui_numedit_keys(&v->edit, k);
    } else {
        k[0] = (ui_key_t){"Shape", ui_shape_names[v->shape & 3], 0, true};
        k[1] = (ui_key_t){"Freq", ui_fmt_si_short(f, v->freq_hz, "Hz"), 0, true};
        k[2] = (ui_key_t){"Ampl", ui_fmt_si_short(a, (float)v->amp_mv / 1000.0f, "V"), 0, !v->levels_fixed};
        k[3] = (ui_key_t){"Output", v->on ? "ON" : "OFF", v->on ? UI_GREEN : 0, true};
    }
    ui_softkeys(k, UI_KEYS_Y, UI_KEYS_H, -1);
    if (v->toast[0]) {
        ui_toast_at(v->toast, UI_ACCENT, PREV_Y + PREV_H - 24);
    }
}
