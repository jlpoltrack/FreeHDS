// migrate.c with the real loader_mgr.c, stage0_update.c and slots over the fake flash: the V2 slots are written only once
// the settings are safe in the data flash; the status; what the commands refuse; the rewrite only on the right CRC and at a
// quiet moment with a good cell, checked again at the window; the rehearsal writes nothing; M never writes outside the
// V2 slots and the stage 0 page; and it can be restarted after every step.
#include <stdlib.h>

#include "migrate_env.h"

static uint8_t snap[FM_BYTES];
static void snapshot(void) { memcpy(snap, fm_mem, sizeof snap); }

// Everything outside the V2 slot area and the stage 0 page as it was in the snapshot
static bool outside_untouched(bool stage0_too) {
    uint32_t a = SLOT_A_BASE - STAGE0_BASE, e = COMMIT_PAGE - STAGE0_BASE;
    bool ok = memcmp(snap + STAGE0_SIZE, fm_mem + STAGE0_SIZE, a - STAGE0_SIZE) == 0 &&  // old slots, old image: untouched
              memcmp(snap + e, fm_mem + e, FM_BYTES - e) == 0;                          // the commit page and above
    if (!stage0_too) ok = ok && memcmp(snap, fm_mem, STAGE0_SIZE) == 0;
    return ok;
}

static bool has(const char *s) { return strstr(g_reply, s) != NULL; }

static void gate_on_settings(void) {
    // C1 never ran: the first boot imports; the slot writes wait for it and follow
    unit_v1(false);
    snapshot();
    CHECK(m_boot(-1, -1) == DF_READY && g_store.src == STORE_IMPORTED && g_import_done);
    CHECK(ring_has_orig());
    poll_for(20000, 4000, false, true);
    CHECK(v2_slots_valid() && fm.violations == 0 && g_early_slot_writes == 0 && g_ring_bad == 0);
    CHECK(outside_untouched(false));  // not the old slots, the old image, the commit page, Owon's pages, the stage 0 page
    CHECK(memcmp(fm_mem, OLD_PAGE, STAGE0_SIZE) == 0 && sim() == OUT_V1_LOADER_A);  // still the old layout
    struct slots s;
    slots_scan(fm_mem, &s);
    CHECK(s.slot[0].version == 5 && s.slot[1].version == 5);

    // no data flash: nothing is imported, nothing is written (B' would cover the old settings pages)
    unit_v1(false);
    fd.id[0] = fd.id[1] = fd.id[2] = 0xFF;
    CHECK(m_boot(-1, -1) == DF_ABSENT && !g_import_done);
    poll_for(60000, 4000, true, true);
    CHECK(fm.writes == 0 && !v2_slots_valid());
    scpi(":SYSTem:MIGRate?");
    CHECK(has("import=no") && has("ready=no") && has("why=") && has("settings not safe in the data flash"));
    // a refused rewrite leaves it all as it was
    scpi(":SYSTem:MIGRate:STAGE0 F662F8CA");
    CHECK(scpi_err() != 0 && fm.writes == 0);

    // the wrong chip, and a region that is not ours: the same
    unit_v1(false);
    fd.id[0] = 0x11;
    CHECK(m_boot(-1, -1) == DF_WRONG_ID && !g_import_done);
    poll_for(30000, 4000, true, true);
    CHECK(fm.writes == 0);

    // the data flash is fine but the cell is low and no USB: the loader slot rule holds; USB lets it go
    unit_v1(true);
    CHECK(m_boot(-1, -1) == DF_READY && g_import_done);
    poll_for(30000, 3700, false, true);
    CHECK(fm.writes == 0 && !v2_slots_valid());
    migrate_reset();
    loader_mgr_reset();
    poll_for(10000, 3700, true, true);  // a new boot, with USB
    CHECK(v2_slots_valid());
    CHECK(g_early_slot_writes == 0 && g_ring_bad == 0 && fm.violations == 0);
}

