// The whole migration on the fake unit of docs/plan-layout.md 3.2, with the power cut at every step: the settings import
// (data flash), the writes of the V2 loader slots A' and B' (internal flash, every erase and half-word), and the rewrite of
// stage 0 (every step, torn half-words). After each cut the unit "reboots" through boot_sim.h (Owon's check, the old or the
// new stage 0 judged by the real slots.c) and the sequence is resumed. Asserted: the settings record (trims, MCU offset,
// unit tag: the whole 120 bytes) reads back byte for byte from the ring at every point after the import; nothing is
// written to the V2 slot area before the ring holds it; the old layout boots until the window opens; the unit is dead only
// in the window (and SWD revives it); the end state boots the new loader and accepts the main image.
#include <stdlib.h>

#include "migrate_env.h"

static uint8_t snap[FM_BYTES];
static void snapshot(void) { memcpy(snap, fm_mem, sizeof snap); }

// Old slots, old main image, the commit page and above: as at the start, whatever happened (and the stage 0 page when
// STAGE0_SAME)
static bool others_same(bool stage0_same) {
    uint32_t a = SLOT_A_BASE - STAGE0_BASE, e = COMMIT_PAGE - STAGE0_BASE;
    bool ok = memcmp(snap + STAGE0_SIZE, fm_mem + STAGE0_SIZE, a - STAGE0_SIZE) == 0 &&
              memcmp(snap + e, fm_mem + e, FM_BYTES - e) == 0;
    return ok && (!stage0_same || memcmp(snap, fm_mem, STAGE0_SIZE) == 0);
}

// The ring holds the unit's record or nothing: never another one
static bool ring_ok_or_empty(void) {
    uint8_t buf[SLOG_MAX];
    uint16_t ver, len;
    if (!slog_read_newest(df_ring(), &ver, buf, sizeof buf, &len)) return true;
    return ver == g_orig_ver && len == g_orig_len && memcmp(buf, g_orig, len) == 0;
}

static unsigned cases, bad_cases;
#define CASE_CHECK(c, ...)                                   \
    do {                                                     \
        cases++;                                             \
        if (!(c)) {                                          \
            bad_cases++;                                     \
            if (bad_cases < 20) {                            \
                printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
                printf(__VA_ARGS__);                         \
                printf("\n");                                \
            }                                                \
            fails++;                                         \
        }                                                    \
    } while (0)

static char stage0_cmd[64];

// After power returned and the unit ran on without cuts: where it must end up before the rewrite
static void finish_phase1(const char *what, long cut) {
    fd.cut = false;
    m_boot(-1, -1);
    CASE_CHECK(g_import_done, "%s %ld: the import did not complete on the next boot", what, cut);
    poll_for(20000, 4000, false, true);
    CASE_CHECK(v2_slots_valid(), "%s %ld: slots not written after the resume", what, cut);
    CASE_CHECK(ring_has_orig(), "%s %ld: the ring lost the record", what, cut);
    CASE_CHECK(others_same(true), "%s %ld: something outside A', B' changed", what, cut);
    CASE_CHECK(sim() == OUT_V1_LOADER_A, "%s %ld: not the old layout: %s", what, cut, outcome_name(sim()));
    CASE_CHECK(fm.violations == 0 && g_early_slot_writes == 0 && g_ring_bad == 0,
               "%s %ld: violations %u early %u ring %u", what, cut, fm.violations, g_early_slot_writes, g_ring_bad);
}

