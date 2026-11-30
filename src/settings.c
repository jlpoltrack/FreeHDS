#include "settings.h"

#include <stddef.h>
#include <string.h>

#include "board.h"
#include "dataflash.h"
#include "decode_scpi.h"
#include "dflash_report.h"
#include "flash.h"
#include "gd32f303.h"
#include "gen.h"
#include "hw.h"
#include "ilv.h"
#include "layout.h"
#include "log.h"
#include "meter_ui.h"
#include "uart_scpi.h"
#include "meter.h"
#include "powermgr.h"
#include "scope.h"
#include "scope_ui.h"
#include "scpi.h"
#include "settings_import.h"
#include "settings_level.h"
#include "settings_log.h"
#include "spi_hw.h"
#include "tcmeter.h"

#define VERSION 1           // change it whenever struct settings changes: older records then give defaults
#define CHECK_MS 250U       // compare with the stored copy this often
#define QUIET_MS 1000U      // no command line over USB or USART0 for this long before a write
#define RETRY_MS 60000U     // after a failed write
#define BUSY_MAX_MS 3000U   // a ring save still waiting on an erase after this long has failed

// Laid out without padding, so two copies compare with memcmp
struct settings {
    double gen_freq_hz;
    int32_t gen_amp_mv, gen_offset_mv;
    uint32_t dec_baud;       // 0: detect
    int16_t trig_mv;         // of the trigger source: counts (settings_level.h), or mV in older records
    uint16_t meas_on;        // scope_ui.c's panel items, bit = row
    uint8_t boot_mode;       // enum app_mode: the screen last shown
    uint8_t timebase;        // timebase.c's index
    uint8_t ch1_range, ch2_range;  // 0 = 10 mV ... 9 = 10 V per division
    uint8_t ch2_on, trig_source, trig_falling, trig_sweep;
    uint8_t meas_ch, readouts, brightness, dim;
    uint8_t autooff, meter_func, gen_shape, gen_duty;
    uint8_t gen_symmetry, dec_proto, dec_source, trig_ac;  // trig_ac: a spare byte, 0 (DC) before
    int32_t hoff;            // horizontal position in columns at `timebase`; the spare bytes' place, 0 before
    struct ilv_cal ilv;      // this unit's interleave trims: kept over Restore defaults; a 48-byte record reads as zero
    struct tcmeter_cfg tc;   // thermocouple mode (zero = defaults); its MCU offset is this unit's, kept like `ilv`
    uint8_t trend_span;      // the meter's trend span, meterfmt.h METER_SPAN_*; a 120-byte record gets the default
    uint8_t probe[2];        // CH1, CH2: 1 + index of 1X, 10X, 100X, 1000X; 0 (older records) is the default, 10X
    uint8_t spare[5];        // pads the block (8-byte alignment), zero
};
#define SETTINGS_V1_LEN 48U   // the record before `ilv`: same VERSION, same first 48 bytes
#define SETTINGS_V1B_LEN 112U // the record before `tc`: the same first 112 bytes
#define SETTINGS_V1C_LEN 120U // the record before `trend_span`: the same first 120 bytes
_Static_assert(offsetof(struct settings, ilv) == SETTINGS_V1_LEN, "ilv follows the 48-byte record");
_Static_assert(offsetof(struct settings, tc) == SETTINGS_V1B_LEN, "tc follows the 112-byte record");
_Static_assert(offsetof(struct settings, trend_span) == SETTINGS_V1C_LEN, "trend_span follows the 120-byte record");
_Static_assert(sizeof(struct settings) == 128, "struct settings has padding");
_Static_assert(sizeof(struct settings) <= SLOG_MAX, "struct settings too big for a record");

static struct settings defaults, stored, seen;
static uint32_t changed_at, last_check, retry_at, lines_seen, lines_at, busy_since;

#ifdef SETTINGS_IMPORT_V1
// The migration image only: the V1 internal pages, the settings' home before C1, now a frozen copy. The flash policy
// has no write range there (they lie inside loader slot B' in layout V2), so this log is read, never written.
static bool erase(uint32_t addr) {
    board_watchdog_feed();
    bool ok = flash_erase_page(addr);
    board_watchdog_feed();
    return ok;
}
static const struct slog_flash fl_int = {.mem = (const uint8_t *)V1_SETTINGS_BASE, .addr = V1_SETTINGS_BASE,
                                         .page = FLASH_PAGE, .erase = erase, .program = flash_program};
#define FL_INT (&fl_int)
#else
#define FL_INT NULL  // layout V2: no internal copy
#endif
static const struct slog_flash *fl = FL_INT;  // the log in use: the data flash's ring (NULL: nothing is kept)
static struct settings_store store;

