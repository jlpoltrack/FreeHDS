#include "scope_screen.h"

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Channel ground marker in the left margin: numbered tab, tip touching the grid
static void ground_marker(int ch, int pos) {
    int y = clamp(UI_SCOPE_CY - pos, UI_GRID_Y + 5, UI_GRID_Y + UI_GRID_H - 6);
    uint8_t c = ui_channel_colour(ch);
    char tag[2] = {(char)('0' + ch), 0};
    gfx_fill(0, y - 5, 8, 11, c);
    gfx_text(1, y - 5, tag, &font_small, UI_BLACK);
    gfx_vline(8, y - 3, 7, c);
    gfx_vline(9, y - 1, 3, c);
}

static bool (*ref_read)(unsigned n, unsigned off, int8_t *buf, unsigned len);
void ui_scope_ref_reader(bool (*read)(unsigned n, unsigned off, int8_t *buf, unsigned len)) { ref_read = read; }

// A reference's count as drawn: scaled about its position at the save (Follow), counts above the centre
static int ref_y(const ui_scope_view_t *v, unsigned n, int c) {
    float y = (float)v->ref_to[n] + (float)(c - v->ref_from[n]) * v->ref_gain[n];
    return UI_SCOPE_CY - (int)(y < -1000.0f ? -1000.0f : y > 1000.0f ? 1000.0f : y + (y < 0 ? -0.5f : 0.5f));
}

// The shown references in violet, under everything but the FPGA's traces, each column joined to the one before;
// "Rn" at the right end. Read a chunk at a time: the points are not kept in RAM. Scaled, a column that was off the
// screen at the save (the readout clipped it) is left out.
static void references(const ui_scope_view_t *v) {
    gfx_rect_t was = gfx_clip_get();
    gfx_clip(UI_GRID_X + 1, UI_GRID_Y + 1, UI_GRID_W - 2, UI_GRID_H - 2);
    for (unsigned n = 0; n < UI_SCOPE_REFS && ref_read; n++) {
        if (!(v->refs >> n & 1U)) continue;
        int8_t b[60];
        bool scaled = v->ref_gain[n] != 1.0f || v->ref_from[n] != v->ref_to[n], joined = false;
        int col = 0, top = 0, bot = 0;
        for (unsigned off = 0; off < UI_REF_POINTS && ref_read(n, off, b, sizeof b); off += sizeof b) {
            for (unsigned j = 0; j < sizeof b; j += 2, col++) {
                int hi = b[j] > b[j + 1] ? b[j] : b[j + 1], lo = b[j] + b[j + 1] - hi;
                if (scaled && (hi >= 127 || lo <= -128)) {
                    joined = false;
                    continue;
                }
                int y0 = ref_y(v, n, hi), y1 = ref_y(v, n, lo), d0 = y0, d1 = y1;
                if (joined && d0 > bot) d0 = bot;  // below the last column: reach up to it
                if (joined && d1 < top) d1 = top;
                gfx_vline(UI_TRACE_X0 + col, d0, d1 - d0 + 1, UI_VIOLET);
                top = y0, bot = y1, joined = true;
            }
        }
        if (col && joined) {
            char tag[3] = {'R', (char)('1' + n), 0};
            int y = clamp((top + bot) / 2 - 5, UI_GRID_Y + 2, UI_GRID_Y + UI_GRID_H - 12);
            gfx_text(UI_GRID_X + UI_GRID_W - 15, y, tag, &font_small, UI_VIOLET);
        }
    }
    gfx_clip_set(was);
}

// Trigger level marker in the right margin, in the source's colour, tip touching the grid
static void level_marker(int ch, int counts) {
    int y = clamp(UI_SCOPE_CY - counts, UI_GRID_Y + 5, UI_GRID_Y + UI_GRID_H - 6);
    uint8_t c = ui_channel_colour(ch);
    int x = UI_GRID_X + UI_GRID_W;
    gfx_vline(x, y - 1, 3, c);
    gfx_vline(x + 1, y - 3, 7, c);
    gfx_fill(x + 2, y - 5, GFX_W - x - 2, 11, c);
    gfx_text(x + 2, y - 5, "T", &font_small, UI_BLACK);
}

