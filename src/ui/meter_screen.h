// Image 2's multimeter screen, drawn from a view the application fills: status bar, function row (the red band
// in current mode), big reading, bar graph, min/max/avg line, trend graph, one-line soft keys. Hardware-free.
#ifndef UI_METER_SCREEN_H
#define UI_METER_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "widgets.h"

enum { UI_LINK_STARTING, UI_LINK_OK, UI_LINK_STALLED, UI_LINK_DOWN };  // meter.c's enum meter_link order

// Plain data; pointers only to static strings, so two views compare with memcmp (clear it before filling)
typedef struct {
    char func[8];          // status-bar tag: "DC V", "AC mA", "OHM"...
    const char *title;     // function row: "DC voltage"
    bool current;          // a current path is selected: red band, reading in red
    bool armed;            // HOR pressed once: the next HOR selects current
    bool have_frame;       // range and autorange below are known
    bool autorange;
    char range[12];        // "20V", "2k" UI_OHM; "" in diode and continuity
    bool hold, rel, usb;
    uint8_t link;          // UI_LINK_*
    int battery;           // percent, < 0 unknown
    bool have;             // a reading is shown
    bool ol;
    char reading[14];      // "-2.948", "OL"
    char unit[10];         // "mV", "k" UI_OHM
    char rel_ref[16];      // reference while REL is on, e.g. "1.234 V"
    const char *note;      // "SWITCHING", "FAILED", "MISMATCH"; NULL for none
    uint8_t note_colour;
    int16_t bar;           // permille of the range, < 0: no bar (no range known)
    char min[16], max[16], avg[16];
    uint32_t n, frames, bad;  // bad frames are shown only when non-zero
    ui_trend_t trend;      // recent readings (trend.n == 0: none yet)
    uint32_t trend_seq;    // changes with the trend's contents, so memcmp sees them
    bool debug;            // show the frame count and the raw frame
    char frame_hex[28];    // the latest frame's 9 bytes
    const char *key_title[4];
    const char *key_value[4];
    int8_t key_sel;        // soft key of the function shown, -1 none
} ui_meter_view_t;

void ui_meter_draw(const ui_meter_view_t *v);

// Meter text in the UI fonts: "OHM" and the UTF-8 ohm sign become UI_OHM, a 'u' prefix UI_MICRO
void ui_meter_text(char *out, int cap, const char *in);
// |VALUE| (base units) against a range label's full scale ("20V", "2kΩ", "200mA", "2uF"), 0-1000; -1 unknown
int ui_meter_permille(double value, const char *range_label);

#endif
