// A fake of the GD32's internal flash from STAGE0_BASE to FLASH_END for the migration tests: programming only clears bits,
// half-word by half-word; an erase takes two steps (half a page each); a power cut can land on any step and leaves a torn
// half-word or a half-erased page. Every write goes through the policy of the image under test (the loader slot armed by
// the slot writer, the stage 0 page armed by stage0_update.c), and a write outside it is counted as a violation.
#ifndef FAKE_MCU_FLASH_H
#define FAKE_MCU_FLASH_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "flash_policy.h"
#include "layout.h"

#define FM_BYTES (FLASH_END - STAGE0_BASE)

static uint8_t fm_mem[FM_BYTES];
static struct {
    long budget;               // steps left before the power cut; -1 unlimited
    bool cut;
    unsigned long steps;       // steps done so far (an erase is 2, a half-word 1)
    unsigned long writes;      // erase and program calls
    int armed_slot;            // -1 none
    bool armed_stage0;
    unsigned violations;       // writes the policy did not allow
    unsigned seed;
    long fail_ops[16];         // these calls (1-based; 0 ends the list) return false without writing: an FMC error
    unsigned long calls;
    uint32_t tear_mask;        // test hook: bits of a torn half-word that DID get programmed (default: random)
    bool tear_fixed;
} fm;

static inline unsigned fm_rnd(void) {
    fm.seed = fm.seed * 1103515245U + 12345U;
    return fm.seed >> 16;
}

static inline void fm_reset(void) {
    memset(&fm, 0, sizeof fm);
    fm.budget = -1;
    fm.armed_slot = -1;
    fm.seed = 1;
    memset(fm_mem, 0xFF, sizeof fm_mem);
}

// Power returns: the contents stay, everything volatile is forgotten
static inline void fm_power_cycle(void) {
    fm.cut = false;
    fm.budget = -1;
    fm.armed_slot = -1;
    fm.armed_stage0 = false;
}

static inline bool fm_step(void) {
    if (fm.cut) return false;
    if (fm.budget == 0) {
        fm.cut = true;
        return false;
    }
    if (fm.budget > 0) fm.budget--;
    fm.steps++;
    return true;
}

static inline bool fm_allowed(uint32_t addr, size_t n) {
    return flash_policy_app(addr, n, fm.armed_slot) || (fm.armed_stage0 && flash_policy_stage0(addr, n));
}

static inline bool fm_call_fails(void) {
    fm.calls++;
    for (int i = 0; i < 16 && fm.fail_ops[i]; i++) {
        if (fm.fail_ops[i] == (long)fm.calls) return true;
    }
    return false;
}

static inline bool fm_erase(uint32_t addr) {
    if (addr % FLASH_PAGE || !fm_allowed(addr, FLASH_PAGE)) {
        fm.violations++;
        return false;
    }
    if (fm.cut) return false;
    fm.writes++;
    if (fm_call_fails()) return false;
    uint8_t *p = fm_mem + (addr - STAGE0_BASE);
    for (int h = 0; h < 2; h++) {
        if (!fm_step()) {  // half a page caught in the erase: each bit that was 0 may or may not have become 1
            for (uint32_t i = 0; i < FLASH_PAGE / 2; i++) {
                uint8_t zeros = (uint8_t)~p[h * FLASH_PAGE / 2 + i];
                p[h * FLASH_PAGE / 2 + i] |= (uint8_t)(zeros & (uint8_t)fm_rnd());
            }
            return false;
        }
        memset(p + h * FLASH_PAGE / 2, 0xFF, FLASH_PAGE / 2);
    }
    return true;
}

static inline bool fm_program(uint32_t addr, const void *data, size_t n) {
    if (addr % 2 || n % 2 || !fm_allowed(addr, n)) {
        fm.violations++;
        return false;
    }
    if (fm.cut) return false;
    fm.writes++;
    if (fm_call_fails()) return false;
    uint8_t *p = fm_mem + (addr - STAGE0_BASE);
    const uint8_t *d = data;
    for (size_t i = 0; i < n; i += 2) {
        if (!fm_step()) {  // a half-word caught half way: some of the bits it clears
            uint16_t have = (uint16_t)(p[i] | p[i + 1] << 8), want = (uint16_t)(d[i] | d[i + 1] << 8);
            uint16_t clear = (uint16_t)(have & ~want);
            uint16_t done = fm.tear_fixed ? (uint16_t)(clear & fm.tear_mask) : (uint16_t)(clear & fm_rnd());
            uint16_t now = (uint16_t)(have & ~done);
            p[i] = (uint8_t)now;
            p[i + 1] = (uint8_t)(now >> 8);
            return false;
        }
        p[i] &= d[i];
        p[i + 1] &= d[i + 1];
    }
    return memcmp(p, d, n) == 0;
}

static inline void fm_arm_slot(int slot) { fm.armed_slot = slot; }
static inline void fm_arm_stage0(bool on) { fm.armed_stage0 = on; }

#endif