static unsigned long writes_after_boot(void) {
    unsigned long before = fm.writes;
    m_boot(-1, -1);
    poll_for(30000, 4000, false, true);
    return fm.writes - before;
}

static void status_and_commands(void) {
    unit_v1(true);
    snapshot();
    m_boot(-1, -1);
    poll_for(20000, 4000, false, true);
    CHECK(v2_slots_valid() && writes_after_boot() == 0);  // a restart finds everything in place and writes nothing
    poll_for(100, 4000, false, true);

    scpi(":SYSTem:MIGRate?");
    CHECK(has("image=migrate") && has("import=ok") && has("slotA=5,slotB=5") && has("old_slotA=6,old_slotB=6"));
    CHECK(has("stage0=known-old") && has("ready=yes") && has("last=none") && has("cell_mv=4000") && has("usb=0"));
    char crc[32];
    snprintf(crc, sizeof crc, "blob_crc=%08X", stage0_blobs.crc);
    CHECK(has(crc) && has("blob_ver=2"));
    char pcrc[32];
    snprintf(pcrc, sizeof pcrc, "page_crc=%08X", crc32(0, fm_mem, STAGE0_SIZE));
    CHECK(has(pcrc));
    CHECK(!has("why="));
    CHECK(strlen(g_reply) < 400);  // fits the 512-byte USB reply and the 512-byte UART reply buffer
    scpi(":SYSTem:MIGRate?");
    CHECK(has("scan_us=") && has("old_scan_us="));

    char cmd[64];
    snprintf(cmd, sizeof cmd, ":SYSTem:MIGRate:STAGE0 %08X", stage0_blobs.crc);
    unsigned long wb = fm.writes;
    // refusals: nothing written, the reason in `last`
    scpi(":SYSTem:MIGRate:STAGE0 12345678");  // the wrong CRC
    CHECK(scpi_err() == SCPI_ERR_ILLEGAL_VALUE && fm.violations == 0);
    scpi(":SYSTem:MIGRate:STAGE0");
    CHECK(scpi_err() == SCPI_ERR_MISSING_PARAM);
    scpi(":SYSTem:MIGRate:STAGE0 ZZZZ");
    CHECK(scpi_err() == SCPI_ERR_MISSING_PARAM);
    scpi(":SYSTem:MIGRate?");
    CHECK(has("last=confirmation CRC wrong"));
    poll_for(500, 3800, false, true);  // the cell below 3900
    scpi(cmd);
    CHECK(scpi_err() == SCPI_ERR_EXEC);
    scpi(":SYSTem:MIGRate?");
    CHECK(has("last=cell below 3900 mV") && has("ready=no") && has("why=cell below 3900 mV"));
    poll_for(500, 3899, true, true);  // USB does not make up for it: the gate is the cell (owner, 2026-11-30)
    scpi(cmd);
    CHECK(scpi_err() == SCPI_ERR_EXEC);
    CHECK(fm.writes == wb && outside_untouched(false));
    unsigned long w0 = fm.writes;

    // accepted at 3900 mV, no USB: the toast first, the window only at a quiet moment 300 ms on
    poll_for(100, 3900, false, true);
    g_toasts = 0;
    scpi(cmd);
    CHECK(scpi_err() == 0 && g_toasts == 1 && strcmp(g_toast, "Layout update: do not power off") == 0);
    scpi(":SYSTem:MIGRate?");
    CHECK(has("last=waiting for a quiet moment"));
    scpi(cmd);
    CHECK(scpi_err() == SCPI_ERR_EXEC);  // one request at a time
    poll_for(200, 3900, false, true);
    CHECK(fm.writes == w0 && !g_left);  // not yet: the toast gets a frame
    poll_for(1000, 3900, false, false);
    CHECK(fm.writes == w0 && !g_left);  // not at a busy moment
    poll_for(100, 3900, false, true);
    CHECK(g_left == 1 && g_left_base == STAGE0_BASE && g_left_mail == MAILBOX_LOADER);
    CHECK(memcmp(fm_mem, NEW_PAGE, STAGE0_SIZE) == 0 && sim() == OUT_V2_LOADER_A && g_flushes > 0);
    CHECK(fm.violations == 0 && !fm.armed_stage0 && fm.armed_slot == -1);
    CHECK(outside_untouched(true));
    scpi(":SYSTem:MIGRate?");
    CHECK(has("stage0=new") && has("last=rewritten") && has("ready=no") && has("why=the page is not a known old stage 0"));
    CHECK(!strstr(g_reply, "rewrite_us=0,") && !strstr(g_reply, "rewrite_us=0\0"));
    scpi(cmd);  // once: the new page is not an old one
    CHECK(scpi_err() == SCPI_ERR_EXEC);
}