static unsigned probe_idx(unsigned factor) { return factor >= 1000 ? 3 : factor >= 100 ? 2 : factor >= 10 ? 1 : 0; }

static void collect(struct settings *s) {
    struct scope_info si;
    struct scope_channel c1, c2;
    struct scope_trigger t;
    scope_info(&si);
    scope_channel(1, &c1);
    scope_channel(2, &c2);
    scope_trigger(&t);
    memset(s, 0, sizeof *s);
    s->boot_mode = (uint8_t)modes_current();
    s->timebase = si.timebase;
    s->ch1_range = c1.range;
    s->ch2_range = c2.range;
    s->ch2_on = c2.on;
    s->trig_source = t.source;
    s->trig_falling = t.falling;
    s->trig_sweep = (uint8_t)t.sweep;
    s->trig_ac = t.ac;
    struct scope_channel src;  // the source's V/div at the tip (the probe is kept apart, `probe[]`)
    scope_channel(t.source, &src);
    s->trig_mv = settings_level_pack(t.level_uv, (long)scope_range_mv(src.range) * src.probe);
    s->hoff = scope_hoff_setting();
    bool readouts;
    scope_ui_prefs(&s->meas_on, &s->meas_ch, &readouts);
    s->readouts = readouts;
    s->brightness = (uint8_t)powermgr_brightness();
    s->dim = (uint8_t)powermgr_dim();
    s->autooff = (uint8_t)powermgr_autooff();
    s->meter_func = (uint8_t)meter_saved_func();
    s->gen_shape = (uint8_t)gen_shape_now();
    s->gen_duty = (uint8_t)gen_duty();
    s->gen_symmetry = (uint8_t)gen_symmetry();
    s->gen_freq_hz = gen_freq();
    s->gen_amp_mv = (int32_t)gen_amplitude_mv();
    s->gen_offset_mv = (int32_t)gen_offset_mv();
    s->dec_proto = (uint8_t)decode_proto();
    s->dec_source = (uint8_t)decode_source();
    s->dec_baud = decode_baud();
    s->ilv = *scope_ilv();
    s->tc = *tcmeter_cfg();
    s->trend_span = meter_ui_trend_span();
    s->probe[0] = (uint8_t)(1 + probe_idx(c1.probe));
    s->probe[1] = (uint8_t)(1 + probe_idx(c2.probe));
}

// The core block (the first 48 bytes): a bad one refuses the record. The later blocks check themselves.
static bool core_valid(const void *block) {
    const struct settings *s = block;
    return s->boot_mode < MODE_COUNT && s->timebase < scope_timebase_count() &&
           s->ch1_range < scope_range_count() && scope_range_settable(s->ch1_range) &&
           scope_range_settable(s->ch2_range) && s->ch2_on <= 1 &&
           (s->trig_source == 1 || (s->trig_source == 2 && s->ch2_on)) && s->trig_falling <= 1 &&
           s->trig_sweep <= SCOPE_SWEEP_SINGLE && s->trig_ac <= 1 && s->hoff >= -250000000 && s->hoff <= 250000000 && settings_level_valid(s->trig_mv) &&
           s->meas_on < (1U << SCOPE_UI_MEAS_ITEMS) && (s->meas_ch == 1 || s->meas_ch == 2) && s->readouts <= 1 &&
           s->brightness >= 1 && s->brightness <= 10 && s->dim < PM_DIM_CHOICES && s->autooff < PM_OFF_CHOICES &&
           s->meter_func < METER_FUNC_COUNT && s->gen_shape <= GEN_PULSE && s->gen_duty >= 1 && s->gen_duty <= 99 &&
           s->gen_symmetry <= 100 && s->gen_freq_hz > 0 && s->gen_freq_hz <= GEN_FREQ_MAX_HZ &&  // NaN fails too
           s->gen_amp_mv >= GEN_AMP_MIN_MV && s->gen_amp_mv <= GEN_AMP_MAX_MV &&
           s->gen_offset_mv >= -GEN_OFFSET_MAX_MV && s->gen_offset_mv <= GEN_OFFSET_MAX_MV &&
           s->dec_proto <= DECODE_SPI && (s->dec_source == 1 || s->dec_source == 2) &&
           (s->dec_baud == 0 || (s->dec_baud >= 50 && s->dec_baud <= 10000000));
}

static bool ilv_block_valid(const void *block) { return ilv_valid(block); }
static bool tc_block_valid(const void *block) { return tcmeter_cfg_valid(block); }

