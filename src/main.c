// Image 1's boot, then the scope (scope.c, scope_ui.c), the meter (meter.c, meter_ui.c) and the generator
// screen (gen_ui.c) in one image; modes.c switches between them with the Mode key or :MODe.
#include <stddef.h>
#include <stdint.h>

#include "battery.h"
#include "board.h"
#include "fpga.h"
#include "gen.h"
#include "hw.h"
#include "keys.h"
#include "lcd.h"
#include "log.h"
#include "power_ui.h"
#include "meter.h"
#include "meter_scpi.h"
#include "meter_ui.h"
#include "modes.h"
#include "osc_scpi.h"
#include "scope.h"
#include "scope_ui.h"
#include "scpi.h"
#include "usb.h"

#ifndef BOOT_MODE  // the screen shown first: stock boots into its saved mode, ours is the scope
#define BOOT_MODE MODE_SCOPE  // cmake -DBOOT_MODE=MODE_METER (or MODE_GEN) for another
#endif
#define IMAGE_MERGED 4U  // status.image: one image with all three screens (was 2 meter, 3 scope)

#define POWER_OFF_MS 1000U

// Read over SWD to see the image running; pinned at 0x20000004 by ld/app.ld (check build/app.map).
struct status {
    uint32_t magic;  // 0x4F53434D "OSCM" once main has started
    uint32_t loops;
    uint32_t millis;
    uint32_t sysclk;
    uint32_t fpga_ready;  // 1 if reg 0x49 read 1 before the timeout
    uint32_t key_code;    // last non-idle code
    uint32_t key_count;   // presses seen
    uint32_t meter_frames;  // validated U15 frames
    uint32_t meter_bad;     // broken frames (marker seen, rest wrong)
    uint32_t meter_acks;    // 0xBB/0xEE bytes between frames; last one in meter_ack
    uint32_t meter_target;  // enum meter_func asked for
    uint32_t meter_link;    // enum meter_link: 0 starting, 1 ok, 2 heartbeat stalled, 3 down
    uint8_t meter_frame[12];  // bytes 1-9 of the latest frame (after "66 20"), then ack, last sent, busy
    uint32_t inject_key;      // +0x3C: a debugger writes a key number 1-18; main presses it once and clears it
    uint32_t image;           // +0x40: 2 meter, 3 scope (bring-up images); 4 all three screens (IMAGE_MERGED)
    uint32_t scope_state;     // +0x44: enum scope_state, 0 stop, 1 auto, 2 trig (from the 0x3E/0x3C reads)
    uint32_t scope_regs;      // +0x48: last 0x3E read (low half), last 0x3C read (high half)
    uint32_t scope_polls;     // +0x4C: status reads so far
    uint32_t scope_trig_polls;  // +0x50: of those, with 0x3C nonzero
    uint32_t scope_minmax;    // +0x54: reg 0x62 CH1 max (low half), 0x63 min (high half), counts
    uint32_t scope_setting;   // +0x58: timebase index (0 5us ... 4 1ms, 5 10ms) | CH1 range << 8 | running << 16
    uint32_t scope_fallbacks;  // +0x5C: SCOPE_FB_* bits
    uint32_t frames;           // +0x60: LCD frames sent
    uint32_t trace_addr;       // +0x64: scope.c's write trace, (reg << 16) | value per word
    uint32_t trace_count;      // +0x68: words in it
    uint32_t readouts;         // +0x6C: screen readouts (:DATa:WAVe:SCReen:CHn?) done
    uint32_t readout_timeouts;  // +0x70: of those requested, given up waiting for reg 0x3B
    uint32_t readout_wait_ms;   // +0x74: the last one's wait for 0x3B
    uint32_t trigger;           // +0x78: source (1, 2) | falling << 8 | sweep << 16 (0 auto, 1 normal, 2 single)
    int32_t trigger_mv;         // +0x7C: level of the source channel
    uint32_t channels;          // +0x80: bit 0 CH1 on, bit 1 CH2 on | CH2 range << 8
    uint32_t run_led;           // +0x84: 1 while PB9 is driven low (light on, running)
    uint32_t flush_us;          // +0x88: image 3: the last frame's lcd_flush, microseconds
    uint32_t ui_state;          // +0x8C: image 3: menu depth | editing << 7 | selected item id << 16; 0 closed
    int32_t battery_raw;        // +0x90: averaged PC5 counts, -1 unknown
    int32_t battery_mv;         // +0x94: cell voltage (raised ~0.1 V while charging), -1 unknown
    uint32_t mode;              // +0x98: enum app_mode, 0 scope, 1 meter, 2 generator
    uint32_t mode_switches;     // +0x9C: screen switches since boot (Mode key or :MODe)
};
_Static_assert(offsetof(struct status, inject_key) == 0x3C, "inject_key moved: tools write 0x20000040");
_Static_assert(offsetof(struct status, trace_count) == 0x68, "status layout changed");
_Static_assert(offsetof(struct status, run_led) == 0x84, "status layout changed");
_Static_assert(offsetof(struct status, ui_state) == 0x8C, "status layout changed");
_Static_assert(offsetof(struct status, battery_mv) == 0x94, "status layout changed");
_Static_assert(offsetof(struct status, mode_switches) == 0x9C, "status layout changed");
volatile struct status status;

