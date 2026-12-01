// Key beep: reg AB = 1 sounds the beeper, 0 stops it (stock's 50 ms per key; measured 2026-12-01). Off by default.
#ifndef BEEP_H
#define BEEP_H

#include <stdbool.h>
#include <stdint.h>

#define BEEP_KEY_MS 50U

void beep_set(bool on);  // the System > Key beep setting; off stops a beep in progress
bool beep_enabled(void);
void beep_stop(void);  // before a key action that holds the main loop (beep_poll ends a beep only there)
void beep_key(uint32_t now);   // a physical key went down: a beep if enabled
void beep_poll(uint32_t now);  // every main-loop pass: ends the beep

#endif
