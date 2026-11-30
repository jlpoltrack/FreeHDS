// The migration image's own work (docs/plan-layout.md 3, docs/install-recovery.md section 7): it gates the loader
// slot writes (V2 slots A' and B') on the settings being safe in the data flash, reports where the migration stands,
// jumps into A' for a rehearsal and, only on :SYSTem:MIGRate:STAGE0 with the blob's CRC, rewrites stage 0
// (stage0_update.c). Linked only with MIGRATE_FROM_V1; the main image has none of it.
#ifndef MIGRATE_H
#define MIGRATE_H

#include <stdbool.h>
#include <stdint.h>

// LEAVE(base, mailbox): the main image's way into a loader (outputs off, then handoff_jump)
void migrate_register(void (*leave)(uint32_t base, uint32_t mailbox));  // :SYSTem:MIGRate*, :DEBug:BENCH?
// Every main-loop pass in place of loader_mgr_poll: it calls that once the settings are safe
void migrate_poll(uint32_t now, bool quiet, int battery_mv, bool usb_power);

void migrate_reset(void);  // forgets this boot's state (tests: a new boot)

// bench.c: the cycle counter (DWT) and the system clock in MHz; a host test provides its own
uint32_t migrate_cycles(void);
uint32_t migrate_cycles_per_us(void);
void bench_register(void);  // :DEBug:BENCH?

#endif
