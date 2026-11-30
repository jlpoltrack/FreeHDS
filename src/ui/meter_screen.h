// Image 2's multimeter screen, drawn from a view the application fills: status bar, function row (the red band
// in current mode), big reading, bar graph, min/max/avg line, trend graph, one-line soft keys. Hardware-free.
#ifndef UI_METER_SCREEN_H
#define UI_METER_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "widgets.h"

enum { UI_LINK_STARTING, UI_LINK_OK, UI_LINK_STALLED, UI_LINK_DOWN };  // meter.c's enum meter_link order

// Plain data; pointers only to static strings, so views compare by their bytes (gfx_view_hash; clear it before filling)
typedef struct {
    char func[8];          // status-bar tag: "DC V", "AC mA", "OHM"...
    const char *title;     // function row: "DC volts"
    const char *group[3];  // the soft key's functions in its cycle order ("Resistance", "Continuity", "Diode"),
    int8_t group_n, group_sel;  // shown in the function row instead of the title when group_n > 1
    bool big;              // no trend graph, the reading larger
    bool current;          // a current path is selected: red band, reading in red
    const char *jack;      // in current: the jack to use ("A jack"), under the title in the band; NULL for none
    bool armed;            // HOR pressed once: the next HOR selects current
    bool have_frame;       // range and autorange below are known
    bool autorange;
    char range[12];        // "20V", "2k" UI_OHM; "" in diode and continuity
    bool hold, rel, usb;
    bool autohold, held;   // auto hold is on (waiting for a steady reading); and a reading is held
    uint8_t link;          // UI_LINK_*
    int battery;           // percent, < 0 unknown
    bool battery_low;      // below the warning threshold: the icon in red
    bool battery_charging; // PB0 low: a bolt on the icon
    bool have;             // a reading is shown
    bool ol;
    char reading[14];      // "-2.948", "OL"
    char unit[10];         // "mV", "k" UI_OHM
    char rel_ref[16];      // reference while REL is on, e.g. "1.234 V"
    bool temp;             // thermocouple mode: its key hints, and `info` in the bar's place
    char info[40];         // thermocouple type, cold junction and view, small text under the reading
    const char *note;      // a note under the reading: "SETTLING", "FAILED", "MISMATCH" (only with -DMETER_NOTES) or a thermocouple status; NULL for none
    uint8_t note_colour;
    int16_t bar;           // permille of the range, < 0: no bar (no range known)
    char min[16], max[16], avg[16];
    uint32_t n, frames, bad;  // frame counts: shown in the debug line only
    ui_trend_t trend;      // recent readings (trend.n == 0: none yet)
    uint32_t trend_seq;    // changes with the trend's contents, so the view hash sees them
    bool debug;            // show the frame count and the raw frame
    char frame_hex[28];    // the latest frame's 9 bytes
    const char *key_title[4];
    const char *key_value[4];
    int8_t key_sel;        // soft key of the function shown, -1 none
    char toast[32];        // "" for none
} ui_meter_view_t;

void ui_meter_draw(const ui_meter_view_t *v);

// Meter text in the UI fonts: "OHM" and the UTF-8 ohm sign become UI_OHM, a 'u' prefix UI_MICRO
void ui_meter_text(char *out, int cap, const char *in);
// |VALUE| (base units) against a range label's full scale ("20V", "2kΩ", "200mA", "2uF"), 0-1000; -1 unknown
int ui_meter_permille(float value, const char *range_label);

#endif
