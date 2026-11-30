// Battery voltage on PC5 (ADC0 channel 15, inserted rank 0, set up by Owon's bootloader as stock uses it).
#ifndef BATTERY_H
#define BATTERY_H

#include <stdint.h>

void battery_init(void);
void battery_poll(uint32_t now_ms);  // call from the main loop; one conversion per call at most
int battery_mv(void);                // averaged cell voltage, -1 before the first average
int battery_raw(void);               // averaged ADC counts, -1 before the first average
int battery_percent(void);           // 0-100 from a Li-ion curve, -1 unknown

// Pure helpers, host-tested
int battery_counts_to_mv(int counts);
int battery_mv_to_percent(int mv);

#endif