// The record is a run of blocks, each appended by a later build and never changed (AGENTS.md): a record of any
// length gives the blocks it holds whole and the defaults for the rest, and a block that fails its check gives its
// defaults alone. A new field is a new block here, with its own check.
static const struct slog_block blocks[] = {
    {SETTINGS_V1_LEN, core_valid},
    {SETTINGS_V1B_LEN, ilv_block_valid},
    {SETTINGS_V1C_LEN, tc_block_valid},
    {sizeof(struct settings), meterfmt_span_valid},
};

// Each setting through the setter its menu, key or SCPI command uses, only where it differs (an unchanged
// boot writes nothing new to the FPGA): CH2 before its range and the trigger source, the source before its level.
static void apply(const struct settings *s) {
    struct scope_info si;
    struct scope_channel c;
    struct scope_trigger t;
    for (int ch = 1; ch <= 2; ch++) {  // first: the trigger level below is read at the probe's tip
        static const uint16_t factor[4] = {1, 10, 100, 1000};
        unsigned code = s->probe[ch - 1];
        unsigned f = code >= 1 && code <= 4 ? factor[code - 1] : SCOPE_PROBE_DEFAULT;
        scope_channel(ch, &c);
        if (f != c.probe) scope_set_probe(ch, (int)f);
    }
    scope_channel(2, &c);
    if (s->ch2_on != c.on) scope_set_display(2, s->ch2_on);
    scope_channel(1, &c);
    if (s->ch1_range != c.range) scope_set_range_ch(1, s->ch1_range);
    scope_channel(2, &c);
    if (s->ch2_range != c.range) scope_set_range_ch(2, s->ch2_range);
    scope_info(&si);
    if (s->timebase != si.timebase) scope_set_timebase(s->timebase);
    if (s->hoff != scope_hoff_setting()) scope_hoff_restore(s->hoff);  // after the timebase: columns at that one
    scope_trigger(&t);
    if (s->trig_source != t.source) scope_set_source(s->trig_source);
    scope_trigger(&t);
    if (s->trig_falling != t.falling) scope_set_edge(s->trig_falling);
    if (s->trig_ac != t.ac) scope_set_coupling(s->trig_ac);  // before the level: one is kept per coupling
    scope_trigger(&t);
    scope_channel(t.source, &c);
    int64_t uv = settings_level_unpack(s->trig_mv, (long)scope_range_mv(c.range) * c.probe);
    if (uv != t.level_uv) scope_set_trigger_uv(uv);
    if (s->trig_sweep != t.sweep) scope_set_sweep((enum scope_sweep)s->trig_sweep);
    scope_ui_set_prefs(s->meas_on, s->meas_ch, s->readouts);

    powermgr_set_brightness(s->brightness);
    powermgr_set_dim(s->dim);
    powermgr_set_autooff(s->autooff);

    // The meter comes back in its last function, but never in a current one: that puts a shunt across the
    // leads, so DC V instead (AGENTS.md "Never select a current input path unasked"; owner, 2026-11-30).
    enum meter_func f = (enum meter_func)s->meter_func;
    if (meter_is_current(f)) f = METER_DCV;
    meter_set_resume(f);  // taken up when the meter screen is entered (defaults come only from the scope screen)

    // The generator's settings only; its output stays as it is (off at boot)
    gen_set_freq(s->gen_freq_hz);
    gen_set_amplitude(s->gen_amp_mv);  // refused with a fallback record (1 Vpp only)
    gen_set_offset(s->gen_offset_mv);
    gen_set_duty(s->gen_duty);
    gen_set_symmetry(s->gen_symmetry);
    gen_select_shape((enum gen_shape)s->gen_shape);

    decode_set_proto((enum decode_proto)s->dec_proto);
    decode_set_source(s->dec_source);
    decode_set_baud(s->dec_baud);
    if (memcmp(&s->ilv, scope_ilv(), sizeof s->ilv)) scope_set_ilv(&s->ilv);
    tcmeter_set_cfg(&s->tc);
    meter_ui_set_trend_span(s->trend_span);
}

// True when the save is over (written or failed); false when it waits on a running erase (ring only, never with WAIT)
static bool save(const struct settings *s, uint32_t now, bool wait) {
    if (!fl) {  // no data flash: the settings are not kept; count it as saved so nothing is retried
        stored = *s;
        return true;
    }
    bool ring = settings_store_is_ring(store.src);
    bool erases = !ring && slog_write_erases(fl, sizeof *s);
    uint32_t c0 = DWT->CYCCNT;  // counts on through the flash stall, unlike the SysTick
    enum slog_result r;
    if (ring && !wait) r = slog_try_write(fl, VERSION, s, sizeof *s);
    else r = slog_write(fl, VERSION, s, sizeof *s) ? SLOG_OK : SLOG_FAILED;
    if (r == SLOG_BUSY) {
        if (!busy_since) busy_since = now | 1U;
        if (now - busy_since < BUSY_MAX_MS) return false;
        r = SLOG_FAILED;
    }
    busy_since = 0;
    uint32_t us = (DWT->CYCCNT - c0) / (rcu_ck_sys() / 1000000U);
    log_printf("settings: %s %s%s, %lu us", r == SLOG_OK ? "saved to" : "save FAILED to", ring ? "data flash" : "internal",
               erases ? " (page change)" : "", (unsigned long)us);
    if (r == SLOG_OK) stored = *s;
    else retry_at = now + RETRY_MS;
    return true;
}

