// The world around migrate.c for the host tests: the internal flash of fake_mcu_flash.h behind flash.c's calls, the real
// loader_mgr.c and loader_update.c over it, the board's clock, and the unit of docs/plan-layout-v3.md: V2 stage 0, loaders
// V20 in V2's slots A' and B', M3 committed as the main image.
#ifndef MIGRATE_ENV_H
#define MIGRATE_ENV_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boot_sim.h"
#include "fake_mcu_flash.h"
#include "flash.h"
#include "loader_blobs.h"
#include "loader_mgr.h"
#include "migrate/migrate.h"
#include "migrate/stage0_update.h"
#include "scpi.h"
#include "v2_fixtures.h"

extern const struct s0_blobs stage0_blobs;  // the generated fake (tests/make_fake_stage0.py)
#define NEW_PAGE (stage0_blobs.page)
#define OLD_PAGE (stage0_blobs.old[0].page)
#define M3_LEN 250000U

// ---- fakes of what migrate.c and loader_mgr.c call ----
static uint32_t g_now;
static int g_toasts;
static char g_toast[48];
static int g_flushes;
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
uint32_t migrate_cycles(void) { return (uint32_t)(g_cycles + fm.steps * 4750UL); }
uint32_t migrate_cycles_per_us(void) { return 100; }

bool flash_erase_page(uint32_t addr) { return fm_erase(addr); }
bool flash_program(uint32_t addr, const void *data, size_t n) { return fm_program(addr, data, n); }
void flash_arm_slot(int slot) { fm_arm_slot(slot); }
void flash_arm_stage0(bool on) { fm_arm_stage0(on); }
static void leave(uint32_t base, uint32_t mailbox) {
    g_left++;
    g_left_base = base;
    g_left_mail = mailbox;
}

// The unit as M3 finds it after the V2 loader installed it
static void unit_v2(void) {
    fm_reset();
    memcpy(fm_mem, OLD_PAGE, STAGE0_SIZE);
    v2_put_slot(fm_mem, 0, 20, 29000);
    v2_put_slot(fm_mem, 1, 20, 29000);
    put_app(fm_mem, M3_LEN);
    g_now = 0, g_toasts = 0, g_flushes = 0, g_left = 0, g_cycles = 0;
}

// Power on into M3 (whatever stage 0 started it): the flash as the cuts left it, FM_BUDGET steps until the next cut
static void m_boot(long fm_budget) {
    loader_mgr_mem = fm_mem;
    fm_power_cycle();
    fm.budget = fm_budget;
    g_now = 0;
    g_left = 0;
    migrate_reset();
    loader_mgr_reset();
}

// The main loop for MS milliseconds of 100 ms passes, as main.c calls both, until power is lost or M3 left
static void poll_for(uint32_t ms, int mv, bool usb, bool quiet) {
    uint32_t end = g_now + ms;
    for (; g_now < end && !fm.cut && !g_left; g_now += 100) {
        loader_mgr_poll(g_now, quiet, mv, usb);
        migrate_poll(g_now, quiet, mv, usb);
    }
}

static char g_reply[3000];
static size_t g_reply_len;
static void scpi(const char *line) {
    while (scpi_error_pop()) {  // errors of earlier steps are not this command's
    }
    char buf[160];
    strcpy(buf, line);
    char text[600];
    scpi_out_t out = {.buf = text, .cap = sizeof text};
    g_reply[0] = 0;
    g_reply_len = 0;
    if (scpi_execute(buf, strlen(buf), &out)) {
        memcpy(g_reply, text, out.len);
        g_reply_len = out.len;
        if (out.ext && out.ext_len + g_reply_len < sizeof g_reply) {
            memcpy(g_reply + g_reply_len, out.ext, out.ext_len);
            g_reply_len += out.ext_len;
        }
        g_reply[g_reply_len] = 0;
        if (g_reply_len && g_reply[g_reply_len - 1] == '\n') g_reply[g_reply_len - 1] = 0;
    }
}
static int scpi_err(void) { return scpi_error_pop(); }

static bool v3_slots_valid(void) {
    struct slots s;
    slots_scan(fm_mem, &s);
    return s.slot[0].valid && s.slot[1].valid;
}

static enum outcome sim(void) { return boot_sim(fm_mem, OLD_PAGE, NEW_PAGE); }

static char g_cmd[64];
static const char *migrate_cmd(void) {
    snprintf(g_cmd, sizeof g_cmd, ":SYSTem:LAYout:MIGRate %08X", stage0_blobs.crc);
    return g_cmd;
}

#endif
