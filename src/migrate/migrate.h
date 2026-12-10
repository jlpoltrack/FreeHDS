// M3, the image that moves a unit from layout V2 to V3 once (docs/plan-layout-v3.md, docs/install-recovery.md section 8):
// the normal main image plus this. Under a V2 stage 0 it writes no slot on its own (loader_mgr.c's stage 0 guard); on
// :SYSTem:LAYout:MIGRate <crc> it writes V3's slots A and B, then rewrites stage 0 (stage0_update.c) and jumps into the
// new loader. Under a V3 stage 0 it is a normal main image. Linked only with MIGRATE_FROM_V2.
#ifndef MIGRATE_H
#define MIGRATE_H

#include <stdbool.h>
#include <stdint.h>

// In the image's bytes: tools/oscupdate.py --migrate sends only an image carrying it, and only to a V2 loader
#define MIGRATE_MARKER "FreeHDS M3: layout V2 to V3"

// LEAVE(base, mailbox): the main image's way into a loader (outputs off, then handoff_jump)
void migrate_register(void (*leave)(uint32_t base, uint32_t mailbox));  // :SYSTem:LAYout:MIGRate*
// Every main-loop pass, after loader_mgr_poll. QUIET as there; the work waits for it and a cell of S0_MIN_MV
void migrate_poll(uint32_t now, bool quiet, int battery_mv, bool usb_power);

void migrate_reset(void);  // forgets this boot's state (tests: a new boot)

// The cycle counter and cycles per microsecond, for the window's time (migrate.c on the scope; a host test its own)
uint32_t migrate_cycles(void);
uint32_t migrate_cycles_per_us(void);

#endif
