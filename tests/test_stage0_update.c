// stage0_update.c: the classification of the stage 0 page, every refusal, the order of the writes, retries and the
// restore with injected errors, a write outside the page never, and a power cut at every step of the window with torn
// half-words and a half-erased page: what the unit does afterwards (boot_sim.h) and exactly which windows need SWD.
#include <stdio.h>
#include <stdlib.h>

#include "boot_sim.h"
#include "fake_mcu_flash.h"
#include "migrate/stage0_update.h"
#include "v2_fixtures.h"

static uint8_t new_page[STAGE0_SIZE], old_page[STAGE0_SIZE], old2_page[STAGE0_SIZE], blob_copy[STAGE0_SIZE];
static struct s0_old olds[2];
static struct s0_blobs blobs;

// ---- the fakes' observers ----
static int irq_on = 1, halted, arm_now;
static unsigned irq_violations;  // a flash call while interrupts were on
static uint32_t log_addr[4096], log_len[4096];
static int log_n;
static bool log_erase[4096];
static unsigned long cyc;

static bool op_erase(uint32_t a) {
    if (irq_on) irq_violations++;
    if (log_n < 4096) log_addr[log_n] = a, log_len[log_n] = FLASH_PAGE, log_erase[log_n++] = true;
    return fm_erase(a);
}
static bool op_program(uint32_t a, const void *d, size_t n) {
    if (irq_on) irq_violations++;
    if (log_n < 4096) log_addr[log_n] = a, log_len[log_n] = (uint32_t)n, log_erase[log_n++] = false;
    return fm_program(a, d, n);
}
static void op_arm(bool on) { arm_now = on; fm_arm_stage0(on); }
static void op_feed(void) {}
static void op_irq(bool on) { irq_on = on; }
static uint32_t op_cycles(void) { return (uint32_t)(cyc + fm.steps * 4750UL); }  // 47.5 us a step at 100 cycles an us
static void op_halt(void) { halted++; }

static const struct s0_ops ops = {fm_mem, op_erase, op_program, op_arm, op_feed, op_irq, op_cycles, 100, op_halt};

// ---- the units' states ----
static void make_pages(void) {
    for (uint32_t i = 0; i < STAGE0_SIZE; i++) new_page[i] = old_page[i] = old2_page[i] = 0xFF;
    for (uint32_t i = 8; i < 0x500; i++) {
        new_page[i] = (uint8_t)rnd();
        old_page[i] = (uint8_t)rnd();
        old2_page[i] = (uint8_t)rnd();
    }
    for (uint32_t i = 0x100; i < 0x140; i++) new_page[i] = 0xFF;  // FF runs inside the code: not programmed
    for (uint32_t i = 0x300; i < 0x302; i++) new_page[i] = 0xFF;
    put32(new_page, MAILBOX_ADDR);
    put32(new_page + 4, STAGE0_BASE + 0x41U);
    put32(new_page + STAGE0_TAG_OFF, STAGE0_TAG_MAGIC);
    put32(new_page + STAGE0_TAG_OFF + 4, STAGE0_VERSION);
    put32(old_page, MAILBOX_ADDR);
    put32(old_page + 4, STAGE0_BASE + 0x19U);
    put_stage0_tag(old_page, V2_STAGE0_VERSION);
    put32(old2_page, MAILBOX_ADDR);
    put32(old2_page + 4, STAGE0_BASE + 0x21U);
    put_stage0_tag(old2_page, V2_STAGE0_VERSION);
    memcpy(blob_copy, new_page, STAGE0_SIZE);
    olds[0] = (struct s0_old){crc32(0, old_page, STAGE0_SIZE), old_page};
    olds[1] = (struct s0_old){crc32(0, old2_page, STAGE0_SIZE), old2_page};
    blobs = (struct s0_blobs){blob_copy, crc32(0, new_page, STAGE0_SIZE), STAGE0_VERSION, olds, 2};
}

