#include "meter_screen.h"

// Rows below the status bar: function row (or the current band), reading, note, bar, statistics, trend, keys
#define BAND_Y 20
#define BAND_H 26
#define READING_Y 53
#define NOTE_Y 122
#define BAR_Y 139
#define STATS_Y 151
#define TREND_Y 164
#define KEYS_H 16
#define KEYS_Y (GFX_H - KEYS_H)
#define TREND_H (KEYS_Y - 5 - TREND_Y)
#define MARGIN 8
// The big view (no trend): the reading up to 3/2 size, the rest moved down
#define BIG_NOTE_Y 157
#define BIG_BAR_Y 174
#define BIG_STATS_Y 186
#define BIG_HINT_Y 206  // the keys for the trend and current, above the soft keys

static bool is_ohm(const char *s) {
    return (s[0] == 'O' && s[1] == 'H' && s[2] == 'M') || ((uint8_t)s[0] == 0xCE && (uint8_t)s[1] == 0xA9);
}

void ui_meter_text(char *out, int cap, const char *in) {
    int k = 0;
    for (const char *s = in ? in : ""; *s && k + 1 < cap; s++) {
        if (is_ohm(s)) {
            out[k++] = UI_OHM[0];
            s += s[0] == 'O' ? 2 : 1;
        } else if (s[0] == 'u' && (s[1] == 'F' || s[1] == 'A' || s[1] == 'V' || is_ohm(s + 1))) {
            out[k++] = UI_MICRO[0];
        } else {
            out[k++] = *s;
        }
    }
    if (cap > 0) {
        out[k] = 0;
    }
}

int ui_meter_permille(float value, const char *label) {
    if (!label) {
        return -1;
    }
    float fs = 0;
    const char *s = label;
    while (*s >= '0' && *s <= '9') {
        fs = fs * 10.0f + (float)(*s++ - '0');
    }
    switch (*s) {
    case 'p': fs *= 1e-12f; break;
    case 'n': fs *= 1e-9f; break;
    case 'u': fs *= 1e-6f; break;
    case 'm': fs *= 1e-3f; break;
    case 'k': fs *= 1e3f; break;
    case 'M': fs *= 1e6f; break;
    default: break;
    }
    float a = value < 0 ? -value : value;
    if (fs <= 0 || !(a >= 0)) {
        return -1;
    }
    return a >= fs ? 1000 : (int)(a / fs * 1000.0f + 0.5f);
}

static int bar_y(const gfx_font_t *f) { return (UI_STATUS_H - 1 - f->height) / 2 + 1; }

static void status_bar(const ui_meter_view_t *v) {
    gfx_fill(0, 0, GFX_W, UI_STATUS_H - 1, UI_BG);
    gfx_hline(0, UI_STATUS_H - 1, GFX_W, UI_FRAME);
    int x = ui_tag(2, 2, 14, v->func, &font_medium, v->current ? UI_RED : UI_CH1,
                   v->current ? UI_WHITE : UI_BLACK) + 6;
    if (v->have_frame) {
        x = gfx_text(x, bar_y(&font_medium), v->autorange ? "AUTO" : "MANUAL", &font_medium,
                     v->autorange ? UI_TEXT : UI_ACCENT) + 6;
    }
    if (v->hold) {
        x = ui_tag(x, 2, 14, "HOLD", &font_medium, UI_RED, UI_WHITE) + 4;  // as the scope's STOP: the same key
    } else if (v->held) {
        x = ui_tag(x, 2, 14, "AUTO HOLD", &font_medium, UI_RED, UI_WHITE) + 4;
    } else if (v->autohold) {
        x = gfx_text(x, bar_y(&font_medium), "AUTO HOLD", &font_medium, UI_MUTED) + 6;  // armed: waiting for a steady reading
    }
    if (v->rel) {
        ui_tag(x, 2, 14, "REL", &font_medium, UI_VIOLET, UI_BLACK);
    }

    int r = GFX_W - 2 - 17, sy = bar_y(&font_small);
    ui_battery(r, 5, v->battery, v->battery_low, v->battery_charging);
    r -= 3;
    if (v->battery >= 0) {
        char pct[8];
        ui_fmt_fixed(pct, v->battery > 100 ? 100 : v->battery, 0);
        int n = 0;
        while (pct[n]) {
            n++;
        }
        pct[n] = '%';
        pct[n + 1] = 0;
        r -= gfx_text_width(pct, &font_small);
        gfx_text(r, sy, pct, &font_small, UI_TEXT);
        r -= 6;
    }
    if (v->usb) {
        r -= gfx_text_width("USB", &font_small);
        gfx_text(r, sy, "USB", &font_small, UI_TEXT);
        r -= 6;
    }
    static const char *const links[] = {"STARTING", "LINK", "STALLED", "NO LINK"};
    const char *ln = links[v->link & 3];
    if (v->link == UI_LINK_DOWN) {
        r -= gfx_text_width(ln, &font_small) + 6;
        ui_tag(r, 4, 11, ln, &font_small, UI_RED, UI_WHITE);
    } else {
        r -= gfx_text_width(ln, &font_small);
        gfx_text(r, sy, ln, &font_small, v->link == UI_LINK_OK ? UI_GREEN : UI_ACCENT);
    }
}

