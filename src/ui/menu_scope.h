// The scope's settings menu as static tables. Ids name the settings; the application maps them to hardware.
#ifndef UI_MENU_SCOPE_H
#define UI_MENU_SCOPE_H

#include "menu.h"

#define UI_CH_STRIDE 0x10  // CH2's id = CH1's + stride

enum {
    UI_CH1_ON = 0x10, UI_CH1_VDIV, UI_CH1_COUPLING, UI_CH1_PROBE, UI_CH1_POS, UI_CH1_INVERT, UI_CH1_BWLIMIT,
    UI_CH2_ON = 0x20, UI_CH2_VDIV, UI_CH2_COUPLING, UI_CH2_PROBE, UI_CH2_POS, UI_CH2_INVERT, UI_CH2_BWLIMIT,
    UI_TB_SCALE = 0x30, UI_TB_POS, UI_TB_MODE,
    UI_TRIG_SOURCE = 0x40, UI_TRIG_EDGE, UI_TRIG_LEVEL, UI_TRIG_SWEEP, UI_TRIG_COUPLING, UI_TRIG_NOISE,
    UI_ACQ_MODE = 0x50, UI_ACQ_AVERAGES, UI_ACQ_DEPTH,
    UI_MEAS_SOURCE = 0x60, UI_MEAS_SPAN, UI_MEAS_COUNTER, UI_MEAS_FREQ, UI_MEAS_PERIOD, UI_MEAS_PKPK,
    UI_MEAS_MAX, UI_MEAS_MIN, UI_MEAS_MEAN, UI_MEAS_RMS, UI_MEAS_RISE, UI_MEAS_FALL, UI_MEAS_DUTY,
    UI_DISP_PERSIST = 0x70, UI_DISP_GRID, UI_DISP_READOUTS, UI_DISP_CURSORS,
    UI_SYS_BRIGHTNESS = 0x80, UI_SYS_DIM, UI_SYS_AUTOOFF, UI_SYS_POWERKEY, UI_SYS_BEEP, UI_SYS_DEFAULTS,
    UI_SYS_ABOUT,
    UI_GEN_OUTPUT = 0x90, UI_GEN_SHAPE, UI_GEN_FREQ, UI_GEN_AMP, UI_GEN_OFFSET,
};

// Choice lists (index = value), NULL-terminated
extern const char *const ui_vdiv_names[];      // 10mV ... 10V
extern const char *const ui_timebase_names[];  // 5ns ... 1000s, 1-2-5: row i is timebase.c's index i
extern const char *const ui_coupling_names[];  // DC, AC
extern const char *const ui_probe_names[];     // 1X, 10X, 100X
extern const char *const ui_sweep_names[];     // Auto, Normal, Single
extern const char *const ui_shape_names[];     // Sine, Square, Ramp, Pulse

// Root: channels, timebase, trigger, acquire, measure, generator, display, system; the others open directly
extern const ui_page_t ui_scope_menu;
extern const ui_page_t ui_ch1_menu, ui_ch2_menu, ui_trigger_menu, ui_measure_menu, ui_gen_menu;

#endif