// A V2 unit running M3: V2 stage 0, loaders V20 in V2's slots A' and B', M3 committed; V3 slots A and B written by M3
static void unit(bool v3_slots) {
    fm_reset();
    memcpy(fm_mem, old_page, STAGE0_SIZE);
    v2_put_slot(fm_mem, 0, 20, 29000);
    v2_put_slot(fm_mem, 1, 20, 29000);
    put_app(fm_mem, 250000);
    if (v3_slots) {
        uint8_t img[3000];
        for (int s = 0; s < 2; s++) {
            make_loader(img, 3000, s, 21);
            put_slot(fm_mem, s, img, 3000, 21);
        }
    }
    irq_on = 1, halted = 0, irq_violations = 0, log_n = 0, arm_now = 0, cyc = 0;
}

static struct s0_gate good(void) {
    return (struct s0_gate){.power_ok = true, .quiet = true, .check_confirm = true, .confirm_crc = blobs.crc};
}

static struct s0_report run(const struct s0_gate *g) {
    struct s0_report r;
    s0_rewrite(&ops, &blobs, g, &r);
    return r;
}

static enum outcome sim(void) { return boot_sim(fm_mem, old_page, new_page); }

// ---- tests ----
static void classification(void) {
    uint8_t p[STAGE0_SIZE];
    int idx;
    CHECK(s0_classify(old_page, &blobs, &idx) == S0_KNOWN_OLD && idx == 0);
    CHECK(s0_classify(old2_page, &blobs, &idx) == S0_KNOWN_OLD && idx == 1);
    CHECK(s0_classify(new_page, &blobs, &idx) == S0_NEW && idx == -1);
    memset(p, 0xFF, sizeof p);
    CHECK(s0_classify(p, &blobs, &idx) == S0_BLANK);
    memcpy(p, new_page, sizeof p);
    put32(p + STAGE0_TAG_OFF + 4, STAGE0_VERSION + 1);  // a later version
    CHECK(s0_classify(p, &blobs, NULL) == S0_NEWER);
    put32(p + STAGE0_TAG_OFF + 4, STAGE0_VERSION);
    p[0x200] ^= 1;  // the same version, one bit different: not the page we know
    CHECK(s0_classify(p, &blobs, NULL) == S0_NEWER);  // a tag at our version or later is never overwritten
    memcpy(p, old_page, sizeof p);
    p[0x200] ^= 0x10;  // an old page with one bit different: unknown
    CHECK(s0_classify(p, &blobs, NULL) == S0_UNKNOWN);
    memcpy(p, old_page, sizeof p);
    p[STAGE0_SIZE - 1] = 0;  // damage in the FF fill
    CHECK(s0_classify(p, &blobs, NULL) == S0_UNKNOWN);
    for (uint32_t i = 0; i < STAGE0_SIZE; i++) p[i] = (uint8_t)rnd();
    CHECK(s0_classify(p, &blobs, NULL) == S0_UNKNOWN);
    memcpy(p, old_page, sizeof p);
    memset(p + STAGE0_TAG_OFF, 0xFF, 8);  // a V1 stage 0 (no tag): not one of ours to replace
    CHECK(s0_classify(p, &blobs, NULL) == S0_UNKNOWN);
    memcpy(p, old_page, sizeof p);
    put32(p + STAGE0_TAG_OFF + 4, 1);  // the tag says 1 but the page is otherwise the V2 one: only exact matches count
    CHECK(s0_classify(p, &blobs, NULL) == S0_UNKNOWN);
    // the V2 unit's page and slots are no V3 slots, and the V3 slots are no V2 ones (V3 B's header is V2 B''s page)
    unit(false);
    struct slots s;
    slots_scan(fm_mem, &s);
    CHECK(!s.slot[0].valid && !s.slot[1].valid && sim() == OUT_V2_LOADER_A);
    unit(true);
    v2_slots_scan(fm_mem, &s);
    CHECK(!s.slot[0].valid && !s.slot[1].valid && sim() == OUT_V2_APP);
    CHECK(strcmp(s0_class_name(S0_KNOWN_OLD), "known-old") == 0);
}