static void markers(const ui_scope_view_t *v) {
    for (int i = 1; i >= 0; i--) {  // CH1 drawn last, on top
        if (v->ch[i].on) ground_marker(i + 1, v->ch[i].pos);
    }
    level_marker(v->trig_ch, v->trig_y);
}

// Trigger point: a small triangle on the grid's top edge, pointing down. Past the edge (the horizontal
// position moved it off the screen) a triangle pointing out of the screen sits at that edge instead.
static void position_marker(int dx) {
    int lo = UI_GRID_X + 4, hi = UI_GRID_X + UI_GRID_W - 5, x = UI_SCOPE_CX + dx;
    if (x >= lo && x <= hi) {
        for (int i = 0; i < 5; i++) {
            gfx_hline(x - (4 - i), UI_GRID_Y + i, 2 * (4 - i) + 1, UI_ACCENT);
        }
        return;
    }
    bool left = x < lo;
    for (int i = 0; i < 5; i++) {  // apex at the edge, 9 rows tall at the base
        gfx_vline(left ? UI_GRID_X + i : UI_GRID_X + UI_GRID_W - 1 - i, UI_GRID_Y + 4 - i, 2 * i + 1, UI_ACCENT);
    }
}

// One row of frames along the grid's bottom: a box per frame, its value inside when it fits; the tag at left
static void decode_strip(const ui_scope_view_t *v) {
    int y = UI_DECODE_Y, h = 13;
    int tx = ui_tag(UI_GRID_X + 2, y + 1, 11, v->decode, &font_small, v->dec_colour, UI_BLACK) + 3;
    for (int i = 0; i < v->nlabels; i++) {
        const ui_dec_label_t *l = &v->labels[i];
        int x0 = UI_TRACE_X0 + l->x0, x1 = UI_TRACE_X0 + l->x1;
        if (x0 < tx) continue;  // starts under the tag
        uint8_t c = l->error ? UI_RED : v->dec_colour;
        int w = x1 - x0 + 1;
        if (w < 3) {
            gfx_vline(x0, y + 2, h - 4, c);
            continue;
        }
        gfx_fill(x0, y, w, h, UI_PANEL);
        gfx_rect(x0, y, w, h, c);
        if (gfx_text_width(l->text, &font_small) + 2 <= w) {
            gfx_text_box(x0, y + 1, w, h - 2, l->text, &font_small, l->error ? UI_RED : UI_TEXT, GFX_CENTRE);
        }
    }
}

static void vdots(int x, int y, int h, int step, uint8_t c) {
    for (int i = 0; i < h; i += step) gfx_pixel(x, y + i, c);
}

// Cursor number in a small box: filled while the arrows move it, outlined otherwise
static void cursor_tag(int x, int y, int n, bool sel) {
    char t[2] = {(char)('0' + n), 0};
    gfx_fill(x, y, 8, 11, sel ? UI_PINK : UI_PANEL);
    gfx_rect(x, y, 8, 11, UI_PINK);
    gfx_text(x + 1, y, t, &font_small, sel ? UI_BLACK : UI_PINK);
}

// From the grid's first line to its last (8 x 12 divisions of 25 px), where the FPGA draws them
#define CUR_X0 UI_GRID_X
#define CUR_Y0 UI_GRID_Y
#define CUR_W (UI_CURSOR_COLS + 1)
#define CUR_H (2 * UI_CURSOR_MAX + 1)

static int cur_px(const ui_scope_view_t *v, int i) { return CUR_X0 + clamp(v->cur_x[i], 0, UI_CURSOR_COLS); }
static int cur_py(const ui_scope_view_t *v, int i) {
    return clamp(UI_SCOPE_CY - v->cur_y[i], CUR_Y0, CUR_Y0 + CUR_H - 1);
}
// Line I of the time (VOLT 0) or voltage (1) pair is the one the arrows move
static bool cur_selected(const ui_scope_view_t *v, int volt, int i) {
    return v->cur_axis == volt && (v->cur_sel == 2 || v->cur_sel == i);
}