// ---- Meter ----

static void meter_update_status(void) {
    struct meter_reading r;
    struct meter_stats st;
    meter_stats(&st);
    status.meter_frames = st.frames;
    status.meter_bad = st.bad;
    status.meter_acks = st.acks;
    status.meter_target = meter_target();
    status.meter_link = meter_link();
    if (meter_latest(&r)) {
        for (int i = 0; i < METER_FRAME_LEN; i++) status.meter_frame[i] = r.raw[i];
    }
    status.meter_frame[9] = st.last_ack;
    status.meter_frame[10] = st.last_sent;
    status.meter_frame[11] = meter_busy();
}

// ---- Oscilloscope (screen and keys in scope_ui.c) ----

static void scope_update_status(void) {
    struct scope_info si;
    scope_info(&si);
    status.scope_state = si.state;
    status.scope_regs = si.r3e | ((uint32_t)si.r3c << 16);
    status.scope_polls = si.polls;
    status.scope_trig_polls = si.trig_polls;
    status.scope_minmax = (uint16_t)si.max | ((uint32_t)(uint16_t)si.min << 16);
    status.scope_setting = si.timebase | ((uint32_t)si.range << 8) | ((uint32_t)si.running << 16);
    status.scope_fallbacks = si.fallbacks;
    status.readouts = si.readouts;
    status.readout_timeouts = si.readout_timeouts;
    status.readout_wait_ms = si.readout_wait_ms;
    uint32_t n;
    scope_trace(&n);
    status.trace_count = n;
    struct scope_trigger t;
    struct scope_channel c1, c2;
    scope_trigger(&t);
    scope_channel(1, &c1);
    scope_channel(2, &c2);
    status.trigger = t.source | ((uint32_t)t.falling << 8) | ((uint32_t)t.sweep << 16);
    status.trigger_mv = t.level_mv;
    status.channels = (c1.on ? 1U : 0U) | (c2.on ? 2U : 0U) | ((uint32_t)c2.range << 8);
    status.flush_us = scope_ui_flush_us();
    status.ui_state = scope_ui_state();
}

static void scope_log(void) {
    struct scope_info si;
    scope_info(&si);
    log_printf("scope %s (%s) %s CH1 %s: 3E=%04X 3C=%04X max %d min %d polls %lu trig %lu frames %lu",
               scope_state_name(si.state), si.running ? "run" : "stop", scope_timebase_name(), scope_vdiv_name(),
               si.r3e, si.r3c, si.max, si.min, si.polls, si.trig_polls, status.frames);
}

// ---- SCPI over USB (stock's command names, so Tools-Bench hds25s.py works) ----

#define VERSION "0.5"

// Every command set in every mode, as stock's table; meter changes are refused off the meter screen (meter.c)
static void usb_start(void) {
    scpi_init(usb_serial(), VERSION);
    modes_scpi_register();  // :MODe, :RUNNing, :CHANnel
    osc_scpi_register(VERSION);
    meter_scpi_register();
    log_printf("usb %s, serial %s", usb_init() ? "started" : "NOT started (clock check)", usb_serial());
}

// ---- Shared ----