static void refusals(void) {
    struct s0_gate g;
    uint8_t before[FM_BYTES];
    struct {
        const char *what;
        uint32_t want;
    } cases[] = {{"confirm", 1U << S0R_CONFIRM}, {"power", 1U << S0R_POWER},
                 {"quiet", 1U << S0R_QUIET}, {"slot A", 1U << S0R_SLOTS}, {"slot B", 1U << S0R_SLOTS},
                 {"no slots", 1U << S0R_SLOTS}, {"unknown page", 1U << S0R_PAGE}, {"blank page", 1U << S0R_PAGE},
                 {"new page", 1U << S0R_PAGE}, {"blob crc", 1U << S0R_BLOB}, {"blob version", (1U << S0R_BLOB) | (1U << S0R_PAGE)},
                 {"blob entry in the tag", 1U << S0R_BLOB}, {"everything", 0}};
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        unit(true);
        g = good();
        blobs.crc = crc32(0, new_page, STAGE0_SIZE);
        memcpy(blob_copy, new_page, STAGE0_SIZE);
        blobs.version = STAGE0_VERSION;
        const char *w = cases[c].what;
        if (!strcmp(w, "confirm")) g.confirm_crc ^= 1;
        else if (!strcmp(w, "power")) g.power_ok = false;
        else if (!strcmp(w, "quiet")) g.quiet = false;
        else if (!strcmp(w, "slot A")) fm_mem[SLOT_A_BASE - STAGE0_BASE + SLOT_HEADER_OFF] ^= 1;
        else if (!strcmp(w, "slot B")) fm_mem[SLOT_B_BASE - STAGE0_BASE + 100] ^= 1;
        else if (!strcmp(w, "no slots")) memset(fm_mem + (SLOT_A_BASE - STAGE0_BASE), 0xFF, 2 * SLOT_SIZE);
        else if (!strcmp(w, "unknown page")) fm_mem[0x300] ^= 1;
        else if (!strcmp(w, "blank page")) memset(fm_mem, 0xFF, STAGE0_SIZE);
        else if (!strcmp(w, "new page")) memcpy(fm_mem, new_page, STAGE0_SIZE);
        else if (!strcmp(w, "blob crc")) blob_copy[0x200] ^= 1;
        else if (!strcmp(w, "blob version")) blobs.version = V2_STAGE0_VERSION;
        else if (!strcmp(w, "blob entry in the tag")) {
            blob_copy[4] = (uint8_t)((STAGE0_BASE + STAGE0_TAG_OFF + 1U) & 0xFF);
            blob_copy[5] = (uint8_t)((STAGE0_BASE + STAGE0_TAG_OFF + 1U) >> 8);
            blobs.crc = crc32(0, blob_copy, STAGE0_SIZE);  // consistent CRC: the entry check alone refuses
            g.confirm_crc = blobs.crc;
        } else if (!strcmp(w, "everything")) {
            g = (struct s0_gate){.confirm_crc = 0, .check_confirm = true};
            fm_mem[0x300] ^= 1;
        }
        memcpy(before, fm_mem, sizeof before);
        struct s0_report r = run(&g);
        if (c + 1 == sizeof cases / sizeof cases[0]) {  // several at once: all of them in the mask
            CHECK(r.result == S0_REFUSED);
            CHECK((r.refused & (1U << S0R_CONFIRM)) && (r.refused & (1U << S0R_POWER)) &&
                  (r.refused & (1U << S0R_QUIET)) && (r.refused & (1U << S0R_PAGE)));
        } else {
            if (r.result != S0_REFUSED || r.refused != cases[c].want) {
                printf("  %s: result %d, mask %#x, wanted %#x\n", w, r.result, r.refused, cases[c].want);
                fails++;
            }
        }
        CHECK(memcmp(before, fm_mem, sizeof before) == 0 && fm.writes == 0 && log_n == 0 && !arm_now);  // nothing written
    }
    memcpy(blob_copy, new_page, STAGE0_SIZE);
    blobs.crc = crc32(0, new_page, STAGE0_SIZE);
    blobs.version = STAGE0_VERSION;
    // the reasons have text
    for (int b = 0; b < S0R_COUNT; b++) CHECK(strlen(s0_reason_text(b)) > 8 && !strchr(s0_reason_text(b), ','));
    // a status query (no confirmation asked) is ready on a good unit
    unit(true);
    g = good();
    g.check_confirm = false;
    g.confirm_crc = 0;
    CHECK(s0_check(&ops, &blobs, &g, NULL, NULL) == 0);
    // the V3 slots alone count: the main image and the V2 slots are not asked
    memset(fm_mem + (APP_BASE - STAGE0_BASE), 0xFF, 4096);
    CHECK(s0_check(&ops, &blobs, &g, NULL, NULL) == 0);
    // one V3 slot is not enough: the new stage 0 must have a spare
    unit(true);
    memset(fm_mem + (SLOT_B_BASE - STAGE0_BASE), 0xFF, SLOT_SIZE);
    CHECK(s0_check(&ops, &blobs, &g, NULL, NULL) == 1U << S0R_SLOTS);
}

