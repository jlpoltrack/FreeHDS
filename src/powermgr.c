#include "powermgr.h"

#include "lcd.h"
#include "log.h"
#include "scpi.h"

#define DIM_DUTY 60U  // stock's backlight formula at level 0; how dim it looks is unchecked

static const uint32_t dim_ms[PM_DIM_CHOICES] = {0, 30000U, 60000U, 300000U};
static const uint32_t off_ms[PM_OFF_CHOICES] = {0, 600000U, 1800000U, 3600000U};

static int level = 5;  // lcd_init's duty 300 is about 5
static int dim_i, off_i;
static bool dimmed, low, warned, crit;
static uint32_t active_at, idle_since, crit_since, lines_seen;

// Stock's 08031F24 with b = 10 x the level: b * (b / 10) + 60, at most 1000
static uint16_t duty(int l) {
    uint32_t b = (uint32_t)l * 10U, d = b * (b / 10U) + 60U;
    return (uint16_t)(d > 1000U ? 1000U : d);
}

void powermgr_init(uint32_t now) {
    active_at = idle_since = now;
    lines_seen = scpi_lines() + log_rx_lines();
}

void powermgr_activity(uint32_t now) {
    active_at = idle_since = now;
    if (dimmed) {
        dimmed = false;
        lcd_backlight(duty(level));
    }
}

bool powermgr_key(uint32_t now) {
    bool was = dimmed;
    powermgr_activity(now);
    return was;
}

void powermgr_set_brightness(int l) {
    if (l < 1 || l > 10) return;
    level = l;
    if (!dimmed) lcd_backlight(duty(level));
}

int powermgr_brightness(void) { return level; }

void powermgr_set_dim(int c) {
    if (c >= 0 && c < PM_DIM_CHOICES) dim_i = c;
}

int powermgr_dim(void) { return dim_i; }

void powermgr_set_autooff(int c) {
    if (c >= 0 && c < PM_OFF_CHOICES) off_i = c;
}

int powermgr_autooff(void) { return off_i; }
bool powermgr_battery_low(void) { return low; }

static enum pm_event battery(uint32_t now, int mv) {
    if (mv < 0) return PM_NONE;  // no reading yet
    if (mv < PM_BATT_WARN_MV) low = true;
    else if (mv >= PM_BATT_CLEAR_MV) low = false;
    if (mv >= PM_BATT_REARM_MV) warned = false;
    if (mv >= PM_BATT_CRIT_MV) {
        crit = false;
    } else if (!crit) {
        crit = true;
        crit_since = now;
        log_printf("battery: %d mV, below %d mV: off in %u s unless it recovers", mv, PM_BATT_CRIT_MV,
                   PM_BATT_CRIT_MS / 1000U);
    } else if (now - crit_since >= PM_BATT_CRIT_MS) {
        return PM_BATTERY_OFF;
    }
    if (low && !warned) {
        warned = true;
        log_printf("battery: %d mV, low", mv);
        return PM_BATTERY_WARN;
    }
    return PM_NONE;
}

enum pm_event powermgr_poll(uint32_t now, int mv, bool keep_on) {
    uint32_t lines = scpi_lines() + log_rx_lines();
    if (lines != lines_seen) {
        lines_seen = lines;
        powermgr_activity(now);
    }
    enum pm_event e = battery(now, mv);
    if (e != PM_NONE) return e;
    if (dim_i && !dimmed && now - active_at >= dim_ms[dim_i]) {
        dimmed = true;
        lcd_backlight(DIM_DUTY);
        log_printf("dimmed after %lu s", (unsigned long)(dim_ms[dim_i] / 1000U));
    }
    if (keep_on) idle_since = now;  // the full time again once USB or the generator is off
    if (off_i && now - idle_since >= off_ms[off_i]) return PM_AUTO_OFF;
    return PM_NONE;
}
