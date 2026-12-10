// migrate.c with the real loader_mgr.c, loader_update.c, stage0_update.c and slots over the fake flash: under the V2 stage 0
// nothing is written on its own; the status; what the command refuses; on the right CRC at a quiet moment with a good cell
// both V3 slots, then stage 0, then the jump into the new loader; the gates checked again when the work starts; PAGE?
// returns the page; M3 writes nothing outside the V3 slots and the stage 0 page. docs/plan-layout-v3.md.
#include <stdlib.h>

#include "migrate_env.h"

static uint8_t snap[FM_BYTES];
static void snapshot(void) { memcpy(snap, fm_mem, sizeof snap); }

// Everything below slot A (the main image) and from the commit page on as in the snapshot, and the stage 0 page unless
// STAGE0_TOO
static bool outside_untouched(bool stage0_too) {
    uint32_t a = SLOT_A_BASE - STAGE0_BASE, e = COMMIT_PAGE - STAGE0_BASE;
    bool ok = memcmp(snap + STAGE0_SIZE, fm_mem + STAGE0_SIZE, a - STAGE0_SIZE) == 0 &&
              memcmp(snap + e, fm_mem + e, FM_BYTES - e) == 0;
    if (!stage0_too) ok = ok && memcmp(snap, fm_mem, STAGE0_SIZE) == 0;
    return ok;
}

static bool has(const char *s) { return strstr(g_reply, s) != NULL; }

// Under the V2 stage 0, M3 is a main image that writes no slot by itself (commit 1's guard), however long it runs
static void nothing_on_its_own(void) {
    unit_v2();
    snapshot();
    m_boot(-1);
    poll_for(60000, 4200, true, true);
    CHECK(fm.writes == 0 && memcmp(snap, fm_mem, sizeof snap) == 0 && !g_left);
    CHECK(loader_mgr_ready());  // :SYSTem:LOADer still goes to the V2 loader
    scpi(":SYSTem:LOADer:SLOTs?");
    CHECK(strstr(g_reply, "STAGE0") != NULL);
    scpi(":SYSTem:LOADer:UPDate");
    CHECK(scpi_err() == SCPI_ERR_EXEC);
    poll_for(10000, 4200, true, true);
    CHECK(fm.writes == 0);
}

static void status_and_commands(void) {
    unit_v2();
    snapshot();
    m_boot(-1);
    poll_for(1000, 4000, false, true);

    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("image=" MIGRATE_MARKER) && has("stage0=known-old") && has("stage0_tag=2"));
    CHECK(has("v2_slotA=20,v2_slotB=20,slotA=0,slotB=0") && has("loader="));
    CHECK(has("ready=yes") && has("last=none") && has("cell_mv=4000") && has("usb=0") && !has("why="));
    char s[48];
    snprintf(s, sizeof s, "blob_crc=%08X", stage0_blobs.crc);
    CHECK(has(s));
    snprintf(s, sizeof s, "blob_ver=%d", STAGE0_VERSION);
    CHECK(has(s));
    snprintf(s, sizeof s, "page_crc=%08X", crc32(0, fm_mem, STAGE0_SIZE));
    CHECK(has(s));
    CHECK(strlen(g_reply) < 400);  // fits the 512-byte reply buffer of every link

    // PAGE?: the page as it is, in an IEEE block
    scpi(":SYSTem:LAYout:MIGRate:PAGE?");
    CHECK(g_reply_len >= 6 + STAGE0_SIZE && memcmp(g_reply, "#42048", 6) == 0);
    CHECK(memcmp(g_reply + 6, fm_mem, STAGE0_SIZE) == 0);

    unsigned long w0 = fm.writes;
    // refusals: nothing written, the reason in `last`
    scpi(":SYSTem:LAYout:MIGRate 12345678");  // the wrong CRC
    CHECK(scpi_err() == SCPI_ERR_ILLEGAL_VALUE);
    scpi(":SYSTem:LAYout:MIGRate");
    CHECK(scpi_err() == SCPI_ERR_MISSING_PARAM);
    scpi(":SYSTem:LAYout:MIGRate ZZZZ");
    CHECK(scpi_err() == SCPI_ERR_MISSING_PARAM);
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("last=confirmation CRC wrong"));
    poll_for(500, 3899, true, true);  // the cell below 3900 mV; USB does not make up for it
    scpi(migrate_cmd());
    CHECK(scpi_err() == SCPI_ERR_EXEC);
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("last=cell below 3900 mV") && has("ready=no") && has("why=cell below 3900 mV"));
    CHECK(fm.writes == w0 && memcmp(snap, fm_mem, sizeof snap) == 0);

    // accepted at 3900 mV: the toast first, the work only at a quiet moment 300 ms on
    poll_for(100, 3900, false, true);
    g_toasts = 0;
    scpi(migrate_cmd());
    CHECK(scpi_err() == 0 && g_toasts == 1 && strcmp(g_toast, "Layout update: do not power off") == 0);
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("last=waiting for a quiet moment"));
    scpi(migrate_cmd());
    CHECK(scpi_err() == SCPI_ERR_EXEC);  // one request at a time
    poll_for(200, 3900, false, true);
    CHECK(fm.writes == w0 && !g_left);  // not yet: the toast gets a frame
    poll_for(1000, 3900, false, false);
    CHECK(fm.writes == w0 && !g_left);  // not at a busy moment
    poll_for(100, 3900, false, true);
    CHECK(g_left == 1 && g_left_base == STAGE0_BASE && g_left_mail == MAILBOX_LOADER);
    CHECK(memcmp(fm_mem, NEW_PAGE, STAGE0_SIZE) == 0 && sim() == OUT_V3_LOADER_A && g_flushes > 0);
    CHECK(v3_slots_valid() && fm.violations == 0 && !fm.armed_stage0 && fm.armed_slot == -1);
    CHECK(outside_untouched(true));
    struct slots v3;
    slots_scan(fm_mem, &v3);
    CHECK(v3.slot[0].version == 5 && v3.slot[1].version == 5);  // the fake blobs' loader
    CHECK(slots_app_ok(fm_mem, NULL));  // M3 stays committed: the V3 loader starts it until an update replaces it

    // M3 under the V3 stage 0: a normal main image (nothing to do, slots current), and the command refused
    snapshot();
    m_boot(-1);
    poll_for(20000, 4000, false, true);
    CHECK(memcmp(snap, fm_mem, sizeof snap) == 0);
    scpi(":SYSTem:LOADer:SLOTs?");
    CHECK(has("CURRENT"));
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("stage0=new") && has("ready=no") && has("why=the page is not a known old stage 0"));
    scpi(migrate_cmd());
    CHECK(scpi_err() == SCPI_ERR_EXEC && memcmp(snap, fm_mem, sizeof snap) == 0);
}