// Function and range; in current mode a red band nobody can miss
static void function_row(const ui_meter_view_t *v) {
    int ty = BAND_Y + (BAND_H - font_medium.height) / 2;
    const char *title = v->title ? v->title : "";
    if (v->current) {
        gfx_fill(0, BAND_Y, GFX_W, BAND_H, UI_RED);
        int x = gfx_text_scaled(6, BAND_Y + 1, "CURRENT", &font_medium, UI_WHITE, 2) + 10;
        int h = v->jack ? font_medium.height : BAND_H;  // the title over the jack to use, else the title alone
        gfx_text_box(x, BAND_Y, GFX_W - 6 - x, h, title, &font_medium, UI_WHITE, GFX_RIGHT);
        if (v->jack) gfx_text_box(x, BAND_Y + font_medium.height, GFX_W - 6 - x, font_medium.height, v->jack, &font_medium, UI_WHITE, GFX_RIGHT);
        return;
    }
    if (v->armed) {
        gfx_fill(0, BAND_Y, GFX_W, BAND_H, UI_ACCENT);
        gfx_text_box(0, BAND_Y, GFX_W, BAND_H, "HOR again within 3 s: current", &font_medium, UI_BLACK,
                     GFX_CENTRE);
        return;
    }
    if (v->group_n > 1) {  // the key's whole cycle, the current one marked: F3 steps through all three
        int x = 4;
        for (int i = 0; i < v->group_n; i++) {
            if (i == v->group_sel) {
                x = ui_tag(x, BAND_Y + (BAND_H - 16) / 2, 16, v->group[i], &font_medium, UI_CH1, UI_BLACK) + 6;
            } else {
                x = gfx_text(x + 4, ty, v->group[i], &font_medium, UI_MUTED) + 10;
            }
        }
    } else {
        gfx_text(8, ty, title, &font_medium, UI_TEXT);
    }
    if (v->have_frame && v->range[0]) {
        int w = gfx_text_width(v->range, &font_medium);
        gfx_text(GFX_W - 8 - w, ty, v->range, &font_medium, UI_TEXT);
        int lw = gfx_text_width("Range", &font_small);
        gfx_text(GFX_W - 8 - w - 5 - lw, ty + 2, "Range", &font_small, UI_MUTED);
    }
    gfx_hline(0, BAND_Y + BAND_H, GFX_W, UI_FRAME);
}

static void reading(const ui_meter_view_t *v) {
    uint8_t c = v->have ? UI_TEXT : UI_MUTED;  // one colour in every mode; the band and tags carry the state (owner)
    int note_y = v->big ? BIG_NOTE_Y : NOTE_Y, bar_y = v->big ? BIG_BAR_Y : BAR_Y;
    ui_meter_reading(MARGIN, READING_Y + (v->big ? 3 : 0), GFX_W - 2 * MARGIN, v->have ? v->reading : "----",
                     v->have && v->unit[0] ? v->unit : 0, c, v->big);
    if (v->rel) {
        int x = gfx_text(MARGIN, note_y, "REL", &font_medium, UI_VIOLET) + 6;
        gfx_text(x, note_y, v->rel_ref, &font_medium, UI_TEXT);
    }
    if (v->note) {  // right-aligned
        int w = gfx_text_width(v->note, &font_medium);
        gfx_text(GFX_W - MARGIN - w, note_y, v->note, &font_medium, v->note_colour ? v->note_colour : UI_ACCENT);
    }
    if (v->bar >= 0) {
        ui_bar(MARGIN, bar_y, GFX_W - 2 * MARGIN, 5, v->bar, v->ol ? UI_ACCENT : UI_CH1);
    } else if (v->info[0]) {
        gfx_text(MARGIN, bar_y - 1, v->info, &font_small, UI_MUTED);
    }
}

