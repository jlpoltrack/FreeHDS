// Generator screen, drawn from a view the application fills (src/gen_ui.c): status bar, a preview of the
// waveform from its settings, the settings rows (one edited in place) and one-line soft keys. Hardware-free.
#ifndef UI_GEN_SCREEN_H
#define UI_GEN_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "widgets.h"

enum { UI_GEN_SINE, UI_GEN_SQUARE, UI_GEN_RAMP, UI_GEN_PULSE };  // gen.h's enum gen_shape order
enum { UI_GEN_ROW_SHAPE, UI_GEN_ROW_FREQ, UI_GEN_ROW_AMP, UI_GEN_ROW_OFFSET, UI_GEN_ROW_DUTY, UI_GEN_ROW_SYM,
       UI_GEN_ROW_OUTPUT };
#define UI_GEN_ROWS_MAX 6

// Plain data, compared by its bytes (gfx_view_hash; clear it before filling)
typedef struct {
    bool on, usb;
    int battery;            // percent, < 0 unknown
    bool battery_low;       // below the warning threshold: the icon in red
    bool battery_charging;  // PB0 low: a bolt on the icon
    uint8_t shape;          // UI_GEN_*
    int32_t freq_hz, amp_mv, offset_mv;
    uint8_t duty, symmetry;  // percent: pulse high time, ramp rise time
    bool levels_fixed;      // amplitude and offset can't change (fallback calibration)
    uint8_t sel;            // selected row, an index into ui_gen_rows()
    bool editing;
    ui_numedit_t edit;      // the selected number while editing
    char toast[32];         // "" for none
} ui_gen_view_t;

// The rows the view shows, in order (duty only for pulse, symmetry only for ramp); returns their count
int ui_gen_rows(const ui_gen_view_t *v, uint8_t rows[UI_GEN_ROWS_MAX]);
void ui_gen_draw(const ui_gen_view_t *v);
// Waveform value at phase P (0 <= p < 1), -1 ... +1, as the preview draws it
float ui_gen_wave(uint8_t shape, float p, uint8_t duty, uint8_t symmetry);

#endif
