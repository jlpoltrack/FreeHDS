// Battery voltage on PC5 (ADC0 channel 15, inserted rank 0, set up by Owon's bootloader as stock uses it).
#ifndef BATTERY_H
#define BATTERY_H

#include <stdbool.h>
#include <stdint.h>

// PB0 as the charger input: stock reads it with a pull-up (08041AFC returns 1 when it is low), shows a bolt on the
// icon and forces the level to 0 while it is low. Checked on the scope 2026-11-30 (low on USB charging, high off USB);
// -DBATTERY_PB0=OFF compiles it out.
#ifndef BATTERY_PB0_ENABLE
#define BATTERY_PB0_ENABLE 1
#endif
#define BATTERY_CHARGE_OFFSET_MV 90  // the reading sits 82-97 mV above the cell while charging (2026-11-30)
#define BATTERY_CHARGE_ENTER_MS 500U  // PB0 low this long: charging
#define BATTERY_CHARGE_LEAVE_MS 50U   // PB0 high this long: not charging, at once, or the offset hides the drop

// The MCU's temperature sensor (ADC0 channel 16), sampled with the battery: counts to degC from the datasheet's
// typical V25 and slope. Plausible counts are about -44..113 degC, so a dead or miswired channel is not believed.
#define BATTERY_TEMP_V25_MV 1450.0
#define BATTERY_TEMP_SLOPE_MV 4.1  // mV per degC, falling with temperature
#define BATTERY_TEMP_VDDA_MV 3300.0
#define BATTERY_TEMP_MIN_COUNTS 1350.0
#define BATTERY_TEMP_MAX_COUNTS 2150.0

void battery_init(void);
void battery_poll(uint32_t now_ms);  // call from the main loop; one conversion per call at most
int battery_mv(void);                // averaged cell voltage, -1 before the first average
int battery_raw(void);               // averaged ADC counts, -1 before the first average
int battery_percent(void);           // 0-100 from a Li-ion curve, -1 unknown
double battery_temp_counts(void);    // the sensor's averaged counts (0.3 s of samples, 1/64 count steps), -1 before the first

bool battery_charging(void);         // PB0 low (debounced); always false unless BATTERY_PB0_ENABLE

// Pure helpers, host-tested
struct battery_charge {
    bool charging, pending;  // pending: the pin differs from `charging` since `since`
    uint32_t since;
};
// Feeds one pin sample (true = PB0 low); returns true when `charging` changed
bool battery_charge_update(struct battery_charge *c, bool pb0_low, uint32_t now_ms);
int battery_mv_uncharged(int mv, bool charging);  // the reading less the charging offset, 0 at least
int battery_counts_to_mv(int counts);
double battery_temp_counts_to_c(double counts);  // before the user offset
bool battery_temp_plausible(double counts);
int battery_mv_to_percent(int mv);

#endif