static unsigned body_halfwords(void) {
    unsigned n = 0;
    for (uint32_t i = 0; i < STAGE0_SIZE; i += 2) n += !(new_page[i] == 0xFF && new_page[i + 1] == 0xFF);
    return n;
}

static int clean_calls;
static void success_and_order(void) {
    unit(true);
    struct s0_gate g = good();
    struct s0_report r = run(&g);
    CHECK(r.result == S0_OK && r.attempts == 1 && r.restore_attempts == 0 && r.refused == 0);
    CHECK(memcmp(fm_mem, new_page, STAGE0_SIZE) == 0);
    CHECK(sim() == OUT_V3_LOADER_A);
    CHECK(irq_violations == 0 && irq_on && !arm_now && halted == 0);
    CHECK(fm.violations == 0);
    unsigned hw = body_halfwords();
    CHECK(fm.steps == 2 + hw);  // the erase, then every non-FF half-word once
    CHECK(r.window_us == (uint32_t)(fm.steps * 4750UL / 100UL));
    // the order: erase, body from offset 8 upward, the reset vector, the stack word's low half, then its high half
    CHECK(log_erase[0] && log_addr[0] == STAGE0_BASE);
    int i = 1;
    uint32_t last = 0;
    for (; i < log_n && log_addr[i] >= STAGE0_BASE + 8; i++) {
        CHECK(!log_erase[i] && log_addr[i] > last);
        last = log_addr[i];
    }
    CHECK(log_n - i == 3);
    CHECK(log_addr[i] == STAGE0_BASE + 4 && log_len[i] == 4);
    CHECK(log_addr[i + 1] == STAGE0_BASE && log_len[i + 1] == 2);
    CHECK(log_addr[i + 2] == STAGE0_BASE + 2 && log_len[i + 2] == 2);  // the last write of all
    clean_calls = log_n;
    // every write inside the stage 0 page, and nothing else in flash changed
    for (int k = 0; k < log_n; k++) CHECK(log_addr[k] >= STAGE0_BASE && log_addr[k] + log_len[k] <= STAGE0_BASE + STAGE0_SIZE);
    // once is enough: the new page is no longer an old one
    log_n = 0;
    r = run(&g);
    CHECK(r.result == S0_REFUSED && (r.refused & (1U << S0R_PAGE)) && log_n == 0);
    printf("  window: %u half-words in %d program calls and 1 erase = %lu steps (45 ms + %u x 47.5 us typical = %.0f ms)\n",
           hw, clean_calls - 1, fm.steps, hw, 45.0 + hw * 0.0475);
}