// The data flash and which log the settings come from (a frame of its own: the boot stack stays short)
static __attribute__((noinline)) void open_store(void) {
    spi_hw_init();
    df_init(&spi_hw_bus);
    enum df_state dfs = df_open();
    const struct df_info *di = df_info();
    log_printf("data flash: %s, jedec %02X%02X%02X, status %02X %02X, sck %lu Hz", df_state_name(dfs), di->jedec[0],
               di->jedec[1], di->jedec[2], di->sr1, di->sr2, (unsigned long)spi_hw_hz());
    settings_pick_store(dfs == DF_READY ? df_ring() : NULL, FL_INT, &store);
    fl = store.log;
    log_printf("settings: from the %s", settings_store_text(store.src));
}

static __attribute__((noinline)) enum app_mode load_settings(enum app_mode boot) {
    collect(&defaults);  // the modules' boot state
    defaults.boot_mode = (uint8_t)boot;
    defaults.meter_func = METER_DCV;
    struct settings s;
    uint8_t raw[SLOG_MAX];
    uint16_t len = 0;
    int taken = fl && slog_read_any(fl, VERSION, raw, sizeof raw, &len)
                    ? slog_merge(&s, &defaults, sizeof s, blocks, (int)(sizeof blocks / sizeof blocks[0]), raw, len)
                    : -1;
    if (taken > 0) {
        if (scope_ilv_foreign(&s.ilv)) {  // made on another unit (a copied flash): not applied, replaced at the next save
            memset(&s.ilv, 0, sizeof s.ilv);
            log_printf("settings: trims of another unit ignored");
        }
        if (len != sizeof s) {
            log_printf("settings: record of %u bytes, %d blocks taken (this build writes %u)", len, taken,
                       (unsigned)sizeof s);
        }
        apply(&s);
        stored = s;
        log_printf("settings: loaded (screen %s)", modes_name((enum app_mode)s.boot_mode));
    } else {
        stored = defaults;  // nothing written until something changes
        log_printf("settings: defaults (no valid record of version %d)", VERSION);
    }
    seen = stored;
    lines_seen = scpi_lines() + uart_scpi_lines();
    changed_at = lines_at = board_millis();
    return (enum app_mode)stored.boot_mode;
}

enum app_mode settings_init(enum app_mode boot) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;  // the cycle counter for save()'s timing
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    open_store();
    return load_settings(boot);
}

void settings_poll(uint32_t now, bool quiet) {
    if (settings_store_is_ring(store.src)) df_busy();  // sees an erase end at once: DFLASH? shows its time
    uint32_t lines = scpi_lines() + uart_scpi_lines();
    if (lines != lines_seen) {
        lines_seen = lines;
        lines_at = now;
    }
    if (now - last_check < CHECK_MS) return;
    last_check = now;
    struct settings cur;
    collect(&cur);
    if (memcmp(&cur, &seen, sizeof cur)) {
        seen = cur;
        changed_at = now;
    }
    if (!memcmp(&cur, &stored, sizeof cur) || now - changed_at < SETTINGS_SAVE_MS || !quiet ||
        now - lines_at < QUIET_MS || (int32_t)(now - retry_at) < 0) {
        return;
    }
    save(&cur, now, false);
}

void settings_flush(void) {
    struct settings cur;
    collect(&cur);
    if (memcmp(&cur, &stored, sizeof cur)) save(&cur, board_millis(), true);
}

void settings_defaults(void) {
    if (gen_is_on()) gen_output(false);  // the default state, as at boot
    defaults.ilv = *scope_ilv();         // the unit's trims are not a user setting
    defaults.tc.mcu_offset_c100 = tcmeter_cfg()->mcu_offset_c100;  // nor is its temperature sensor's offset
    apply(&defaults);
    struct settings cur;
    collect(&cur);
    log_printf("settings: defaults restored");
    save(&cur, board_millis(), true);
    seen = cur;
}

size_t settings_dflash_report(char *buf, size_t cap) {
    return dflash_report(buf, cap, settings_store_text(store.src), FL_INT, spi_hw_hz());
}

bool settings_import_done(void) { return settings_store_import_done(store.src); }
