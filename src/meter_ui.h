// Image 2's meter screen (UI toolkit, src/ui/meter_screen.c), keys and once-a-second log line, on meter.c.
#ifndef METER_UI_H
#define METER_UI_H

#include <stdbool.h>
#include <stdint.h>

struct meter_trend;
void meter_ui_init(void);           // after lcd_init: the toolkit's palette and frame (else the first poll does it)
// Entering the meter screen: the trend in STORAGE (held until the next enter), restarted; a full redraw
void meter_ui_enter(struct meter_trend *storage, uint32_t now);
bool meter_ui_poll(uint32_t now);   // call often: trend points, redraws only on change at most 10 Hz; true: sent
void meter_ui_key(int key, uint32_t now);
void meter_ui_hold(int key, uint32_t now);  // a key held 1 s: Trig/REL switches auto hold on or off
void meter_ui_log(void);
void meter_ui_redraw(void);          // full redraw on the next poll (after an overlay)
void meter_ui_toast(const char *text, uint32_t now);
// The trend's time span (meterfmt.h METER_SPAN_*): Up/Down on the meter screen; kept with the settings
uint8_t meter_ui_trend_span(void);
void meter_ui_set_trend_span(uint8_t span);

#endif