// Time cursors as vertical lines, voltage cursors as horizontal ones: solid when selected, else dotted
static void cursor_lines(const ui_scope_view_t *v) {
    for (int i = 0; i < 2; i++) {
        if (cur_selected(v, 0, i)) gfx_vline(cur_px(v, i), CUR_Y0, CUR_H, UI_PINK);
        else vdots(cur_px(v, i), CUR_Y0, CUR_H, 3, UI_PINK);
        if (cur_selected(v, 1, i)) gfx_hline(CUR_X0, cur_py(v, i), CUR_W, UI_PINK);
        else gfx_hdots(CUR_X0, cur_py(v, i), CUR_W, 3, UI_PINK);
    }
}

// Numbers drawn last, over the panels: time cursors' at the top, voltage cursors' at the left edge
static void cursor_tags(const ui_scope_view_t *v) {
    for (int i = 0; i < 2; i++) {
        int x = cur_px(v, i), y = cur_py(v, i);
        cursor_tag(x + 9 > CUR_X0 + CUR_W ? x - 8 : x + 1, CUR_Y0 + 6, i + 1, cur_selected(v, 0, i));
        cursor_tag(CUR_X0 + 1, y - 11 < CUR_Y0 ? y + 1 : y - 11, i + 1, cur_selected(v, 1, i));
    }
}

// Readout box at the grid's top left, clear of the voltage tags: dT = T2 - T1, 1/dT, V1 and V2 from the
// channel's 0 V, dV = V2 - V1
static void cursor_box(const ui_scope_view_t *v) {
    char t[5][20];
    float dt = (float)(v->cur_x[1] - v->cur_x[0]) * v->cur_s_per_col;
    int pos = v->ch[v->cur_ch == 2 ? 1 : 0].pos;
    float vpc = v->cur_v_per_count, v1 = (float)(v->cur_y[0] - pos) * vpc, v2 = (float)(v->cur_y[1] - pos) * vpc;
    ui_fmt_si(t[0], dt, "s");
    const char *inv = dt != 0 ? ui_fmt_si(t[1], 1.0f / (dt < 0 ? -dt : dt), "Hz") : "----";
    ui_fmt_si(t[2], v1, "V");
    ui_fmt_si(t[3], v2, "V");
    ui_fmt_si(t[4], v2 - v1, "V");
    uint8_t c = ui_channel_colour(v->cur_ch);
    ui_meas_t m[5] = {{"dT", t[0], 0}, {"1/dT", inv, 0}, {"V1", t[2], c}, {"V2", t[3], c}, {"dV", t[4], c}};
    ui_meas_panel(UI_GRID_X + 12, UI_GRID_Y + 18, 104, v->cur_ch == 2 ? "Cursors CH2" : "Cursors CH1", m, 5);
}

static void footer(const ui_scope_view_t *v) {
    int y = UI_FOOT_Y + 1;
    gfx_hline(0, UI_FOOT_Y, GFX_W, UI_FRAME);
    for (int i = 0; i < 2; i++) {
        const ui_scope_ch_t *c = &v->ch[i];
        ui_channel_readout(2 + 102 * i, y, 102, i + 1, c->on, c->vdiv, c->coupling, c->probe);  // to 206: Sweep at 208
    }
    int x = gfx_text(208, y + 6, "Sweep", &font_small, UI_MUTED) + 4;
    x = gfx_text(x, y + 4, v->sweep ? v->sweep : "", &font_medium, UI_TEXT) + 4;
    if (v->cal_fb) {
        ui_tag(x, y + 4, 11, "CAL", &font_small, UI_RED, UI_WHITE);
    }
}

