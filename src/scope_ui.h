// Image 3's screen and keys: fills the UI toolkit's scope view from scope.c and gen.c, runs the settings menus
// on them, and redraws the frame only when what it shows has changed (keys, menus, SCPI, the FPGA's state).
#ifndef SCOPE_UI_H
#define SCOPE_UI_H

#include <stdbool.h>
#include <stdint.h>

void scope_ui_init(const char *version);  // after lcd_init and scope_init: palette, frame, first draw
void scope_ui_key(int key, uint32_t now);
bool scope_ui_poll(uint32_t now);  // every main-loop pass; true when it sent a frame
uint32_t scope_ui_flush_us(void);  // the last frame's lcd_flush time
void scope_ui_redraw(void);          // full redraw on the next poll (after an overlay)
uint32_t scope_ui_state(void);     // menu depth | editing << 7 | selected item id << 16; 0 when closed

#endif
