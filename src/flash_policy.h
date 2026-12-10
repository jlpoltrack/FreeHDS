// Which flash ranges each image may write (docs/loader-and-updates.md). Hardware-free so tests can walk every
// boundary; flash.c applies it, and nothing else decides. Never allowed: Owon's bootloader, the per-unit pages, and stage 0
// but in M3's one window.
#ifndef FLASH_POLICY_H
#define FLASH_POLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The loader: the main image's pages and the commit page; never a loader slot, so it can't rewrite itself
bool flash_policy_loader(uint32_t addr, size_t n);
// The main image: the one loader slot named by SLOT (0 A, 1 B; -1 none: nothing)
bool flash_policy_app(uint32_t addr, size_t n, int slot);
// M3 only, and only inside stage0_update.c's window (flash.c arms it): the stage 0 page (docs/plan-layout-v3.md)
bool flash_policy_stage0(uint32_t addr, size_t n);

#endif
