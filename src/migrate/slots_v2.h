// What a stage 0 of layout V2 does (48 KB slots A' 0x08064800 and B' 0x08070800), from the same slots.c compiled with
// V2's slot size (slots_v2.c): M3 reports the V2 slots, and the host tests' boot simulation judges a V2 unit by it.
// Flash is read through MEM as for slots.h (from STAGE0_BASE, which every layout shares).
#ifndef SLOTS_V2_H
#define SLOTS_V2_H

#include "slots.h"

void v2_slots_scan(const uint8_t *mem, struct slots *out);
enum boot_target v2_slots_boot_target(const uint8_t *mem, bool rollback, void (*feed)(void));
bool v2_slots_app_ok(const uint8_t *mem, void (*feed)(void));
void v2_slots_make_header(struct slot_header *h, uint32_t version, uint32_t length, uint32_t crc);

#endif
