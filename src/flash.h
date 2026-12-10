// Internal flash writes (FMC, GD32F30x User Manual 2.3), limited per image at build time (flash_policy.c): the
// loader may write the main image's pages and the commit page, the main image the one loader slot it has armed;
// anything else is refused.
#ifndef FLASH_H
#define FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool flash_erase_page(uint32_t addr);                            // one 2 KB page (45 ms typ, 800 ms max)
bool flash_program(uint32_t addr, const void *data, size_t n);  // half-words onto erased flash, then compared

void flash_arm_slot(int slot);  // main image only: allow writes to loader slot 0 (A) or 1 (B); -1 withdraws it
#ifdef MIGRATE_FROM_V2
void flash_arm_stage0(bool on);  // M3 only (stage0_update.c's window): allow writes to the stage 0 page
#endif

#endif
