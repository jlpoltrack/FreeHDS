// What a unit does at power-on, from the internal flash image (STAGE0_BASE up to FLASH_END as the CPU reads it): Owon's
// bootloader checks the first word of the stage 0 page and jumps; stage 0 (the old build or the new one, judged by the
// real slots.c under the V1 or the V2 layout) picks a loader slot or the main image. Anything else that passes Owon's
// check is junk that runs (a hang until the watchdog, again and again), as are pages that fail it (the bootloader idles
// and the board switches off): both need SWD. docs/plan-layout.md 3.2 and 4.3.
#ifndef BOOT_SIM_H
#define BOOT_SIM_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "layout.h"
#include "slots.h"
#include "slots_v1.h"

enum outcome {
    OUT_DEAD_OWON,  // the bootloader refuses the page: it idles, the board switches off when the key is released
    OUT_DEAD_HANG,  // the page passes the bootloader's check but is not a stage 0 we know: junk runs
    OUT_V1_LOADER_A, OUT_V1_LOADER_B, OUT_V1_APP, OUT_V1_HALT,  // the old stage 0 starts the V1 world
    OUT_V2_LOADER_A, OUT_V2_LOADER_B, OUT_V2_APP, OUT_V2_HALT,  // the new one starts the V2 world
};

static inline bool outcome_dead(enum outcome o) { return o == OUT_DEAD_OWON || o == OUT_DEAD_HANG; }
static inline bool outcome_v2(enum outcome o) { return o >= OUT_V2_LOADER_A; }

static inline const char *outcome_name(enum outcome o) {
    static const char *const n[] = {"dead (bootloader refuses)", "dead (junk runs)", "V1 loader A", "V1 loader B",
                                    "V1 main image", "V1 halt",  "V2 loader A'", "V2 loader B'", "V2 main image",
                                    "V2 halt"};
    return n[o];
}

// Owon's own check of the first word of the page (docs/hardware/README.md): masked equal to 0x20000000
static inline bool owon_accepts(uint32_t word) { return (word & 0x2FFE0000U) == 0x20000000U; }

// MEM: flash from STAGE0_BASE; OLD and NEW: the two stage 0 pages the unit may legitimately hold
static inline enum outcome boot_sim(const uint8_t *mem, const uint8_t *old_page, const uint8_t *new_page) {
    uint32_t w = mem[0] | (uint32_t)mem[1] << 8 | (uint32_t)mem[2] << 16 | (uint32_t)mem[3] << 24;
    if (!owon_accepts(w)) return OUT_DEAD_OWON;
    if (memcmp(mem, old_page, STAGE0_SIZE) == 0) {
        switch (v1_slots_boot_target(mem, false, NULL)) {
        case BOOT_SLOT_A: return OUT_V1_LOADER_A;
        case BOOT_SLOT_B: return OUT_V1_LOADER_B;
        case BOOT_APP: return OUT_V1_APP;
        default: return OUT_V1_HALT;
        }
    }
    if (memcmp(mem, new_page, STAGE0_SIZE) == 0) {
        switch (slots_boot_target(mem, false, NULL)) {
        case BOOT_SLOT_A: return OUT_V2_LOADER_A;
        case BOOT_SLOT_B: return OUT_V2_LOADER_B;
        case BOOT_APP: return OUT_V2_APP;
        default: return OUT_V2_HALT;
        }
    }
    return OUT_DEAD_HANG;
}

#endif
