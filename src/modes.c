// Stock's switch (:MODe handler 0801C3A8, mode byte 20001C70: 0 OSC, 1 AG, 2 DMM), per screen:
// - OSC: acquisition back on (0801050C(0)), USART1 RX interrupt off.
// - DMM: RX interrupt on; U15 started (reg 0xAA bit 0, 500 ms, EE, volts: 08019C08(1)) only if its 300 s
//   keep-alive 200003C0 ran out (then reloaded, 0803F5C4), else left running; acquisition stopped (0801050C(1)).
// - AG: RX interrupt off, acquisition stopped (0801050C(1)); PB9 high, so the Play/Pause light is off.
// Outside DMM stock's loop clears 0xAA bit 0 once the keep-alive is over (08035A78). The generator output is
// left as it is by every switch. Details and our differences: docs/internals.md "Mode switching versus stock".
#include "modes.h"

#include "autoset.h"
#include "selfcal.h"
#include "board.h"
#include "decode_scpi.h"
#include "deepread.h"
#include "gen.h"
#include "gen_ui.h"
#include "keys.h"
#include "log.h"
#include "meter.h"
#include "meter_ui.h"
#include "scope.h"
#include "scope_ui.h"
#include "scpi.h"
#include "scrpng.h"
#include "shots.h"
#include "uart_scpi.h"
#include "usb.h"
#include "debug_scpi.h"

#define SCOPE_POLL_MS 20U  // about stock's main-loop pass, which reads 0x3E and 0x3C once

static enum app_mode mode;
static bool scope_wish = true;  // run state to return to (scope_init leaves it running)
static bool led_on;
static const char *ver;
static uint32_t last_poll, frames;

// The meter's trend lives in the record buffer, at its end (long replies are built from its start): deep
// reads and decodes are refused while the meter screen is up (decode_scpi_gate), so neither holds its own.
_Static_assert(sizeof(struct meter_trend) + 8U <= DEEP_LEN, "the meter trend must fit in the record buffer");
static struct meter_trend *meter_trend_storage(void) {
    uintptr_t end = (uintptr_t)(deep_buffer() + DEEP_LEN);
    return (struct meter_trend *)((end - sizeof(struct meter_trend)) & ~(uintptr_t)7U);
}

static void run_led(bool on) {  // PB9, lit while low (board.c)
    if (on != led_on) board_run_led(on);
    led_on = on;
}

static bool scope_running(void) {
    struct scope_info si;
    scope_info(&si);
    return si.running;
}

static void leave(enum app_mode m) {
    switch (m) {
    case MODE_SCOPE:
        autoset_cancel();  // its measurements would stop with this screen
        selfcal_cancel();
        scope_wish = scope_running();
        if (scope_wish) scope_run(false);  // stock stops the acquisition for the other screens
        run_led(false);
        break;
    case MODE_METER: meter_suspend(); break;
    default: break;
    }
}

static void enter(enum app_mode m, uint32_t now) {
    switch (m) {
    case MODE_SCOPE:
        scope_resume(scope_wish || scope_running());  // a sweep set over SCPI meanwhile also started it
        scope_ui_init(ver);  // palette, frame and a full redraw
        break;
    case MODE_METER:
        meter_resume();
        meter_ui_enter(meter_trend_storage(), now);
        break;
    case MODE_GEN: gen_ui_enter(); break;
    default: break;
    }
}

bool modes_set(enum app_mode m, uint32_t now) {
    if (m >= MODE_COUNT) return false;
    if (m == mode) return true;
    log_printf("mode %s -> %s", modes_name(mode), modes_name(m));
    leave(mode);
    mode = m;
    enter(m, now);
    return true;
}

void modes_init(enum app_mode boot, const char *version) {
    ver = version;
    meter_init(false);  // volts, U15 off: started when the meter screen is entered
    mode = MODE_SCOPE;  // scope_init left the acquisition running
    board_run_led_init(true);
    led_on = true;
    scope_ui_init(ver);
    if (boot != MODE_SCOPE) modes_set(boot, board_millis());
}

void modes_poll(uint32_t now) {
    meter_poll();  // also in the other modes: U15's keep-alive
    scope_relay_poll();  // and the attenuator pulse's end (stock's loop does it in every screen)
    if (mode == MODE_SCOPE) {
        if (now - last_poll >= SCOPE_POLL_MS) {
            scope_poll();
            last_poll = now;
        }
        run_led(scope_running());  // follows a Single capture that stopped by itself, keys and SCPI
    }
}

