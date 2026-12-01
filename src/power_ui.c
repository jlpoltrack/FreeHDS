#include "power_ui.h"

#include "gen_ui.h"
#include "lcd.h"
#include "meter_ui.h"
#include "modes.h"
#include "scope_ui.h"
#include "ui/widgets.h"

#define SHOW_AFTER_MS 250U  // a short press (a tap) shows nothing

static bool shown;
static uint32_t since, last_flush;

// The box goes over the frame, so it waits for a frame by DMA still on its way (the last one before power-off) or,
// for the periodic update, skips this pass
static bool draw(const char *title, int permille, bool wait) {
    if (lcd_flush_busy()) {
        if (!wait) return false;
        lcd_flush_wait();
    }
    ui_progress_box(title, permille, "release to cancel");
    lcd_flush();
    return true;
}

bool power_ui_poll(bool held, uint32_t now, uint32_t hold_ms) {
    if (!held) {
        if (shown) {
            shown = false;
            enum app_mode m = modes_current();  // only the shown screen: the others redraw on entry
            if (m == MODE_SCOPE) scope_ui_redraw();
            else if (m == MODE_METER) meter_ui_redraw();
            else gen_ui_redraw();
        }
        since = now;
        return false;
    }
    uint32_t t = now - since;
    if (t >= hold_ms) return true;
    if (t >= SHOW_AFTER_MS && (!shown || now - last_flush >= 100U)) {
        if (draw("Hold to power off", (int)(t * 1000U / hold_ms), false)) {
            shown = true;
            last_flush = now;
        }
    }
    return false;
}

void power_ui_final(const char *title) { draw(title, -1, true); }
bool power_ui_shown(void) { return shown; }
