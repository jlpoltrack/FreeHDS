#include "power_ui.h"

#include "gen_ui.h"
#include "lcd.h"
#include "meter_ui.h"
#include "modes.h"
#include "scope_ui.h"
#include "ui/fonts.h"
#include "ui/gfx.h"

#define SHOW_AFTER_MS 250U  // a short press (a tap) shows nothing
#define BOX_W 200
#define BOX_H 64

static bool shown;
static uint32_t since, last_flush;

static void draw(const char *title, int permille) {
    int x = (GFX_W - BOX_W) / 2, y = (GFX_H - BOX_H) / 2;
    gfx_fill(x, y, BOX_W, BOX_H, UI_PANEL);
    gfx_rect(x, y, BOX_W, BOX_H, UI_ACCENT);
    gfx_text_box(x, y + 8, BOX_W, 16, title, &font_medium, UI_TEXT, GFX_CENTRE);
    if (permille >= 0) {
        gfx_rect(x + 16, y + 34, BOX_W - 32, 12, UI_FRAME);
        gfx_fill(x + 18, y + 36, (BOX_W - 36) * permille / 1000, 8, UI_ACCENT);
        gfx_text_box(x, y + 48, BOX_W, 12, "release to cancel", &font_small, UI_MUTED, GFX_CENTRE);
    }
    lcd_flush();
}

bool power_ui_poll(bool held, uint32_t now, uint32_t hold_ms) {
    if (!held) {
        if (shown) {
            shown = false;
            enum app_mode m = modes_current();  // only the shown screen: the others redraw on entry
            if (m == MODE_SCOPE) scope_ui_redraw();
            else if (m == MODE_METER) meter_ui_redraw();
            else gen_ui_enter();
        }
        since = now;
        return false;
    }
    uint32_t t = now - since;
    if (t >= hold_ms) return true;
    if (t >= SHOW_AFTER_MS && (!shown || now - last_flush >= 100U)) {
        shown = true;
        last_flush = now;
        draw("Hold to power off", (int)(t * 1000U / hold_ms));
    }
    return false;
}

void power_ui_final(void) { draw("Powering off", -1); }
bool power_ui_shown(void) { return shown; }
