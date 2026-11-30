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

// Trigger point: a small triangle on the grid's top edge, pointing down
static void position_marker(int dx) {
    int x = clamp(UI_SCOPE_CX + dx, UI_GRID_X + 4, UI_GRID_X + UI_GRID_W - 5);
    for (int i = 0; i < 5; i++) {
        gfx_hline(x - (4 - i), UI_GRID_Y + i, 2 * (4 - i) + 1, UI_ACCENT);
    }
}

static void footer(const ui_scope_view_t *v) {
    int y = UI_FOOT_Y + 1;
    gfx_hline(0, UI_FOOT_Y, GFX_W, UI_FRAME);
    for (int i = 0; i < 2; i++) {
        const ui_scope_ch_t *c = &v->ch[i];
        ui_channel_readout(2 + 102 * i, y, 100, i + 1, c->on, c->vdiv, c->coupling, c->probe);
    }
    int x = gfx_text(208, y + 6, "Sweep", &font_small, UI_MUTED) + 4;
    x = gfx_text(x, y + 4, v->sweep ? v->sweep : "", &font_medium, UI_TEXT) + 4;
    if (v->emu) {
        x = ui_tag(x, y + 4, 11, "EMU", &font_small, UI_ACCENT, UI_BLACK) + 2;
    }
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
        .usb = v->usb, .gen = v->gen,
    };
    ui_status_bar(&s);

    for (int i = 1; i >= 0; i--) {  // CH1 drawn last, on top
        if (v->ch[i].on) {
            ground_marker(i + 1, v->ch[i].pos);
        }
    }
    level_marker(v->trig_ch, v->trig_y);
    position_marker(v->trig_x);

    if (v->readouts && v->nmeas) {
        ui_meas_t m[UI_SCOPE_MEAS];
        int n = v->nmeas > UI_SCOPE_MEAS ? UI_SCOPE_MEAS : v->nmeas;
        for (int i = 0; i < n; i++) {
            m[i] = (ui_meas_t){v->meas_name[i], v->meas_value[i], ui_channel_colour(v->meas_ch)};
        }
        const char *title = v->meas_ch == 2 ? "CH2" : "CH1";
        ui_meas_panel(UI_GRID_X + UI_GRID_W - 108, UI_GRID_Y + 7, 104, title, m, n);
    }
    footer(v);

    if (menu && ui_menu_is_open(menu)) {
        ui_menu_draw(menu);
    } else {
        ui_key_t k[4];
        for (int i = 0; i < 4; i++) {
            k[i] = (ui_key_t){v->key_title[i], v->key_value[i][0] ? v->key_value[i] : 0, v->key_colour[i],
                              v->key_title[i] != 0};
        }
        ui_softkeys(k, UI_SCOPE_KEYS_Y, UI_SCOPE_KEYS_H, -1);
    }
    if (v->toast[0]) {
        ui_toast_at(v->toast, UI_ACCENT, UI_SCOPE_KEYS_Y - 18 - 6);
    }
    if (v->msg_title) {
        ui_msgbox(v->msg_title, v->msg_text ? v->msg_text : "", UI_ACCENT);
    }
}
