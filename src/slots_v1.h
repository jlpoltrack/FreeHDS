// The judgement of the V1 stage 0 (docs/plan-layout.md 3.2), from the same slots.c compiled with the frozen V1 layout:
// the migration image uses it to see that the old layout still boots, and the host tests' boot simulation to run an
// unmigrated flash image. Flash is read through MEM as for slots.h (from STAGE0_BASE, which V1 and V2 share).
#ifndef SLOTS_V1_H
#define SLOTS_V1_H

#include "slots.h"

void v1_slots_scan(const uint8_t *mem, struct slots *out);
enum boot_target v1_slots_boot_target(const uint8_t *mem, bool rollback, void (*feed)(void));
bool v1_slots_app_ok(const uint8_t *mem, void (*feed)(void));

#endif
