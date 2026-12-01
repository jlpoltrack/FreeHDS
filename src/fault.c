// The main image's fault screen (review P10): startup.c's handler passes the stacked frame; the PC, LR and the fault
// registers go on screen by the CPU's own flush, and the watchdog resets about 19 s later (dropping the power hold).
#include "fault.h"

#include "gd32f303.h"
#include "lcd.h"
#include "ui/fonts.h"
#include "ui/gfx.h"

void fault_hex(char *out, uint32_t v) {
    for (int i = 0; i < 8; i++) out[i] = "0123456789ABCDEF"[v >> (28 - 4 * i) & 15U];
    out[8] = 0;
}

static int line(int y, const char *name, uint32_t v) {
    char hex[9];
    fault_hex(hex, v);
    int x = gfx_text(40, y, name, &font_medium, UI_WHITE);
    gfx_text(x, y, hex, &font_medium, UI_WHITE);
    return y + 16;
}

void fault_report(const uint32_t *frame) {
    if (!gfx_frame()) return;
    gfx_clip_reset();
    gfx_fill(30, 50, 260, 140, UI_RED);
    gfx_text(40, 58, "FAULT", &font_medium, UI_WHITE);
    int y = 78;
    y = line(y, "PC   ", frame[6]);
    y = line(y, "LR   ", frame[5]);
    y = line(y, "CFSR ", SCB->CFSR);
    y = line(y, "HFSR ", SCB->HFSR);
    y = line(y, "BFAR ", SCB->BFAR);
    gfx_text(40, y + 4, "Powers off in about 19 s", &font_small, UI_WHITE);
    lcd_flush();
    lcd_backlight(300);  // a fault before the first frame finds the panel dark (lcd_init)
}

void fault_trigger(void) {
    __asm volatile("udf #0");  // an undefined instruction: a UsageFault escalated to HardFault
}
