// The meter's thermocouple mode (°C): U15's DC mV frames (200 mV range, 0.01 mV a count) turned into a temperature
// from the NIST reference functions (tc.h) and a cold-junction temperature, with a normal view (0.1 degC, the mean of
// the last two conversions once a second) and a high-resolution one (0.01 degC from a smoothed reading, for watching
// changes). U15 converts about twice a second and repeats each result in its 30 frames a second. Hardware-free:
// host-tested (tests/test_tcmeter.c); meter.c feeds it frames, main.c the MCU sensor's counts.
#ifndef TCMETER_H
#define TCMETER_H

#include <stdbool.h>
#include <stdint.h>

#include "meterfmt.h"
#include "tc.h"

enum tc_cj_source { TC_CJ_MCU, TC_CJ_FIXED };
enum tc_status {
    TC_OK,
    TC_OL,     // U15 reports OL: over range (an open thermocouple is NOT this: it reads about 0.1 mV)
    TC_CURVE,  // the voltage is outside the type's range
    TC_RANGE,  // the frame is not on the 200 mV range (0.01 mV a count)
    TC_NO_CJ,  // the MCU sensor gives no believable reading yet
};

// Kept with the settings (8 bytes, zero = defaults: K, MCU cold junction, fixed value 25.0, no offset, normal view)
struct tcmeter_cfg {
    int16_t mcu_offset_c100;  // added to the MCU sensor's temperature, hundredths of a degree (+-50.00)
    int16_t cj_fixed_d10;     // the fixed cold junction in tenths of a degree above 25.0 (-50..+100 degC)
    uint8_t type;             // enum tc_type
    uint8_t cj_source;        // enum tc_cj_source
    uint8_t hires;            // 0 normal, 1 high resolution
    uint8_t unit;             // 0 degC, 1 degF (readings, statistics, :DMM:MEAS? and the fixed junction)
};
_Static_assert(sizeof(struct tcmeter_cfg) == 8, "struct tcmeter_cfg is part of the settings record");

#define TCMETER_OFFSET_MAX_C 50.0
#define TCMETER_CJ_MIN_C (-50.0)
#define TCMETER_CJ_MAX_C 100.0
#define TCMETER_TAU_MS 3000U   // high resolution: first-order filter over the voltage, time constant
#define TCMETER_NORMAL_MS 1000U  // normal view: a new value (and statistics point) this often
#define TCMETER_SAME_MS 1100U  // an unchanged reading this long counts as two equal conversions
#define TCMETER_CJ_TAU_MS 10000U  // the MCU sensor's temperature is smoothed with this time constant, in both views
#define TCMETER_JUMP_MV 0.25   // a step this big (about 6 degC) restarts the filter at the new value
#define TCMETER_FIXED_BASE_C 25.0

const struct tcmeter_cfg *tcmeter_cfg(void);
void tcmeter_set_cfg(const struct tcmeter_cfg *c);  // from the settings; call tcmeter_cfg_valid first
bool tcmeter_cfg_valid(const struct tcmeter_cfg *c);
bool tcmeter_set_type(int type);                 // false: not a type; ends the statistics
bool tcmeter_set_cj_source(int source);
bool tcmeter_set_cj_fixed(double c);             // false outside -50..100 degC (rounded to 0.1)
bool tcmeter_set_hires(bool on);
bool tcmeter_set_unit(int fahrenheit);           // 0 degC, 1 degF; ends the statistics
// A temperature in the unit chosen (degF = degC x 1.8 + 32, a difference x 1.8) and back
double tcmeter_to_unit(double c);
double tcmeter_from_unit(double v);
double tcmeter_delta_to_unit(double dc);
bool tcmeter_set_mcu_offset(double c);           // false beyond +-50 degC (rounded to 0.01)
double tcmeter_cj_fixed(void);
double tcmeter_mcu_offset(void);

// The MCU sensor: averaged ADC counts from battery_temp_counts() (or < 0 for none), given every main-loop pass;
// a new average is smoothed over TCMETER_CJ_TAU_MS
void tcmeter_set_mcu(double counts, uint32_t now_ms);
double tcmeter_mcu_counts(void);        // the last counts given, < 0 none
bool tcmeter_mcu_c(double *c);          // the smoothed sensor's temperature with the offset; false if not believable
// The cold junction the next reading uses (high resolution: the value latched at its start); false: none
bool tcmeter_cj_c(double *c);

// Frames: DC mV frames of U15 in, the temperature out (func METER_TEMP, unit "C" or "F", decimals 1 or 2) for the session.
// False for a frame of another function. NOW_MS times the filter.
bool tcmeter_convert(const struct meter_decoded *d, uint32_t now_ms, struct meter_decoded *out);
enum tc_status tcmeter_status(void);
const char *tcmeter_status_text(enum tc_status s);  // "OPEN", "RANGE", ...; "" when fine
void tcmeter_restart(void);       // a function change or a new view: the filter and the latched junction start over
bool tcmeter_take_changed(void);  // true once after a setting changed: the statistics and relative no longer apply

#endif
