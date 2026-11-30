// Backlight level, dim and auto-off after inactivity, and the low-battery watch (README "Power and battery").
// Activity: any key, and any command line over USB (SCPI) or USART0.
#ifndef POWERMGR_H
#define POWERMGR_H

#include <stdbool.h>
#include <stdint.h>

// Unverified thresholds, on our reading of the cell (battery.c), which runs ~0.1 V high while charging and is
// unchecked below 3.9 V. Stock warns near 3.85 V and the board cuts out near 3.65 V at the cell terminals
// (Tools-Bench hds25s/results/scope_battery.md).
#define PM_BATT_WARN_MV 3800    // red icon and a one-time toast below this
#define PM_BATT_CLEAR_MV 3850   // the icon turns back above this
#define PM_BATT_REARM_MV 3900   // the toast comes again only after the reading has been above this
#define PM_BATT_CRIT_MV 3680    // below this for PM_BATT_CRIT_MS: "Battery low" and a clean power-off
#define PM_BATT_CRIT_MS 10000U

#define PM_DIM_CHOICES 4  // "Dim after" (menu_scope.c): Never, 30 s, 1 min, 5 min
#define PM_OFF_CHOICES 4  // "Auto off": Never, 10 min, 30 min, 1 h

enum pm_event { PM_NONE, PM_BATTERY_WARN, PM_AUTO_OFF, PM_BATTERY_OFF };

void powermgr_init(uint32_t now);
void powermgr_activity(uint32_t now);  // also wakes a dimmed screen
bool powermgr_key(uint32_t now);       // a key press: true when it only woke the dimmed screen (drop the key)
void powermgr_set_brightness(int level);  // 1-10, stock's backlight formula; applied unless dimmed
int powermgr_brightness(void);
void powermgr_set_dim(int choice);
int powermgr_dim(void);
void powermgr_set_autooff(int choice);
int powermgr_autooff(void);
bool powermgr_battery_low(void);  // below the warning threshold: the screens show the battery red
// Every main-loop pass. KEEP_ON (USB configured, generator output on) holds auto-off back; dim still applies.
enum pm_event powermgr_poll(uint32_t now, int battery_mv, bool keep_on);

#endif