static void retries(void) {
    unit(true);
    struct s0_gate g = good();
    // one error at any call of the first attempt: a second attempt finishes it
    for (int k = 1; k <= clean_calls; k++) {
        unit(true);
        fm.fail_ops[0] = k;
        struct s0_report r = run(&g);
        if (r.result != S0_OK || r.attempts != 2 || memcmp(fm_mem, new_page, STAGE0_SIZE) != 0) {
            printf("  error at call %d: result %d, %d attempts\n", k, r.result, r.attempts);
            fails++;
        }
        CHECK(sim() == OUT_V3_LOADER_A && fm.violations == 0 && halted == 0 && irq_on && !arm_now);
    }
    // an error at the very last call (the commit half-word) three times: the old stage 0 comes back
    unit(true);
    fm.fail_ops[0] = clean_calls;
    fm.fail_ops[1] = 2 * clean_calls;
    fm.fail_ops[2] = 3 * clean_calls;
    struct s0_report r = run(&g);
    CHECK(r.result == S0_RESTORED && r.attempts == 3 && r.restore_attempts == 1 && halted == 0);
    CHECK(memcmp(fm_mem, old_page, STAGE0_SIZE) == 0 && sim() == OUT_V2_APP);  // V2's stage 0 is back: it starts M3
    CHECK(irq_on && !arm_now);
    // the old one fails once too (the restore's own retry), then holds
    unit(true);
    fm.fail_ops[0] = clean_calls;
    fm.fail_ops[1] = 2 * clean_calls;
    fm.fail_ops[2] = 3 * clean_calls;
    fm.fail_ops[3] = 3 * clean_calls + 1;  // the restore's first call: its erase
    r = run(&g);
    CHECK(r.result == S0_RESTORED && r.restore_attempts == 2 && memcmp(fm_mem, old_page, STAGE0_SIZE) == 0);
    // the restore uses the page the classification matched, not always the first
    unit(true);
    memcpy(fm_mem, old2_page, STAGE0_SIZE);
    fm.fail_ops[0] = clean_calls;
    fm.fail_ops[1] = 2 * clean_calls;
    fm.fail_ops[2] = 3 * clean_calls;
    r = run(&g);
    CHECK(r.result == S0_RESTORED && memcmp(fm_mem, old2_page, STAGE0_SIZE) == 0);
    // nothing works: DEAD, and the halt hook runs (on the scope: interrupts off, watchdog fed, power held: SWD)
    unit(true);
    fm.fail_ops[0] = clean_calls, fm.fail_ops[1] = 2 * clean_calls, fm.fail_ops[2] = 3 * clean_calls;
    fm.fail_ops[3] = 3 * clean_calls + 1, fm.fail_ops[4] = 3 * clean_calls + 2, fm.fail_ops[5] = 3 * clean_calls + 3;
    r = run(&g);
    CHECK(r.result == S0_DEAD && halted == 1 && r.attempts == 3 && r.restore_attempts == 3);
    CHECK(outcome_dead(sim()));
    // an error at the erase itself leaves the page untouched
    unit(true);
    fm.fail_ops[0] = 1;
    r = run(&g);
    CHECK(r.result == S0_OK && r.attempts == 2);
}

