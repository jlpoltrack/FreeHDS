// Image 3's oscilloscope screen, drawn from a view the application fills: status bar, channel and trigger
// markers, measurement panel, footer readouts, soft keys or an open menu, toast, message box. Hardware-free.
#ifndef UI_SCOPE_SCREEN_H
#define UI_SCOPE_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "menu.h"
#include "widgets.h"

#define UI_SCOPE_MEAS 8           // measurement rows at most
#define UI_SCOPE_KEYS_H 15        // one-line soft keys, over the grid's lowest rows
#define UI_SCOPE_KEYS_Y (UI_FOOT_Y - UI_SCOPE_KEYS_H)
#define UI_SCOPE_CY (UI_GRID_Y + UI_GRID_H / 2)  // screen row of 0 V at position 0: 1 px per count
#define UI_SCOPE_CX (UI_GRID_X + UI_GRID_W / 2)  // trigger point with no horizontal offset

typedef struct {
    bool on;
    char vdiv[8];          // "1V", "500mV"
    const char *coupling;  // "DC"
    const char *probe;     // "1X"; NULL to leave out
    int16_t pos;           // counts above the centre, 25 per division
} ui_scope_ch_t;

// Plain data, no pointers into itself, so two views compare with memcmp (clear it before filling)
typedef struct {
    bool running;
    const char *state;  // "AUTO", "TRIG", "WAIT", "STOP"
    char timebase[10];
    char rate[12];
    uint8_t trig_ch;  // 1 or 2
    bool trig_rising;
    char trig_level[12];
    int16_t trig_y;  // trigger level, counts above the centre (source's level plus its position)
    int16_t trig_x;  // trigger point, pixels right of the grid's centre
    int battery;     // percent, < 0 unknown
    bool usb, gen;
    ui_scope_ch_t ch[2];
    const char *sweep;  // footer: "Auto", "Normal", "Single"
    bool emu, cal_fb;   // footer tags: timebase values from the emulator only; calibration fallback
    bool readouts;      // measurement panel shown
    uint8_t meas_ch;
    uint8_t nmeas;
    const char *meas_name[UI_SCOPE_MEAS];
    char meas_value[UI_SCOPE_MEAS][14];
    const char *key_title[4];  // soft keys F1-F4 while no menu is open
    char key_value[4][12];
    uint8_t key_colour[4];
    int32_t gen_hz, gen_mvpp, gen_offset_mv;  // not drawn here: an open generator menu shows them
    char toast[32];
    const char *msg_title, *msg_text;  // message box over everything when MSG_TITLE is set
} ui_scope_view_t;

// The whole frame from V; MENU (may be NULL) drawn over the grid, with its card keys over the footer
void ui_scope_draw(const ui_scope_view_t *v, const ui_menu_t *menu);

#endif