// The cell drops (or the page changes) between the command and the work: refused there, nothing written
static void rechecked_at_the_start(void) {
    unit_v2();
    m_boot(-1);
    poll_for(1000, 4000, false, true);
    snapshot();
    scpi(migrate_cmd());
    CHECK(scpi_err() == 0);
    poll_for(500, 3600, false, true);  // the cell sagged
    CHECK(memcmp(snap, fm_mem, sizeof snap) == 0 && !g_left);
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("last=cell below 3900 mV") && strcmp(g_toast, "Layout update failed") == 0);
    poll_for(100, 4000, false, true);
    scpi(migrate_cmd());  // asked again with a good cell: goes
    CHECK(scpi_err() == 0);
    poll_for(500, 4000, false, true);
    CHECK(g_left == 1 && memcmp(fm_mem, NEW_PAGE, STAGE0_SIZE) == 0);

    // an unknown stage 0 (not a build we carry): refused, both at the command and its status
    unit_v2();
    fm_mem[0x300] ^= 1;
    m_boot(-1);
    snapshot();
    poll_for(1000, 4000, false, true);
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("stage0=unknown") && has("why=the page is not a known old stage 0"));
    scpi(migrate_cmd());
    CHECK(scpi_err() == SCPI_ERR_EXEC && memcmp(snap, fm_mem, sizeof snap) == 0);

    // a V3 slot write that fails (an FMC error on every try): no stage 0 window, rerun later
    unit_v2();
    m_boot(-1);
    poll_for(1000, 4000, false, true);
    for (int i = 0; i < 16; i++) fm.fail_ops[i] = 3 + i;
    snapshot();
    scpi(migrate_cmd());
    CHECK(scpi_err() == 0);
    poll_for(1000, 4000, false, true);
    // V2's A' survives a 3 KB fake loader in slot A (the real 23 KB one erases its header): either boots M3 again
    CHECK(!g_left && memcmp(fm_mem, OLD_PAGE, STAGE0_SIZE) == 0 && (sim() == OUT_V2_APP || sim() == OUT_V2_LOADER_A));
    scpi(":SYSTem:LAYout:MIGRate?");
    CHECK(has("last=loader slot write failed: run it again"));
    memset(fm.fail_ops, 0, sizeof fm.fail_ops);
    scpi(migrate_cmd());
    CHECK(scpi_err() == 0);
    poll_for(1000, 4000, false, true);
    CHECK(g_left == 1 && sim() == OUT_V3_LOADER_A && fm.violations == 0);
}

int main(void) {
    scpi_init("SER", "0.1");
    loader_mgr_register();
    migrate_register(leave);
    nothing_on_its_own();
    status_and_commands();
    rechecked_at_the_start();
    printf("%s\n", fails ? "migrate: FAILED" : "migrate: OK");
    return fails != 0;
}