// Every power cut: the window's steps, sampled tears, and exact counts for the two steps that can pass Owon's check
static void cuts(void) {
    unit(true);
    struct s0_gate g = good();
    run(&g);
    unsigned long total = fm.steps;
    unsigned long hw = body_halfwords();
    // step indexes: erase 0-1, body 2..hw-3, reset vector hw-2..hw-1, stack word low half hw, high half hw+1
    unsigned long s_vec = hw - 2, s_lo = hw, s_hi = hw + 1;
    CHECK(total == 2 + hw);
    unsigned long dead_owon = 0, dead_hang = 0, alive_new = 0, alive_old = 0;
    unsigned long by_phase[5][2] = {{0}};  // erase, body, vector, SP low, SP high: [0] clean refusals, [1] junk runs
    for (long k = -1; k <= (long)total; k++) {
        for (int seed = 1; seed <= (k < 0 || k == (long)total ? 1 : 12); seed++) {
            unit(true);
            fm.seed = (unsigned)seed * 7919U;
            if (k < 0) fm.cut = true;  // before the first flash operation at all
            else fm.budget = k;        // the (k+1)th step is torn: steps 0..k-1 completed
            run(&g);
            fm_power_cycle();
            enum outcome o = sim();
            if (k < 0) {
                CHECK(memcmp(fm_mem, old_page, STAGE0_SIZE) == 0 && o == OUT_V2_APP);
                alive_old++;
                continue;
            }
            if (k == (long)total) {
                CHECK(o == OUT_V3_LOADER_A);
                alive_new++;
                continue;
            }
            unsigned long st = (unsigned long)k;
            int phase = st < 2 ? 0 : st < s_vec ? 1 : st < s_lo ? 2 : st == s_lo ? 3 : 4;
            if (o == OUT_DEAD_OWON) by_phase[phase][0]++, dead_owon++;
            else if (o == OUT_DEAD_HANG) by_phase[phase][1]++, dead_hang++;
            else {  // never alive on a page that is neither the old nor the new stage 0
                printf("  cut at step %lu: alive as %s with a page that is neither the old nor the new\n", st, outcome_name(o));
                fails++;
            }
            // from the end of the erase to the stack word's low half the word is still FFFFFFFF or torn above 0xFFFF
            if (phase >= 1 && phase <= 3 && o != OUT_DEAD_OWON) {
                printf("  cut at step %lu (phase %d): not a clean refusal (%s)\n", st, phase, outcome_name(o));
                fails++;
            }
        }
    }
    CHECK(dead_owon > 0 && alive_old == 1 && alive_new == 1);
    (void)s_hi;
    // Exact counts of the two torn steps that can leave a stack word the bootloader accepts
    {   // the commit half-word, 0xFFFF -> 0x2000: any subset of the bits it clears (15 of them) may have been cleared
        uint32_t clear = 0xFFFFu & ~0x2000u;
        unsigned pass = 0, patterns = 0;
        for (uint32_t sub = clear;; sub = (sub - 1) & clear) {
            uint16_t hi = (uint16_t)(0xFFFFu & ~sub);
            uint32_t w = 0xFFF0u | (uint32_t)hi << 16;
            patterns++;
            if (owon_accepts(w) && hi != 0x2000) pass++;
            if (sub == 0) break;
        }
        printf("  torn commit half-word (0xFFFF -> 0x2000): %u patterns, %u pass Owon's check without being the final word "
               "(a wrong stack: junk runs)\n", patterns, pass);
        CHECK(patterns == 32768 && pass == 15);  // 15 bits are cleared; Owon passes when bits 1-11 of the half are clear
    }
    {   // the first erase step: the old stack word 0x2000FFF0 with any subset of its zero bits turned to 1
        uint32_t old_sp = MAILBOX_ADDR, zeros = ~old_sp;
        unsigned long pass = 0, patterns = 0;
        for (uint32_t sub = zeros;; sub = (sub - 1) & zeros) {
            patterns++;
            if (owon_accepts(old_sp | sub) && (old_sp | sub) != old_sp) pass++;
            if (sub == 0) break;
        }
        printf("  torn first erase step: %lu patterns of the old stack word, %lu pass Owon's check without being the old one\n",
               patterns, pass);
        CHECK(pass > 0);
    }
    printf("  %lu steps: a cut before the erase leaves V2's stage 0 (it starts M3 again); from the erase to the commit %lu cut samples "
           "end in a clean refusal and %lu in junk (SWD both); after the commit it boots the new loader\n",
           total, dead_owon, dead_hang);
    printf("  per phase (clean refusal/junk): erase %lu/%lu, body %lu/%lu, vector %lu/%lu, SP low %lu/%lu, SP high %lu/%lu\n",
           by_phase[0][0], by_phase[0][1], by_phase[1][0], by_phase[1][1], by_phase[2][0], by_phase[2][1], by_phase[3][0],
           by_phase[3][1], by_phase[4][0], by_phase[4][1]);
}

// SWD from every dead state: erase the page and write the same way as mcuflash.py write-stage0: a bootable page
static void recovery(void) {
    unit(true);
    struct s0_gate g = good();
    unsigned long total;
    run(&g);
    total = fm.steps;
    unsigned recovered = 0, dead = 0;
    for (unsigned long k = 1; k < total; k += 7) {
        unit(true);
        fm.budget = (long)k;
        run(&g);
        fm_power_cycle();
        if (!outcome_dead(sim())) continue;
        dead++;
        fm_arm_stage0(true);
        bool ok = fm_erase(STAGE0_BASE);
        for (uint32_t off = 8; ok && off < STAGE0_SIZE; off += 2) {
            if (new_page[off] != 0xFF || new_page[off + 1] != 0xFF) ok = fm_program(STAGE0_BASE + off, new_page + off, 2);
        }
        ok = ok && fm_program(STAGE0_BASE + 4, new_page + 4, 4) && fm_program(STAGE0_BASE, new_page, 2) &&
             fm_program(STAGE0_BASE + 2, new_page + 2, 2);
        CHECK(ok && sim() == OUT_V3_LOADER_A);
        recovered += ok && sim() == OUT_V3_LOADER_A;
    }
    CHECK(dead > 0 && recovered == dead);
    printf("  SWD write-stage0 order from %u sampled dead states: %u recovered to the new loader\n", dead, recovered);
}

int main(void) {
    make_pages();
    classification();
    refusals();
    success_and_order();
    retries();
    cuts();
    recovery();
    printf("%s\n", fails ? "stage0_update: FAILED" : "stage0_update: OK");
    return fails != 0;
}
