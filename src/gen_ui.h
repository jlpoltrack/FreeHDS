// Generator screen: fills the UI toolkit's generator view (src/ui/gen_screen.c) from gen.c, edits its settings
// from the keys, and redraws only on change. The output is left as it is on entering and leaving.
#ifndef GEN_UI_H
#define GEN_UI_H

#include <stdbool.h>
#include <stdint.h>

void gen_ui_enter(void);  // palette, frame and a full redraw
void gen_ui_redraw(void);  // a full redraw on the next pass, as the other screens' (keeps an edit in progress)
void gen_ui_key(int key, uint32_t now);
void gen_ui_repeat(int key, uint32_t now);  // a held arrow repeating: Up/Down and the number editor only
bool gen_ui_poll(uint32_t now);  // every main-loop pass on this screen; true when it sent a frame
void gen_ui_toast(const char *text, uint32_t now);

#endif