// The cell drops (or a key goes down) between the command and the window: refused there, nothing written
static void rechecked_at_the_window(void) {
    unit_v1(true);
    m_boot(-1, -1);
    poll_for(20000, 4000, false, true);
    snapshot();
    char cmd[64];
    snprintf(cmd, sizeof cmd, ":SYSTem:MIGRate:STAGE0 %08X", stage0_blobs.crc);
    scpi(cmd);
    CHECK(scpi_err() == 0);
    poll_for(500, 3600, false, true);  // the cell sagged
    CHECK(memcmp(fm_mem, OLD_PAGE, STAGE0_SIZE) == 0 && !g_left);
    scpi(":SYSTem:MIGRate?");
    CHECK(has("last=cell below 3900 mV") && strcmp(g_toast, "Layout update failed") == 0);
    poll_for(100, 4000, false, true);
    scpi(cmd);  // asked again with a good cell: goes
    CHECK(scpi_err() == 0);
    poll_for(500, 4000, false, true);
    CHECK(g_left == 1 && memcmp(fm_mem, NEW_PAGE, STAGE0_SIZE) == 0);

    // the import is not verified (the chip went away since the status): refused at the window too
    unit_v1(true);
    m_boot(-1, -1);
    poll_for(20000, 4000, false, true);
    scpi(cmd);
    CHECK(scpi_err() == 0);
    g_import_done = false;
    poll_for(500, 4000, false, true);
    CHECK(memcmp(fm_mem, OLD_PAGE, STAGE0_SIZE) == 0 && !g_left);
    scpi(":SYSTem:MIGRate?");
    CHECK(has("last=settings not safe in the data flash"));
}

static void rehearsal(void) {
    unit_v1(true);
    m_boot(-1, -1);
    poll_for(1000, 4000, false, true);  // before the slots exist (the 5 s delay)
    scpi(":SYSTem:MIGRate:REHearse");
    CHECK(scpi_err() == SCPI_ERR_EXEC);
    scpi(":SYSTem:MIGRate?");
    CHECK(has("last=loader slot A' is not valid"));
    poll_for(20000, 4000, false, true);
    CHECK(v2_slots_valid());
    snapshot();
    unsigned long w = fm.writes;
    scpi(":SYSTem:MIGRate:REHearse");
    CHECK(scpi_err() == 0);
    poll_for(100, 4000, false, true);
    CHECK(!g_left);  // the toast first
    poll_for(500, 4000, false, true);
    CHECK(g_left == 1 && g_left_base == SLOT_A_BASE && g_left_mail == MAILBOX_LOADER_DRY);
    CHECK(fm.writes == w && memcmp(snap, fm_mem, sizeof snap) == 0);  // writes no flash at all
    CHECK(sim() == OUT_V1_LOADER_A);  // a power cycle comes back through the old stage 0
}

int main(void) {
    scpi_init("SER", "0.1");
    migrate_register(leave);
    gate_on_settings();
    status_and_commands();
    rechecked_at_the_window();
    rehearsal();
    printf("%s\n", fails ? "migrate: FAILED" : "migrate: OK");
    return fails != 0;
}