static void phase1_import(void) {
    unit_v1(false);
    snapshot();
    m_boot(-1, -1);
    long J = (long)fd.steps;  // the data flash steps of the first boot: probe, superblock, the import
    CHECK(g_store.src == STORE_IMPORTED && J > 20);
    for (long j = 0; j <= J; j++) {
        for (int tear = 0; tear < 2; tear++) {
            unit_v1(false);
            fd.tear = tear;
            snapshot();
            m_boot(j, -1);
            poll_for(20000, 4000, false, true);  // a cut stops the boot's polls
            bool cut = fd.cut;
            fd_power_cycle();
            // between the cut and the next boot: the old layout is untouched, the ring has the record or none
            CASE_CHECK(sim() == OUT_V1_LOADER_A, "import cut %ld: %s", j, outcome_name(sim()));
            CASE_CHECK(ring_ok_or_empty(), "import cut %ld: the ring holds another record", j);
            CASE_CHECK(others_same(true) && (!cut || !v2_slots_valid()), "import cut %ld: flash written", j);
            uint8_t buf[SLOG_MAX];
            uint16_t ver, len;
            CASE_CHECK(slog_read_newest(&fl_int, &ver, buf, sizeof buf, &len) && len == g_orig_len &&
                           memcmp(buf, g_orig, len) == 0, "import cut %ld: the old pages changed", j);
            finish_phase1("import", j);
        }
    }
    printf("  import: %ld data flash steps, cut at each (two tear models)\n", J);
}

static void phase1_slots(void) {
    unit_v1(true);
    snapshot();
    m_boot(-1, -1);
    unsigned long before = fm.steps;
    poll_for(20000, 4000, false, true);
    long K = (long)(fm.steps - before);
    CHECK(v2_slots_valid() && K > 3000);
    unsigned long dead = 0;
    for (long k = 0; k <= K; k++) {
        unit_v1(true);
        fm.seed = (unsigned)k * 31U + 5U;
        snapshot();
        m_boot(-1, k);
        poll_for(20000, 4000, false, true);
        bool cut = fm.cut;
        fm_power_cycle();
        enum outcome o = sim();
        CASE_CHECK(o == OUT_V1_LOADER_A, "slot write cut %ld: %s", k, outcome_name(o));
        CASE_CHECK(others_same(true), "slot write cut %ld: outside A', B' changed", k);
        CASE_CHECK(ring_has_orig(), "slot write cut %ld: the ring changed", k);
        struct slots v1;  // the old slots are intact: the old layout can always start M
        v1_slots_scan(fm_mem, &v1);
        CASE_CHECK(v1.slot[0].valid && v1.slot[1].valid && v1_slots_app_ok(fm_mem, NULL), "slot write cut %ld: old world", k);
        CASE_CHECK(!cut || fm.violations == 0, "slot write cut %ld: violations", k);
        finish_phase1("slot write", k);
        dead += outcome_dead(o);
    }
    CHECK(dead == 0);
    printf("  slot writes: %ld flash steps for A' and B', cut at each: the old layout booted every time, the resume finished\n", K);
}

// The unit with the V2 slots written and the settings safe: the state in which the owner gives the command
static void prepared(void) {
    unit_v1(true);
    m_boot(-1, -1);
    poll_for(20000, 4000, false, true);
    snapshot();
}

static void install_n(void) {  // the new loader writes the main image over the old slots and M; commit last
    put_app(fm_mem, 150000);
}

