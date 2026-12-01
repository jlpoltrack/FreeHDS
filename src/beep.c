#include "beep.h"

#include "fpga.h"

#define REG_BEEP 0xABU

static bool enabled, sounding;
static uint32_t off_at;

void beep_set(bool on) {
    enabled = on;
    if (!on && sounding) {
        fpga_write(REG_BEEP, 0);
        sounding = false;
    }
}

bool beep_enabled(void) { return enabled; }

void beep_stop(void) {
    if (!sounding) return;
    fpga_write(REG_BEEP, 0);
    sounding = false;
}

void beep_key(uint32_t now) {
    if (!enabled) return;
    fpga_write(REG_BEEP, 1);
    sounding = true;
    off_at = now + BEEP_KEY_MS;
}

void beep_poll(uint32_t now) {
    if (sounding && (int32_t)(now - off_at) >= 0) {
        fpga_write(REG_BEEP, 0);
        sounding = false;
    }
}