// Value text without the space before its unit, so four fit on one small-font line
static void compact(char *out, int cap, const char *in) {
    int k = 0;
    for (; *in && k + 1 < cap; in++) {
        if (*in != ' ') out[k++] = *in;
    }
    out[k] = 0;
}

// Min, max, average and count on one line: labels muted, values in text colour
static void stats(const ui_meter_view_t *v, int y) {
    char b[4][16];
    compact(b[0], 16, v->min);
    compact(b[1], 16, v->max);
    compact(b[2], 16, v->avg);
    ui_fmt_fixed(b[3], (int32_t)v->n, 0);
    static const char *const labels[4] = {"Min", "Max", "Avg", "n"};
    static const int cols[4] = {MARGIN, 88, 168, 248};  // a column per item; a long value pushes the next on
    int x = MARGIN;
    for (int i = 0; i < 4; i++) {
        x = gfx_text(x > cols[i] ? x : cols[i], y, labels[i], &font_small, UI_MUTED) + 4;
        int end = x + gfx_text_width(b[i], &font_small);
        gfx_text_box(x, y, GFX_W - MARGIN - x, 10, b[i], &font_small, v->n ? UI_TEXT : UI_MUTED, GFX_LEFT);
        x = end + 8;
    }
}

// Bring-up counters (debug only): frames, bad frames and the newest raw frame
static int debug_line(const ui_meter_view_t *v, int y) {
    char b[14];
    int x = gfx_text(MARGIN, y, "Frames ", &font_small, UI_MUTED);
    x = gfx_text(x, y, ui_fmt_fixed(b, (int32_t)v->frames, 0), &font_small, UI_TEXT);
    x = gfx_text(x, y, "  Bad ", &font_small, UI_MUTED);
    gfx_text(x, y, ui_fmt_fixed(b, (int32_t)v->bad, 0), &font_small, v->bad ? UI_RED : UI_TEXT);
    gfx_text_box(130, y, GFX_W - MARGIN - 130, 10, v->frame_hex, &font_small, UI_MUTED, GFX_RIGHT);
    return 12;
}

// Key hints for what the soft keys don't show: key names in text colour, their action muted
static void hints(const ui_meter_view_t *v, int y) {
    const char *const parts[] = {"CH1/2", " Trend      ", "HOR", v->current ? " Leave current" : " Current"};
    const char *const tparts[] = {"Meas", " Hi-res  ", "Auto", " Type  ", "Left", " CJ  ", "Right", " Unit"};
    const char *const *p = v->temp ? tparts : parts;
    int n = v->temp ? 8 : 4, w = 0;
    for (int i = 0; i < n; i++) w += gfx_text_width(p[i], &font_small);
    int x = (GFX_W - w) / 2;  // centred
    for (int i = 0; i < n; i++) x = gfx_text(x, y, p[i], &font_small, i % 2 ? UI_MUTED : UI_TEXT);
}

void ui_meter_draw(const ui_meter_view_t *v) {
    gfx_clip_reset();
    gfx_clear(UI_BG);  // never 0: the FPGA layer stays hidden on this screen
    status_bar(v);
    function_row(v);
    reading(v);
    if (v->big) {
        stats(v, BIG_STATS_Y);
        if (v->debug) {
            debug_line(v, BIG_HINT_Y);
        } else {
            hints(v, BIG_HINT_Y);
        }
    } else {
        stats(v, STATS_Y);
        int ty = TREND_Y;
        if (v->debug) ty += debug_line(v, ty);
        ui_trend(MARGIN, ty, GFX_W - 2 * MARGIN, TREND_H - (ty - TREND_Y), &v->trend);
    }
    ui_key_t k[4];
    for (int i = 0; i < 4; i++) {
        k[i] = (ui_key_t){v->key_title[i], v->key_value[i], 0, v->key_title[i] != 0};
    }
    ui_softkeys(k, KEYS_Y, KEYS_H, v->key_sel);
    if (v->toast[0]) {
        ui_toast_at(v->toast, UI_ACCENT, KEYS_Y - 18 - 4);
    }
}