static void phase2_stage0(void) {
    snprintf(stage0_cmd, sizeof stage0_cmd, ":SYSTem:MIGRate:STAGE0 %08X", stage0_blobs.crc);
    prepared();
    unsigned long s0 = fm.steps;
    scpi(stage0_cmd);
    CHECK(scpi_err() == 0);
    poll_for(2000, 4000, false, true);
    long S = (long)(fm.steps - s0);
    CHECK(g_left == 1 && memcmp(fm_mem, NEW_PAGE, STAGE0_SIZE) == 0 && sim() == OUT_V2_LOADER_A && S > 600);
    CHECK(others_same(false) && fm.violations == 0);
    // the new loader takes the main image: written over the old slots and M, the commit last
    install_n();
    CHECK(slots_app_ok(fm_mem, NULL) && sim() == OUT_V2_LOADER_A);  // stage 0' starts loader A', which starts the image
    CHECK(ring_has_orig());

    unsigned long alive_old = 0, dead = 0, alive_new = 0, recovered = 0;
    long first_dead = -1, last_dead = -1;
    for (long k = -1; k <= S; k++) {
        for (int seed = 1; seed <= (k < 0 || k == S ? 1 : 3); seed++) {
            prepared();
            fm.seed = (unsigned)(seed * 7919 + k);
            if (k < 0) fm.cut = true;
            else fm.budget = k;
            scpi(stage0_cmd);
            CASE_CHECK(scpi_err() == 0, "stage 0 cut %ld: refused", k);
            poll_for(2000, 4000, false, true);
            fm_power_cycle();
            enum outcome o = sim();
            CASE_CHECK(fm.violations == 0, "stage 0 cut %ld: violations", k);
            CASE_CHECK(others_same(false), "stage 0 cut %ld: outside the stage 0 page changed", k);
            CASE_CHECK(ring_has_orig(), "stage 0 cut %ld: the ring changed", k);
            if (o == OUT_V1_LOADER_A) {  // the window never opened: M runs again and the command can be given again
                alive_old++;
                CASE_CHECK(k <= 0, "stage 0 cut %ld: old layout though the erase ran", k);
                g_left = 0;
                m_boot(-1, -1);
                poll_for(1000, 4000, false, true);
                scpi(stage0_cmd);
                CASE_CHECK(scpi_err() == 0, "stage 0 cut %ld: refused after the resume", k);
                poll_for(2000, 4000, false, true);
                CASE_CHECK(g_left == 1 && sim() == OUT_V2_LOADER_A, "stage 0 cut %ld: did not complete", k);
            } else if (outcome_dead(o)) {
                dead++;
                if (first_dead < 0) first_dead = k;
                last_dead = k;
                CASE_CHECK(k >= 0 && k < S, "stage 0 cut %ld: dead outside the window", k);
                // SWD: mcuflash.py write-stage0 erases the page and writes it in the same order
                fm.armed_stage0 = true;
                bool ok = fm_erase(STAGE0_BASE);
                for (uint32_t off = 8; ok && off < STAGE0_SIZE; off += 2) {
                    if (NEW_PAGE[off] != 0xFF || NEW_PAGE[off + 1] != 0xFF) ok = fm_program(STAGE0_BASE + off, NEW_PAGE + off, 2);
                }
                ok = ok && fm_program(STAGE0_BASE + 4, NEW_PAGE + 4, 4) && fm_program(STAGE0_BASE, NEW_PAGE, 2) &&
                     fm_program(STAGE0_BASE + 2, NEW_PAGE + 2, 2);
                fm.armed_stage0 = false;
                recovered += ok && sim() == OUT_V2_LOADER_A;
            } else if (o == OUT_V2_LOADER_A) {
                alive_new++;
                CASE_CHECK(k >= S, "stage 0 cut %ld: the new page complete before the last step", k);
            } else {
                CASE_CHECK(0, "stage 0 cut %ld: unexpected %s", k, outcome_name(o));
            }
        }
    }
    CHECK(recovered == dead && dead > 0);
    printf("  stage 0: %ld steps in the window (45 ms erase + half-words at 47.5 us typical); cut at each (3 tears):\n", S);
    printf("    before the erase: old layout intact, rewrite again after the resume (%lu cases)\n", alive_old);
    printf("    erase start (step 0) through the commit half-word (step %ld): %lu cases dead, first at step %ld, last at step %ld; "
           "SWD recovered %lu\n", S - 1, dead, first_dead, last_dead, recovered);
    printf("    after the commit: the new loader (%lu cases)\n", alive_new);
}

int main(void) {
    scpi_init("SER", "0.1");
    migrate_register(leave);
    phase1_import();
    phase1_slots();
    phase2_stage0();
    printf("%u flow cases, %u failed\n", cases, bad_cases);
    printf("%s\n", fails ? "migration_flow: FAILED" : "migration_flow: OK");
    return fails != 0;
}