static void on_key(int key, uint32_t now) { modes_key(key, now); }

// Reset flags as the bootloader left them (it doesn't clear them, likely); cleared so the next boot shows its own.
static void log_reset_cause(void) {
    uint32_t r = RCU_RSTSCK;
    log_printf("reset flags 0x%08lX:%s%s%s%s%s%s", r, r & RCU_RSTSCK_PORRSTF ? " power" : "",
               r & RCU_RSTSCK_EPRSTF ? " pin" : "", r & RCU_RSTSCK_SWRSTF ? " software" : "",
               r & RCU_RSTSCK_FWDGTRSTF ? " watchdog" : "", r & RCU_RSTSCK_WWDGTRSTF ? " window-watchdog" : "",
               r & RCU_RSTSCK_LPRSTF ? " low-power" : "");
    RCU_RSTSCK |= RCU_RSTSCK_RSTFC;
}

int main(void) {
    board_power_hold();
    board_watchdog_feed();
    log_init();  // early: the bridge sleeps while the scope's TX line is low
    keys_init();
    board_tick_start();
    status.magic = 0x4F53434DU;
    status.image = IMAGE_MERGED;
    status.sysclk = rcu_ck_sys();
    log_printf("OpenScopemeter %s (scope, meter, generator), boot mode %s, sysclk %lu Hz, apb1 %lu Hz", VERSION,
               modes_name(BOOT_MODE), status.sysclk, rcu_ck_apb1());
    log_reset_cause();
    battery_init();
    status.battery_raw = status.battery_mv = -1;

    fpga_bus_init();
    uint32_t t0 = board_millis();
    status.fpga_ready = fpga_wait_ready(3000U);
    log_printf("fpga %s after %lu ms", status.fpga_ready ? "ready" : "NOT ready", board_millis() - t0);
    lcd_init();
    log_printf("lcd up");
    scope_init();  // the scope's setup at every boot, as stock's (boot_check); running in Auto
    gen_init();
    uint32_t n;
    status.trace_addr = (uint32_t)(uintptr_t)scope_trace(&n);
    status.trace_count = n;
    usb_start();
    modes_init(BOOT_MODE, VERSION);  // after usb_start: the screen shows the USB state
    status.mode = modes_current();

    uint32_t last_draw = 0, last_log = 0;
    int power_armed = 0;
    uint16_t prev = KEYS_IDLE;
    for (;;) {
        board_watchdog_feed();
        usb_poll();
        uint32_t now = board_millis();
        status.loops++;
        status.millis = now;
        battery_poll(now);
        status.battery_raw = battery_raw();
        status.battery_mv = battery_mv();
        modes_poll(now);  // U15, the scope's status reads and the run light

        uint16_t code = keys_code();
        if (code != prev && code != KEYS_IDLE) {  // a new press
            int key = keys_number(code);
            status.key_count++;
            status.key_code = code;
            log_printf("key %d code 0x%03X", key, code);
            on_key(key, now);
        }
        prev = code;
        if (status.inject_key >= 1U && status.inject_key <= 18U) {  // a press from SWD, for unattended tests
            int key = (int)status.inject_key;
            status.inject_key = 0;
            log_printf("key %d injected over SWD", key);
            on_key(key, now);
        }

        if (!power_ui_shown() && modes_draw(now)) status.frames++;  // shown screen, on change, <= 10 Hz; not under the power box
        enum app_mode m = modes_current();
        if (status.mode != m) {  // by key or :MODe
            status.mode = m;
            status.mode_switches++;
        }
        status.run_led = modes_run_led();
        if (now - last_draw >= 200U) {
            if (m == MODE_SCOPE) scope_update_status();
            meter_update_status();  // link counters in every mode
            last_draw = now;
        }
        if (now - last_log >= 1000U) {
            if (m == MODE_SCOPE) scope_log();
            else if (m == MODE_METER) meter_ui_log();
            last_log = now;
        }

        // The key that switched the scope on may still be down: arm power-off only after a release.
        bool key = board_power_key();
        if (!key) power_armed = 1;
        if (power_ui_poll(key && power_armed, now, POWER_OFF_MS)) {
            log_printf("power off");  // only read if a poll lands before the rail drops
            power_ui_final();
            board_power_off();
        }
    }
}
