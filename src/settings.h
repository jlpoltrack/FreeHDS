// Settings that survive power-off (docs/user-guide.md "Settings kept over power-off"): collected from the
// modules, kept in the record log of settings_log.c on the two pages at SETTINGS_BASE, and applied at boot.
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#include "modes.h"

// After the modules' own init (scope_init, gen_init, usb_start): their state then is the defaults. Loads the
// stored record, applies it if valid, and returns the screen to boot into (BOOT default without a record).
enum app_mode settings_init(enum app_mode boot);
// Every main-loop pass: notices changes, and writes once nothing has changed for SETTINGS_SAVE_MS and QUIET
// (no key held, no USB reply going out, no power box) allows the flash stall.
void settings_poll(uint32_t now, bool quiet);
void settings_flush(void);     // before power-off: writes a pending change now
void settings_defaults(void);  // System > Restore defaults: applies the boot defaults and stores them at once

#define SETTINGS_SAVE_MS 3000U

#endif
