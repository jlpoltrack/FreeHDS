// U15 frame decoding, the meter's number formats and its hold/relative/statistics session. Pure C, no
// hardware: host-tested (tests/test_meter.c). Evidence: Tools-Bench hds25s/docs/protocol.md, stock routines cited.
#ifndef METERFMT_H
#define METERFMT_H

#include <stdbool.h>
#include <stdint.h>

#define METER_FRAME_LEN 9  // bytes 1-9 of a frame, between "66 20" and CR LF

enum meter_func {
    METER_DCV, METER_ACV, METER_DCMV, METER_ACMV, METER_OHM, METER_CONT, METER_DIODE, METER_CAP,
    METER_DCA, METER_ACA, METER_DCMA, METER_ACMA,  // current: never without allow_current
    METER_FREQ,                                    // AC V read as frequency (U15 command 05, meter.h)
    METER_TEMP,  // thermocouple: U15 in DC mV, frames turned into degC by tcmeter.c (frames never decode to it)
    METER_FUNC_COUNT,                              // also "not known"
};

enum meter_base { BASE_V, BASE_A, BASE_OHM, BASE_F, BASE_HZ, BASE_C };

struct meter_decoded {
    uint8_t fn, range;        // byte 1 high and low nibble
    uint16_t count;           // bytes 2-3, big-endian; 0xFFFF = OL
    uint8_t decimals;         // digits after the point: count / 10^decimals (byte 4 bits 3-5, else 1)
    bool ol, negative, ac, autorange;
    bool freq;                // byte 5 bit 2 in volts: U15 shows the frequency, count and prefix bits as for ohms
    bool chip_flag;           // byte 7 bit 6: U15's own relative mode is on (stock's flag 2000194C+0x29, set from
                              // this bit, cleared by command 02): the shown value is a delta, so not a reading
    bool valid;               // function and unit known, and chip_flag clear: usable as a reading
    enum meter_func func;     // what the frame says U15 measures, METER_FUNC_COUNT if unknown
    const char *unit;         // screen unit in the LCD font: "V", "mV", "OHM", "kOHM", "nF", ... or "?"
    double scale;             // unit -> base unit (1e3 for kOHM)
    double value;             // base units (V, A, ohm, F); 0 when OL
    const char *range_label;  // stock's :DMM:RANGE? text (UTF-8 ohm sign), " " in diode and continuity
    char text[12];            // the number as U15 sends it, e.g. "-2.948", or "OL"
};

void meterfmt_decode(const uint8_t raw[METER_FRAME_LEN], struct meter_decoded *d);
uint8_t meterfmt_frame_sub(const uint8_t *raw);  // 0 DC/Ω, 1 AC/continuity, 2 diode; frequency frames count as AC
bool meterfmt_frame_is_freq(const uint8_t *raw);  // function 3 (volts) with byte 5 bit 2
enum meter_func meterfmt_frame_func(const uint8_t *raw);
uint8_t meterfmt_func_fn(enum meter_func f);     // byte 1 high nibble U15 sends in f
uint8_t meterfmt_func_sub(enum meter_func f);
const char *meterfmt_func_name(enum meter_func f);
enum meter_base meterfmt_func_base(enum meter_func f);
bool meterfmt_is_current(enum meter_func f);
bool meterfmt_is_volts(enum meter_func f);  // V and mV, DC or AC
bool meterfmt_is_ac(enum meter_func f);

// Range labels: the function's table as stock's :DMM:RANGE? has it (index = range nibble), NULL past the end
const char *meterfmt_range_label(enum meter_func f, uint8_t range);
// Looks a :DMM:RANGE label up in f's group ("20V", "2kΩ" or "2kOHM", any case): its range nibble, or -1
int meterfmt_range_find(enum meter_func f, const char *label);
void meterfmt_lcd_label(const char *label, char *out, int cap);  // UTF-8 ohm sign -> "OHM"

// Number text without printf: fixed decimals ("-2.948"), and 4 significant digits with an SI prefix
void meterfmt_fixed(char *out, int cap, double v, int decimals);
void meterfmt_eng(char *out, int cap, double v, enum meter_base base);  // "1.234 kOHM", "-20.00 mV"

// What the screen and :DMM:MEAS? show: the latest valid reading, frozen by hold, offset by relative
struct meter_session {
    enum meter_func func;      // the session follows the frames' function; a change starts a new one
    bool have, ol, hold, rel;  // have: a reading shown
    double shown;              // base units, relative applied; 0 when OL
    double raw_value;          // the reading before relative
    double rel_ref;
    struct meter_decoded last;  // the frame shown
    char text[14];             // the number shown, in last.unit
    uint32_t n;                // readings in the statistics (OL left out)
    double min, max, sum;
};

void meterfmt_session_reset(struct meter_session *s, enum meter_func f);
void meterfmt_session_feed(struct meter_session *s, const struct meter_decoded *d);
void meterfmt_session_hold(struct meter_session *s, bool on);
bool meterfmt_session_rel(struct meter_session *s, bool on);  // on needs a reading that isn't OL
void meterfmt_session_clear_stats(struct meter_session *s);
double meterfmt_session_avg(const struct meter_session *s);   // NaN without readings
// :DMM:MEAS? value: OL is 0 in Ω, continuity, diode and capacitance (stock), 9.9e37 in volts and current
double meterfmt_session_meas(const struct meter_session *s);

// Recent readings for the screen's trend graph: a ring of base-unit values, NaN for a gap, +inf for OL
#define METER_TREND_N 240  // 60 s at one point per 250 ms
struct meter_trend {
    float v[METER_TREND_N];
    uint16_t first, n;  // oldest point's index, points held
    uint32_t seq;       // changes with every push and reset
};

void meterfmt_trend_reset(struct meter_trend *t);
void meterfmt_trend_push(struct meter_trend *t, float v);

#endif