bool modes_draw(uint32_t now) {
    bool sent = mode == MODE_SCOPE ? scope_ui_poll(now) : mode == MODE_METER ? meter_ui_poll(now) : gen_ui_poll(now);
    if (sent) frames++;
    return sent;
}

static void toast_shots(uint32_t now) {  // why a save did not start: Busy, No data flash
    char m[24];
    if (shots_take_message(m, sizeof m)) modes_toast(m, now);
}

void modes_key(int key, uint32_t now) {
    if (key == KEY_MODE) {
        modes_set((enum app_mode)((mode + 1) % MODE_COUNT), now);
        return;
    }
    if (key == KEY_SAVE) {  // a screenshot of whatever is shown, menus and prompts included
        // It works in the record buffer: not while a reply or a screen read-back uses it, nor a Self calibration
        if (usb_tx_busy() || uart_scpi_busy() || debug_screen_busy() || selfcal_active()) modes_toast("Busy", now);
        else if (!shots_request(modes_name(mode), now)) toast_shots(now);
        return;
    }
    switch (mode) {
    case MODE_SCOPE: scope_ui_key(key, now); break;
    case MODE_METER: meter_ui_key(key, now); break;
    default: gen_ui_key(key, now); break;
    }
}

void modes_key_hold(int key, uint32_t now) {
    if (mode == MODE_SCOPE) scope_ui_hold(key, now);
    else if (mode == MODE_METER) meter_ui_hold(key, now);
}

void modes_key_repeat(int key, unsigned n, uint32_t now) {
    if (mode == MODE_SCOPE) scope_ui_repeat(key, n, now);
    else if (mode == MODE_GEN) gen_ui_repeat(key, now);
}

void modes_toast(const char *text, uint32_t now) {
    if (mode == MODE_SCOPE) scope_ui_toast(text, now);
    else if (mode == MODE_METER) meter_ui_toast(text, now);
    else gen_ui_toast(text, now);
}

enum app_mode modes_current(void) { return mode; }
uint32_t modes_frames(void) { return frames; }
bool modes_run_led(void) { return led_on; }

const char *modes_name(enum app_mode m) {
    static const char *const names[] = {"OSC", "DMM", "AG"};
    return m < MODE_COUNT ? names[m] : "?";
}

void modes_scope_run(bool run) {
    if (mode == MODE_SCOPE) scope_run(run);
    else scope_wish = run;
}

bool modes_scope_running(void) { return mode == MODE_SCOPE ? scope_running() : scope_wish || scope_running(); }

// ---- SCPI ----

static const char *mode_get(void) { return modes_name(mode); }

static int mode_set(const char *params) {
    static const char *const names[] = {"OSC", "DMM", "AG", NULL};
    int c = scpi_param_choice(params, names);
    if (c < 0) return SCPI_ERR_ILLEGAL_VALUE;
    modes_set((enum app_mode)c, board_millis());
    return SCPI_OK;
}

static int run_set(const scpi_req_t *req) {
    static const char *const choices[] = {"RUN", "STOP", NULL};
    int c = scpi_param_choice(req->params, choices);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    modes_scope_run(c == 0);
    return SCPI_OK;
}

static int run_query(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, modes_scope_running() ? "RUN" : "STOP");
    return SCPI_OK;
}

static int gen_set(const scpi_req_t *req) {
    bool on;
    if (!scpi_param_bool(req->params, &on)) return req->params[0] ? SCPI_ERR_DATA_TYPE : SCPI_ERR_MISSING_PARAM;
    gen_output(on);
    return SCPI_OK;
}

static int gen_query(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, gen_is_on() ? "ON" : "OFF");
    return SCPI_OK;
}

// Not while a USART0 reply is still read out of the record buffer; bytes already in the TX ring don't matter, and a line that
// follows another at once would answer -200 on them (the USB side checks usb_tx_busy() itself)
static bool decode_allowed(void) { return mode == MODE_SCOPE && !uart_scpi_replying() && !selfcal_active() && !shots_busy() && !scrpng_active(); }

static const scpi_cmd_t cmds[] = {
    {":RUNNing", run_set, run_query, NULL},
    {":CHANnel", gen_set, gen_query, NULL},
};

void modes_scpi_register(void) {
    scpi_mode_hooks(mode_get, mode_set);
    SCPI_REGISTER(cmds);
    decode_scpi_gate(decode_allowed);
}
