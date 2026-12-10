// The whole move from layout V2 to V3 on the fake unit (docs/plan-layout-v3.md), with the power cut at every flash step
// of :SYSTem:LAYout:MIGRate: the writes of V3's slots A and B (every erase and half-word, torn), then the stage 0 window.
// After each cut the unit "reboots" through boot_sim.h (Owon's check, the V2 or the V3 stage 0 judged by the real
// slots.c). Asserted: before the window the V2 stage 0 boots something (a V2 loader or M3 itself), M3 runs again and the
// command finishes; the unit needs SWD only for a cut inside the window, and SWD's write-stage0 order revives it; after
// the window the V3 stage 0 starts the new loader A; the main image and everything outside the slots and the stage 0 page
// stay as they were.
#include <stdlib.h>

#include "migrate_env.h"

static uint8_t snap[FM_BYTES];
static void snapshot(void) { memcpy(snap, fm_mem, sizeof snap); }

// The main image (below slot A) and the commit page and above: as at the start, whatever happened
static bool others_same(void) {
    uint32_t a = SLOT_A_BASE - STAGE0_BASE, e = COMMIT_PAGE - STAGE0_BASE;
    return memcmp(snap + STAGE0_SIZE, fm_mem + STAGE0_SIZE, a - STAGE0_SIZE) == 0 &&
           memcmp(snap + e, fm_mem + e, FM_BYTES - e) == 0;
}

static unsigned cases, bad_cases;
#define CASE_CHECK(c, ...)                                          \
    do {                                                            \
        cases++;                                                    \
        if (!(c)) {                                                 \
            bad_cases++;                                            \
            if (bad_cases < 20) {                                   \
                printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
                printf(__VA_ARGS__);                                \
                printf("\n");                                       \
            }                                                       \
            fails++;                                                \
        }                                                           \
    } while (0)

// The state in which the owner gives the command: M3 booted under the V2 stage 0, running a while
static void prepared(long budget) {
    unit_v2();
    m_boot(-1);
    poll_for(6000, 4000, false, true);
    snapshot();
    fm.budget = budget;
}

static void give_command(void) {
    scpi(migrate_cmd());
    poll_for(2000, 4000, false, true);
}

// SWD: mcuflash.py write-stage0 erases the page and writes it in the window's order
static bool swd_write_stage0(void) {
    fm.armed_stage0 = true;
    bool ok = fm_erase(STAGE0_BASE);
    for (uint32_t off = 8; ok && off < STAGE0_SIZE; off += 2) {
        if (NEW_PAGE[off] != 0xFF || NEW_PAGE[off + 1] != 0xFF) ok = fm_program(STAGE0_BASE + off, NEW_PAGE + off, 2);
    }
    ok = ok && fm_program(STAGE0_BASE + 4, NEW_PAGE + 4, 4) && fm_program(STAGE0_BASE, NEW_PAGE, 2) &&
         fm_program(STAGE0_BASE + 2, NEW_PAGE + 2, 2);
    fm.armed_stage0 = false;
    return ok;
}

static void flow(void) {
    // An uncut run: the steps of the slot writes, then those of the window
    prepared(-1);
    CHECK(sim() == OUT_V2_LOADER_A && !v3_slots_valid());
    unsigned long s0 = fm.steps;
    scpi(migrate_cmd());
    CHECK(scpi_err() == 0);
    poll_for(300, 4000, false, true);  // the toast's frame: nothing yet
    CHECK(fm.steps == s0);
    poll_for(2000, 4000, false, true);
    long total = (long)(fm.steps - s0);
    CHECK(g_left == 1 && sim() == OUT_V3_LOADER_A && others_same() && fm.violations == 0);
    // where the window starts: the stage 0 erase is the last erase of the run
    unsigned long window = 2;  // its erase
    for (uint32_t i = 0; i < STAGE0_SIZE; i += 2) window += !(NEW_PAGE[i] == 0xFF && NEW_PAGE[i + 1] == 0xFF);
    long w_start = total - (long)window;
    CHECK(w_start > 30);

    unsigned long v2_boots = 0, dead = 0, v3_boots = 0, recovered = 0, reruns = 0;
    long first_dead = -1, last_dead = -1;
    for (long k = -1; k <= total; k++) {
        int seeds = k < 0 || k == total ? 1 : 3;
        for (int seed = 1; seed <= seeds; seed++) {
            prepared(k < 0 ? -1 : k);
            fm.seed = (unsigned)(seed * 7919 + k);
            if (k < 0) fm.cut = true;  // power gone before the first step
            scpi(migrate_cmd());
            CASE_CHECK(scpi_err() == 0, "cut %ld: refused", k);
            poll_for(2000, 4000, false, true);
            fm_power_cycle();
            enum outcome o = sim();
            CASE_CHECK(fm.violations == 0, "cut %ld: violations", k);
            CASE_CHECK(others_same(), "cut %ld: the main image or the pages above changed", k);
            if (k < w_start) {  // before the window: the V2 stage 0 starts a V2 loader or M3; the command runs again
                bool v2 = o == OUT_V2_LOADER_A || o == OUT_V2_LOADER_B || o == OUT_V2_APP;
                CASE_CHECK(v2, "cut %ld before the window: %s", k, outcome_name(o));
                CASE_CHECK(memcmp(fm_mem, OLD_PAGE, STAGE0_SIZE) == 0, "cut %ld: the stage 0 page changed", k);
                v2_boots++;
                m_boot(-1);  // M3 again (a V2 loader starts the committed image too)
                unsigned long st = fm.steps;
                poll_for(6000, 4000, false, true);
                CASE_CHECK(fm.steps == st && !g_left, "cut %ld: M3 wrote or left on its own", k);
                give_command();
                CASE_CHECK(g_left == 1 && sim() == OUT_V3_LOADER_A && fm.violations == 0, "cut %ld: rerun did not finish: %s",
                           k, outcome_name(sim()));
                reruns += g_left == 1;
            } else if (k < total) {  // inside the window: dead (SWD) or, if the restore ran, V2 again
                if (outcome_dead(o)) {
                    dead++;
                    if (first_dead < 0) first_dead = k;
                    last_dead = k;
                    bool ok = swd_write_stage0();
                    CASE_CHECK(ok && sim() == OUT_V3_LOADER_A, "cut %ld: SWD did not revive it", k);
                    recovered += ok && sim() == OUT_V3_LOADER_A;
                } else {
                    CASE_CHECK(o == OUT_V3_LOADER_A && k >= total - 1, "cut %ld in the window: %s", k, outcome_name(o));
                    v3_boots++;
                }
            } else {
                CASE_CHECK(o == OUT_V3_LOADER_A, "uncut: %s", outcome_name(o));
                v3_boots++;
            }
        }
    }
    CHECK(recovered == dead && dead > 0 && reruns == v2_boots);
    printf("  %ld flash steps: %ld for slots A and B, %lu in the stage 0 window; cut at each (3 tears)\n", total, w_start,
           window);
    printf("    before the window: %lu cases boot V2 (a V2 loader or M3), the command reran to the end each time\n",
           v2_boots);
    printf("    in the window: %lu cases dead (steps %ld to %ld), SWD write-stage0 revived %lu; %lu boot the V3 loader\n",
           dead, first_dead, last_dead, recovered, v3_boots);
}

int main(void) {
    scpi_init("SER", "0.1");
    loader_mgr_register();
    migrate_register(leave);
    flow();
    printf("%u flow cases, %u failed\n", cases, bad_cases);
    printf("%s\n", fails ? "migration_flow: FAILED" : "migration_flow: OK");
    return fails != 0;
}
