// The world around migrate.c for the host tests: the internal flash of fake_mcu_flash.h behind flash.c's three calls, a
// loader_mgr.c over it, a data flash chip for the settings, the boards's clock, and the units' states (the unit of
// docs/plan-layout.md 3.2: old stage 0, loaders V6 in V1's slots, a main image, a settings record in the old pages).
#ifndef MIGRATE_ENV_H
#define MIGRATE_ENV_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boot_sim.h"
#include "dataflash.h"
#include "fake_dataflash.h"
#include "fake_mcu_flash.h"
#include "flash.h"
#include "loader_blobs.h"
#include "loader_mgr.h"
#include "migrate/migrate.h"
#include "migrate/stage0_update.h"
#include "ring_util.h"
#include "scpi.h"
#include "settings_import.h"
#include "settings_log.h"
#include "v1_fixtures.h"

extern const struct s0_blobs stage0_blobs;  // the generated fake (tests/make_fake_stage0.py)
#define NEW_PAGE (stage0_blobs.page)
#define OLD_PAGE (stage0_blobs.old[0].page)

// ---- fakes of what migrate.c and loader_mgr.c call ----
static uint32_t g_now;
static int g_toasts;
static char g_toast[48];
static int g_flushes;
static bool g_import_done;
static unsigned g_early_slot_writes;  // writes to the V2 slot area before the import was verified in the ring
static unsigned g_ring_bad;           // the first such write of a boot found the ring without the original record
static bool g_ring_checked;
static uint32_t g_left_base, g_left_mail;
static int g_left;
static unsigned long g_cycles;

void board_watchdog_feed(void) {}
uint32_t board_millis(void) { return g_now; }
void log_printf(const char *fmt, ...) { (void)fmt; }
void modes_toast(const char *text, uint32_t now) {
    (void)now;
    strncpy(g_toast, text, sizeof g_toast - 1);
    g_toasts++;
}
void settings_flush(void) { g_flushes++; }
bool settings_import_done(void) { return g_import_done; }
uint32_t migrate_cycles(void) { return (uint32_t)(g_cycles + fm.steps * 4750UL); }
uint32_t migrate_cycles_per_us(void) { return 100; }
void bench_register(void) {}

static uint8_t g_orig[SLOG_MAX];
static uint16_t g_orig_len = 120, g_orig_ver = 1;

static bool ring_has_orig(void) {
    uint8_t buf[SLOG_MAX];
    uint16_t ver, len;
    return slog_read_newest(df_ring(), &ver, buf, sizeof buf, &len) && ver == g_orig_ver && len == g_orig_len &&
           memcmp(buf, g_orig, len) == 0;
}

static void note_write(uint32_t addr) {
    if (addr >= SLOT_A_BASE && addr < COMMIT_PAGE) {
        if (!g_import_done) g_early_slot_writes++;
        if (!g_ring_checked && !fd.cut) {
            g_ring_checked = true;
            if (!ring_has_orig()) g_ring_bad++;
        }
    }
}
bool flash_erase_page(uint32_t addr) {
    note_write(addr);
    return fm_erase(addr);
}
bool flash_program(uint32_t addr, const void *data, size_t n) {
    note_write(addr);
    return fm_program(addr, data, n);
}
void flash_arm_slot(int slot) { fm_arm_slot(slot); }
void flash_arm_stage0(bool on) { fm_arm_stage0(on); }
static void leave(uint32_t base, uint32_t mailbox) {
    g_left++;
    g_left_base = base;
    g_left_mail = mailbox;
}

// ---- the old settings pages: a log over the fake flash, written by hand (the firmware's policy has no range there) ----
static bool iw_erase(uint32_t a) {
    memset(fm_mem + (a - STAGE0_BASE), 0xFF, FLASH_PAGE);
    return true;
}
static bool iw_prog(uint32_t a, const void *d, size_t n) {
    uint8_t *p = fm_mem + (a - STAGE0_BASE);
    const uint8_t *s = d;
    for (size_t i = 0; i < n; i++) p[i] &= s[i];
    return memcmp(p, d, n) == 0;
}
static const struct slog_flash fl_int = {.mem = fm_mem + (V1_SETTINGS_BASE - STAGE0_BASE), .addr = V1_SETTINGS_BASE,
                                         .page = FLASH_PAGE, .erase = iw_erase, .program = iw_prog};

// The unit as it is: old stage 0, loaders V6, a main image, this unit's settings record in the old pages; data flash
// blank (C1 never ran) or already holding the ring record (C1 ran)
static void unit_v1(bool c1_ran) {
    fm_reset();
    fd_reset();
    memcpy(fm_mem, OLD_PAGE, STAGE0_SIZE);
    v1_put_slot(fm_mem, 0, 6, 29000);
    v1_put_slot(fm_mem, 1, 6, 29000);
    v1_put_app(fm_mem, 190000);
    mkpay(g_orig, g_orig_len, 77);
    if (!slog_write(&fl_int, g_orig_ver, g_orig, g_orig_len)) printf("FAIL: settings record\n");
    if (c1_ran) {  // the import of an earlier boot: the same bytes in the ring
        df_init(&fd_bus);
        if (df_open() != DF_READY || !slog_write(df_ring(), g_orig_ver, g_orig, g_orig_len)) printf("FAIL: ring record\n");
        fd.cut = false;
    }
    g_now = 0, g_toasts = 0, g_flushes = 0, g_left = 0, g_early_slot_writes = 0, g_ring_bad = 0, g_cycles = 0;
}

// Power on into the migration image: both chips as the cuts left them, the settings store picked as settings.c does,
// the migration module and the slot writer as at a boot. FD_BUDGET and FM_BUDGET cut the power after that many steps.
static struct settings_store g_store;
static enum df_state m_boot(long fd_budget, long fm_budget) {
    loader_mgr_mem = fm_mem;
    fm_power_cycle();
    fd_power_cycle();
    df_init(&fd_bus);
    fd.budget = fd_budget;
    fm.budget = fm_budget;
    enum df_state st = df_open();
    settings_pick_store(st == DF_READY ? df_ring() : NULL, &fl_int, &g_store);
    g_import_done = settings_store_import_done(g_store.src);
    g_ring_checked = false;
    g_now = 0;
    migrate_reset();
    loader_mgr_reset();
    return st;
}

// Runs the main loop for MS milliseconds of 100 ms passes at a quiet moment with a good cell, until power is lost
static void poll_for(uint32_t ms, int mv, bool usb, bool quiet) {
    uint32_t end = g_now + ms;
    for (; g_now < end && !fm.cut && !fd.cut; g_now += 100) migrate_poll(g_now, quiet, mv, usb);
}

static char g_reply[600];
static void scpi(const char *line) {
    while (scpi_error_pop()) {  // errors of earlier steps are not this command's
    }
    char buf[160];
    strcpy(buf, line);
    scpi_out_t out = {.buf = g_reply, .cap = sizeof g_reply};
    g_reply[0] = 0;
    if (scpi_execute(buf, strlen(buf), &out)) {
        g_reply[out.len] = 0;
        if (out.len && g_reply[out.len - 1] == '\n') g_reply[out.len - 1] = 0;
    }
}
static int scpi_err(void) { return scpi_error_pop(); }

static bool v2_slots_valid(void) {
    struct slots s;
    slots_scan(fm_mem, &s);
    return s.slot[0].valid && s.slot[1].valid;
}

static enum outcome sim(void) { return boot_sim(fm_mem, OLD_PAGE, NEW_PAGE); }

#endif