void ui_scope_draw(const ui_scope_view_t *v, const ui_menu_t *menu) {
    gfx_clip_reset();
    gfx_clear(UI_BG);
    gfx_fill(UI_GRID_X, UI_GRID_Y, UI_GRID_W, UI_GRID_H, UI_CLEAR);  // the FPGA's graticule and traces

    ui_status_t s = {
        .running = v->running, .state = v->state, .timebase = v->timebase, .trig_ch = v->trig_ch,
        .trig_rising = v->trig_rising, .trig_level = v->trig_level, .rate = v->rate, .battery = v->battery,
        .battery_low = v->battery_low, .battery_charging = v->battery_charging, .usb = v->usb, .gen = v->gen,
    };
    ui_status_bar(&s);
    if (v->refs) references(v);

    markers(v);
    if (!v->trig_hidden) position_marker(v->trig_x);
    if (v->cursors) cursor_lines(v);

    int py = UI_GRID_Y + (v->cursors ? 18 : 7);  // with the cursors, below the time lines' tags (as the cursor box)
    if (v->readouts && v->nmeas && v->meas_both) {  // CH1's panel left of CH2's
        ui_meas_t m1[UI_SCOPE_MEAS_BOTH], m2[UI_SCOPE_MEAS_BOTH];
        int n = v->nmeas > UI_SCOPE_MEAS_BOTH ? UI_SCOPE_MEAS_BOTH : v->nmeas;
        for (int i = 0; i < n; i++) {
            m1[i] = (ui_meas_t){v->meas_name[i], v->meas_value[i], ui_channel_colour(1)};
            m2[i] = (ui_meas_t){v->meas_name[i], v->meas_value2[i], ui_channel_colour(2)};
        }
        ui_meas_panel(UI_GRID_X + UI_GRID_W - 216, py, 104, "CH1", m1, n);
        ui_meas_panel(UI_GRID_X + UI_GRID_W - 108, py, 104, "CH2", m2, n);
    } else if (v->readouts && v->nmeas) {
        ui_meas_t m[UI_SCOPE_MEAS];
        int n = v->nmeas > UI_SCOPE_MEAS ? UI_SCOPE_MEAS : v->nmeas;
        for (int i = 0; i < n; i++) {
            m[i] = (ui_meas_t){v->meas_name[i], v->meas_value[i], ui_channel_colour(v->meas_ch)};
        }
        const char *title = v->meas_record ? (v->meas_ch == 2 ? "CH2 Record" : "CH1 Record") : v->meas_ch == 2 ? "CH2" : "CH1";
        ui_meas_panel(UI_GRID_X + UI_GRID_W - 108, py, 104, title, m, n);
    }
    if (v->cursors) {
        cursor_box(v);
        cursor_tags(v);
    }
    footer(v);
    if (v->decode[0]) decode_strip(v);

    if (menu && ui_menu_is_open(menu)) {
        ui_menu_draw(menu);
    } else {
        ui_key_t k[4];
        for (int i = 0; i < 4; i++) {
            k[i] = (ui_key_t){v->key_title[i], v->key_value[i][0] ? v->key_value[i] : 0, v->key_colour[i],
                              v->key_title[i] != 0};
        }
        ui_softkeys(k, UI_SCOPE_KEYS_Y, UI_SCOPE_KEYS_H, v->key_sel - 1);
        markers(v);  // again over the keys: at -3.5 to -4 div they sit in the keys' rows
    }
    if (v->toast[0]) {
        ui_toast_at(v->toast, UI_ACCENT, UI_SCOPE_KEYS_Y - 18 - 6);
    }
    if (v->prog_title[0]) ui_progress_box(v->prog_title, v->progress, v->prog_hint);
    if (v->msg_title) {
        ui_msgbox(v->msg_title, v->msg_text ? v->msg_text : "", UI_ACCENT);
        if (v->msg_keys) {
            ui_softkeys(v->msg_keys, UI_KEYS_Y, UI_KEYS_H, -1);
        } else if (v->msg_confirm) {
            ui_key_t k[4] = {{"Defaults", "Restore", UI_RED, true}, {0}, {0}, {"Dialog", "Cancel", 0, true}};
            ui_softkeys(k, UI_KEYS_Y, UI_KEYS_H, -1);
        }
    }
}
