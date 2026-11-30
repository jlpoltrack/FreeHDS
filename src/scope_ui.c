#include "scope_ui.h"

#include <string.h>

#include "autoset.h"
#include "battery.h"
#include "board.h"
#include "decode_scpi.h"
#include "gd32f303.h"
#include "gen.h"
#include "hw.h"
#include "keys.h"
#include "lcd.h"
#include "log.h"
#include "oscfmt.h"
#include "powermgr.h"
#include "scope.h"
#include "scope_keys.h"
#include "selfcal.h"
#include "settings.h"
#include "ui/menu_scope.h"
#include "ui/scope_screen.h"
#include "usb.h"

#define DRAW_MS 100U     // at most 10 frames a second
#define CHECK_MS 20U     // look for changes this often (about scope_poll's rate)
#define MEAS_MS 500U     // measurement panel refresh
#define TOAST_MS 1500U
#define DECODE_MS 500U   // a decode capture this often while a protocol is chosen (each stops acquisition briefly)
#define LIST_X0 80       // running: decoded frames listed from here (columns), after the tag,
#define LIST_PITCH 23    // one box per frame,
#define LIST_W 21        // wide enough for "4F" or "50W"
#define COUNTS_PER_DIV 25

static ui_menu_t menu;
static ui_scope_view_t view;
static uint64_t shown;  // gfx_view_hash of the view last drawn
static bool force = true;
static uint32_t last_draw, last_check, last_meas, last_decode, toast_until, flush_us, cycles_per_us;
static bool timed, dec_running = true;
static const char *about_text;
static char about_buf[64];
static bool confirm;  // the message box asks Restore defaults: F1 does it, any other key cancels
static const char defaults_text[] = "All settings go back to their\nfactory values; the generator\noutput turns off.";

// Self calibration (System > Self calibration): prompts and results in the message box, the run in the progress box
enum sc_ui { SCU_NONE, SCU_ASK_ZERO, SCU_ASK_IMAGE, SCU_ASK_RESET, SCU_TEXT };
static enum sc_ui scu;
static bool scu_ui_run;  // the run was started from the menu: it goes on to the next step and shows the results
static char sc_text[420];
static const ui_key_t keys_zero[4] = {{"Start", "Zero", 0, true}, {"Skip", "Step 1", 0, true}, {0}, {"Back", "Quit", 0, true}};
static const ui_key_t keys_image[4] = {{"Start", "Image", 0, true}, {"Skip", "Step 2", 0, true}, {0}, {"Back", "Quit", 0, true}};
static const ui_key_t keys_reset[4] = {{"Reset", "Trims", UI_RED, true}, {0}, {0}, {"Dialog", "Cancel", 0, true}};
static const char zero_text[] = "Disconnect both inputs. No cable\nfrom Gen Out (its off level is\nnot 0 V). Best: a 50 ohm\nterminator on each BNC, or each\nprobe tip on its ground clip.";
static const char image_text[] = "Connect Gen Out to CH1 with a\nBNC cable (a 50 ohm feed-\nthrough on the cable is fine).";
static const char reset_text[] = "The zero and image trims go\nback to zero (stock's values).";

// Settings kept here: what the panel measures, and the screen (brightness, dim, auto-off: powermgr.c)
static uint8_t meas_ch = 1;
static uint16_t meas_on = 1U << 0 | 1U << 2 | 1U << 3 | 1U << 4;  // Freq, Pk-pk, Max, Min (bit = row in MEAS)
static bool readouts = true;

static const struct {
    uint16_t id;
    const char *name;
    enum oscfmt_item item;
    const char *unit;
} MEAS[] = {
    {UI_MEAS_FREQ, "Freq", OSCFMT_FREQ, "Hz"},   {UI_MEAS_PERIOD, "Period", OSCFMT_PERIOD, "s"},
    {UI_MEAS_PKPK, "Pk-pk", OSCFMT_PKPK, "V"},   {UI_MEAS_MAX, "Max", OSCFMT_MAX, "V"},
    {UI_MEAS_MIN, "Min", OSCFMT_MIN, "V"},       {UI_MEAS_MEAN, "Mean", OSCFMT_AVERAGE, "V"},
    {UI_MEAS_RMS, "RMS", OSCFMT_RMS, "V"},       {UI_MEAS_RISE, "Rise", OSCFMT_RTIME, "s"},
    {UI_MEAS_FALL, "Fall", OSCFMT_FTIME, "s"},
};
#define MEAS_N (sizeof MEAS / sizeof MEAS[0])
_Static_assert(MEAS_N == SCOPE_UI_MEAS_ITEMS, "settings.c checks the panel's bits against SCOPE_UI_MEAS_ITEMS");
static char meas_text[MEAS_N][14];

void scope_ui_prefs(uint16_t *on, uint8_t *ch, bool *shown_panel) {
    *on = meas_on;
    *ch = meas_ch;
    *shown_panel = readouts;
}

void scope_ui_set_prefs(uint16_t on, uint8_t ch, bool shown_panel) {
    meas_on = (uint16_t)(on & ((1U << MEAS_N) - 1U));
    meas_ch = ch == 2 ? 2 : 1;
    readouts = shown_panel;
    last_meas = 0;
    force = true;
}

static int meas_row(uint16_t id) {
    for (unsigned i = 0; i < MEAS_N; i++) {
        if (MEAS[i].id == id) return (int)i;
    }
    return -1;
}


// ---- channels ----

static int level_counts(const struct scope_trigger *t, const struct scope_channel *src) {
    long long uv = sk_tip_mv(src) * 1000LL;  // a division, in microvolts
    long long n = t->level_uv * COUNTS_PER_DIV;
    return (int)((n + (n < 0 ? -uv / 2 : uv / 2)) / uv);
}

// ---- toasts ----

static void toast(const char *a, const char *b, uint32_t now) {
    size_t n = 0;
    for (const char *s = a; s && *s && n + 1 < sizeof view.toast; s++) view.toast[n++] = *s;
    for (const char *s = b; s && *s && n + 1 < sizeof view.toast; s++) view.toast[n++] = *s;
    view.toast[n] = 0;
    toast_until = now + TOAST_MS;
    force = true;
}

static const char *level_text(char *buf, int64_t uv) { return ui_fmt_si_short(buf, (float)uv / 1e6f, "V"); }

// ---- menu ops ----

static int ch_of(uint16_t id) { return id >= UI_CH2_ON && id <= UI_CH2_BWLIMIT ? 2 : 1; }

static int32_t op_get(uint16_t id) {
    struct scope_channel c;
    struct scope_trigger t;
    struct scope_info si;
    scope_channel(ch_of(id), &c);
    scope_trigger(&t);
    scope_info(&si);
    int row = meas_row(id);
    if (row >= 0) return (meas_on >> row) & 1U;
    switch (id) {
    case UI_CH1_ON: case UI_CH2_ON: return c.on;
    case UI_CH1_VDIV: case UI_CH2_VDIV: return c.range + 3 * sk_probe_idx(&c);  // the name at the probe tip
    case UI_CH1_PROBE: case UI_CH2_PROBE: return sk_probe_idx(&c);
    case UI_CH1_POS: case UI_CH2_POS: return c.pos * 4;  // hundredths of a division
    case UI_DISP_CURSORS: return sk_cursors()->on;
    case UI_TB_SCALE: return si.timebase;  // menu row = scope.c's index (test_timebase checks the lists)
    case UI_TB_POS: {  // hundredths of a division, within the editor's range
        int32_t h = scope_hoff();
        return h > 250000 ? 1000000 : h < -250000 ? -1000000 : h * 4;
    }
    case UI_TRIG_SOURCE: return t.source - 1;
    case UI_TRIG_EDGE: return t.falling;
    case UI_TRIG_LEVEL: return t.level_mv;
    case UI_TRIG_SWEEP: return t.sweep;
    case UI_TRIG_COUPLING: return t.ac;  // ui_coupling_names: DC, AC
    case UI_ACQ_DEPTH: return 1;  // 8K
    case UI_MEAS_SOURCE: return meas_ch - 1;
    case UI_DISP_READOUTS: return readouts;
    case UI_SYS_BRIGHTNESS: return powermgr_brightness();
    case UI_SYS_DIM: return powermgr_dim();
    case UI_SYS_AUTOOFF: return powermgr_autooff();
    case UI_SYS_POWERKEY: return 10;  // 1.0 s, main.c's POWER_OFF_MS
    case UI_GEN_OUTPUT: return gen_is_on();
    case UI_GEN_SHAPE: return (int32_t)gen_shape_now();  // menu order: sine, square, ramp (pulse not yet)
    case UI_GEN_FREQ: return (int32_t)(gen_freq() + 0.5);
    case UI_GEN_AMP: return (int32_t)gen_amplitude_mv();
    case UI_GEN_OFFSET: return (int32_t)gen_offset_mv();
    case UI_DEC_PROTO: return decode_proto();
    case UI_DEC_SOURCE: return decode_source() - 1;
    case UI_DEC_BAUD:
        for (int i = 0; i < UI_BAUD_N; i++) {
            if (ui_baud_rates[i] == (long)decode_baud()) return i;
        }
        return 0;  // a rate set over SCPI that the list lacks: shown as Auto
    default: return 0;
    }
}

static void op_set(uint16_t id, int32_t v) {
    int row = meas_row(id);
    if (row >= 0) {
        meas_on = (uint16_t)(v ? meas_on | 1U << row : meas_on & ~(1U << row));
        last_meas = 0;  // refresh the panel now
        return;
    }
    switch (id) {
    case UI_CH2_ON: scope_set_display(2, v != 0); break;
    case UI_CH1_VDIV: case UI_CH2_VDIV: {
        struct scope_channel c;
        scope_channel(ch_of(id), &c);
        sk_range_to(ch_of(id), (int)v - 3 * sk_probe_idx(&c));
        break;
    }
    case UI_CH1_PROBE: case UI_CH2_PROBE: scope_set_probe(ch_of(id), v == 3 ? 1000 : v == 2 ? 100 : v == 1 ? 10 : 1); break;
    case UI_CH1_POS: case UI_CH2_POS: scope_set_pos(ch_of(id), (int)((v + (v < 0 ? -2 : 2)) / 4)); break;
    case UI_DISP_CURSORS: sk_cursors_set(v != 0); break;  // on: the arrows move them
    case UI_TB_SCALE: scope_set_timebase((unsigned)v); break;
    case UI_TB_POS: scope_set_hoff((int32_t)((v + (v < 0 ? -2 : 2)) / 4)); break;  // 0.04 div per column
    case UI_TRIG_SOURCE: scope_set_source((int)v + 1); break;
    case UI_TRIG_EDGE: scope_set_edge(v != 0); break;
    case UI_TRIG_LEVEL: scope_set_trigger_mv((int)v); break;
    case UI_TRIG_SWEEP: scope_set_sweep((enum scope_sweep)v); break;
    case UI_TRIG_COUPLING: scope_set_coupling(v != 0); break;
    case UI_MEAS_SOURCE: meas_ch = (uint8_t)(v + 1); last_meas = 0; break;
    case UI_DISP_READOUTS: readouts = v != 0; break;
    case UI_SYS_BRIGHTNESS: powermgr_set_brightness((int)v); break;
    case UI_SYS_DIM: powermgr_set_dim((int)v); break;
    case UI_SYS_AUTOOFF: powermgr_set_autooff((int)v); break;
    case UI_GEN_OUTPUT: gen_output(v != 0); break;
    case UI_GEN_SHAPE:
        if (v >= GEN_SINE && v <= GEN_PULSE) gen_shape((enum gen_shape)v);  // turns the output on, as stock
        break;
    case UI_GEN_FREQ: gen_set_freq(gen_freq_clamp((double)v)); break;
    case UI_GEN_AMP: gen_set_amplitude(v); break;
    case UI_GEN_OFFSET: gen_set_offset(v); break;
    case UI_DEC_PROTO: decode_set_proto((enum decode_proto)v); last_decode = 0; break;
    case UI_DEC_SOURCE: decode_set_source((int)v + 1); last_decode = 0; break;
    case UI_DEC_BAUD: decode_set_baud((uint32_t)ui_baud_rates[v]); last_decode = 0; break;
    default: break;
    }
}

static void auto_toggle(uint32_t now);
static void sc_ask_zero(void);
static void sc_show_results(void);
static void sc_reset_ask(void);

static void op_action(uint16_t id) {
    char buf[32];
    if (id == UI_AN_AUTOSET) {
        menu.depth = 0;
        auto_toggle(board_millis());
    } else if (id == UI_AN_HOME || id == UI_AN_LEVEL50) {  // the same as the F2 and F3 holds; the menu closes
        if (id == UI_AN_HOME) sk_home_view(buf, sizeof buf);
        else sk_level_50(buf, sizeof buf);
        menu.depth = 0;
        toast(buf, "", board_millis());
    } else if (id == UI_SYS_ABOUT) {
        view.msg_title = "About";
        about_text = about_buf;
        confirm = false;
        force = true;
    } else if (id == UI_SYS_SELFCAL || id == UI_SYS_TRIMS || id == UI_SYS_TRIMRESET) {
        menu.depth = 0;
        if (id == UI_SYS_SELFCAL) sc_ask_zero();
        else if (id == UI_SYS_TRIMS) sc_show_results();
        else sc_reset_ask();
    } else if (id == UI_SYS_DEFAULTS) {
        view.msg_title = "Restore defaults?";
        about_text = defaults_text;
        confirm = true;
        force = true;
    }
}

static bool ch2_on(void) {
    struct scope_channel c;
    scope_channel(2, &c);
    return c.on;
}

static bool op_enabled(uint16_t id) {
    if (meas_row(id) >= 0) return true;
    switch (id) {
    case UI_CH2_ON: case UI_CH1_VDIV: case UI_CH2_VDIV: case UI_TB_SCALE: case UI_TRIG_EDGE: case UI_TRIG_LEVEL:
    case UI_TRIG_SWEEP: case UI_TRIG_COUPLING: case UI_DISP_READOUTS: case UI_SYS_BRIGHTNESS: case UI_SYS_ABOUT:
    case UI_GEN_OUTPUT: case UI_SYS_DIM: case UI_SYS_AUTOOFF: case UI_SYS_DEFAULTS:
    case UI_GEN_FREQ: case UI_GEN_AMP: case UI_GEN_OFFSET: case UI_GEN_SHAPE: case UI_DEC_PROTO:
        return true;
    case UI_DEC_SOURCE: return decode_proto() != DECODE_OFF;
    case UI_DEC_BAUD: return decode_proto() == DECODE_UART;
    case UI_TRIG_SOURCE: case UI_MEAS_SOURCE: return ch2_on();
    case UI_CH1_PROBE: case UI_CH2_PROBE: case UI_DISP_CURSORS: case UI_AN_HOME: case UI_AN_LEVEL50: case UI_AN_AUTOSET:
    case UI_SYS_SELFCAL: case UI_SYS_TRIMS: case UI_SYS_TRIMRESET: return true;
    case UI_TB_POS: return !scope_hoff_rolling();  // stock ignores the offset while rolling
    case UI_CH1_POS: case UI_CH2_POS: {  // stopped, the stored record wouldn't follow (6E/6F not decoded)
        struct scope_info si;
        scope_info(&si);
        return si.running;
    }
    default: return false;  // not in image 3 yet: shown with its fixed value, muted
    }
}

static const ui_menu_ops_t ops = {op_get, op_set, op_action, op_enabled};

// ---- view ----

static void measure_refresh(void) {
    if (meas_ch == 2 && !ch2_on()) meas_ch = 1;
    struct scope_meas m;
    scope_measure(meas_ch, &m);
    for (unsigned i = 0; i < MEAS_N; i++) {
        double v;
        char flag, *o = meas_text[i];
        if (!(meas_on >> i & 1U)) continue;
        if (!oscfmt_measure_value(MEAS[i].item, &m, &v, &flag)) {
            strcpy(o, "----");
            continue;
        }
        if (flag) *o++ = flag;
        else if ((MEAS[i].item == OSCFMT_FREQ || MEAS[i].item == OSCFMT_PERIOD) && oscfmt_freq_unsure(&m)) *o++ = '~';  // counter and screen disagree, or no majority
        ui_fmt_si(o, (float)(MEAS[i].unit[0] == 's' ? v * 1e-12 : v), MEAS[i].unit);  // times come in picoseconds
    }
}

static void copy(char *dst, size_t n, const char *src) {
    size_t i = 0;
    for (; src[i] && i + 1 < n; i++) dst[i] = src[i];
    dst[i] = 0;
}

static void hex2(char *o, unsigned v) {
    o[0] = "0123456789ABCDEF"[v >> 4 & 15];
    o[1] = "0123456789ABCDEF"[v & 15];
}

// The decode strip from the last capture: a tag (protocol and baud, or why nothing decoded) and the frames
static void fill_decode(ui_scope_view_t *v, bool live) {
    enum decode_proto p = decode_proto();
    if (p == DECODE_OFF) return;
    struct decode_status s;
    decode_status(&s);
    static const char *const protos[] = {"", "UART", "I2C", "SPI"};
    static const char *const why[] = {"", "", " no signal", " timeout", " too slow", " busy"};
    char *o = v->decode;
    for (const char *t = protos[p]; *t; t++) *o++ = *t;
    if (s.proto == p && s.state != DECODE_OK && s.state != DECODE_NONE) {
        for (const char *t = why[s.state]; *t; t++) *o++ = *t;
    } else if (p == DECODE_UART && s.proto == p && s.baud) {
        *o++ = ' ';
        ui_fmt_fixed(o, (int32_t)s.baud, 0);
    }
    v->dec_colour = ui_channel_colour(decode_source());
    if (s.proto != p || s.state != DECODE_OK) return;
    struct dec_label l[UI_SCOPE_LABELS];
    unsigned n = decode_labels(l, UI_SCOPE_LABELS);
    // Running, the capture is another acquisition than the drawn one (its trigger may sit on another edge of
    // the pattern), so boxes can't be placed: list the frames in order. Stopped, the record is the drawn one.
    unsigned nl = 0;
    for (unsigned i = 0; i < n; i++) {
        ui_dec_label_t *d = &v->labels[nl];
        if (live) {
            d->x0 = (int16_t)(LIST_X0 + (int)nl * LIST_PITCH);
            d->x1 = (int16_t)(d->x0 + LIST_W - 1);
            if (d->x1 > 299) break;
        } else {
            d->x0 = (int16_t)l[i].x0;
            d->x1 = (int16_t)l[i].x1;
        }
        nl++;
        bool addr = p == DECODE_I2C && (l[i].flags & DEC_F_ADDR);
        hex2(d->text, addr ? l[i].value >> 1 : l[i].value);
        if (addr) d->text[2] = l[i].flags & DEC_F_READ ? 'R' : 'W';
        d->error = (l[i].flags & (DEC_F_FRAMING | DEC_F_PARITY)) != 0;
    }
    v->nlabels = (uint8_t)nl;
}

static void fill(ui_scope_view_t *v) {
    struct scope_info si;
    struct scope_trigger t;
    struct scope_channel c[2];
    scope_info(&si);
    scope_trigger(&t);
    scope_channel(1, &c[0]);
    scope_channel(2, &c[1]);
    char toast_keep[sizeof v->toast];
    const char *msg = v->msg_title;
    const ui_key_t *msg_keys = v->msg_keys;
    memcpy(toast_keep, v->toast, sizeof toast_keep);
    memset(v, 0, sizeof *v);
    memcpy(v->toast, toast_keep, sizeof toast_keep);
    v->msg_title = msg;
    v->msg_keys = msg ? msg_keys : 0;
    v->msg_text = msg ? about_text : 0;
    v->msg_confirm = msg && confirm;
    if (autoset_active()) {
        copy(v->prog_title, sizeof v->prog_title, "Auto Setup");
        v->prog_hint = "AUTO or Back cancels";
        v->progress = (int16_t)autoset_progress();
    } else if (selfcal_active()) {
        copy(v->prog_title, sizeof v->prog_title, selfcal_title());
        v->prog_hint = "Back cancels";
        v->progress = (int16_t)selfcal_progress();
    }

    v->running = si.running;
    static const char *const states[] = {"STOP", "AUTO", "TRIG", "WAIT"};
    v->state = si.running ? states[si.state] : "STOP";
    const char *tb = scope_timebase_name();  // "5.0us" -> "5.0µs"
    for (size_t i = 0, o = 0; tb[i] && o + 1 < sizeof v->timebase; i++, o++) {
        v->timebase[o] = tb[i] == 'u' ? UI_MICRO[0] : tb[i];
    }
    ui_fmt_si_short(v->rate, scope_timebase_rate_hz(scope_timebase_applied()), "S/s");
    v->trig_ch = t.source;
    v->trig_rising = !t.falling;
    level_text(v->trig_level, t.level_uv);
    const struct scope_channel *src = &c[t.source == 2 ? 1 : 0];
    v->trig_y = (int16_t)(level_counts(&t, src) + src->pos);
    int32_t hs = scope_hoff_shown();  // columns = pixels: the trigger point is that far left of the centre
    v->trig_x = (int16_t)(hs > 400 ? -400 : hs < -400 ? 400 : -hs);
    v->trig_hidden = scope_hoff_rolling();
    v->battery = battery_percent();
    v->battery_low = powermgr_battery_low();
    v->battery_charging = battery_charging();
    v->usb = usb_configured();
    v->gen = gen_is_on();
    for (int i = 0; i < 2; i++) {
        v->ch[i].on = c[i].on;
        copy(v->ch[i].vdiv, sizeof v->ch[i].vdiv, sk_vdiv_name(&c[i]));
        v->ch[i].coupling = "DC";
        v->ch[i].probe = ui_probe_names[sk_probe_idx(&c[i])];
        v->ch[i].pos = c[i].pos;
    }
    v->sweep = ui_sweep_names[t.sweep];
    v->emu = !scope_timebase_verified();
    v->cal_fb = (si.fallbacks & SCOPE_FB_RECORD) != 0;
    v->readouts = readouts;
    v->meas_ch = meas_ch;
    for (unsigned i = 0; i < MEAS_N && v->nmeas < UI_SCOPE_MEAS; i++) {
        if (meas_on >> i & 1U) {
            v->meas_name[v->nmeas] = MEAS[i].name;
            copy(v->meas_value[v->nmeas], sizeof v->meas_value[0], meas_text[i]);
            v->nmeas++;
        }
    }
    static const char *const titles[4] = {"Scale", "Pos", "Trig", "Analyze"};
    for (int i = 0; i < 4; i++) v->key_title[i] = titles[i];
    int sc = sk_channel();  // F1 and F2 act on this channel
    const struct scope_channel *cs = &c[sc - 1];
    char *pv = v->key_value[1];
    if (cs->pos > 0) *pv++ = '+';
    ui_fmt_fixed(pv, cs->pos * 4, 2);
    copy(v->key_value[0], sizeof v->key_value[0], sk_vdiv_name(cs));
    copy(v->key_value[2], sizeof v->key_value[2], ui_sweep_names[t.sweep]);
    const struct sk_cursors *cu = sk_cursors();
    if (cu->on) copy(v->key_value[3], sizeof v->key_value[3], sk_cursor_name());  // the line the arrows move
    v->key_colour[0] = v->key_colour[1] = sc == 2 ? UI_CH2 : UI_CH1;
    v->key_colour[3] = cu->on ? UI_PINK : 0;
    v->key_sel = (uint8_t)(sk_focus() + 1);  // the arrows' owner
    v->gen_hz = (int32_t)(gen_freq() + 0.5);
    v->gen_mvpp = (int32_t)gen_amplitude_mv();
    v->gen_offset_mv = (int32_t)gen_offset_mv();
    fill_decode(v, si.running);
    if (cu->on) {  // the applied timebase: a change while stopped shows only at Run
        int k = meas_ch == 2 && c[1].on ? 1 : 0;
        v->cursors = true;
        v->cur_sel = cu->line % 3U;
        v->cur_axis = cu->line / 3U;
        v->cur_ch = (uint8_t)(k + 1);
        memcpy(v->cur_x, cu->x, sizeof cu->x);
        memcpy(v->cur_y, cu->y, sizeof cu->y);
        v->cur_s_per_col = (float)scope_timebase_ns(scope_timebase_applied()) / 25e9f;
        v->cur_v_per_count = (float)sk_tip_mv(&c[k]) / (1000.0f * COUNTS_PER_DIV);
    }
}

static uint32_t cycles(void) { return DWT->CYCCNT; }

static void redraw(uint32_t now) {
    uint32_t t0 = cycles();
    ui_scope_draw(&view, &menu);
    uint32_t t1 = cycles();
    lcd_flush();
    uint32_t t2 = cycles();
    gfx_dirty_clear();
    flush_us = (t2 - t1) / cycles_per_us;
    if (!timed) {  // once: the cost of a full redraw
        log_printf("ui: draw %lu us, full-frame flush %lu us", (t1 - t0) / cycles_per_us, flush_us);
        timed = true;
    }
    shown = gfx_view_hash(&view, sizeof view);
    force = false;
    last_draw = now;
}

void scope_ui_init(const char *version) {
    static bool keys_ready;  // the mode and the cursors stay as they were over a trip to the meter
    if (!keys_ready) sk_init();
    keys_ready = true;
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;  // cycle counter for the flush timing
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    cycles_per_us = rcu_ck_sys() / 1000000U;
    if (!cycles_per_us) cycles_per_us = 1;

    uint16_t pal[14];
    memcpy(pal, gfx_palette, sizeof gfx_palette);
    pal[13] = GFX_PALETTE_CD;
    lcd_palette(pal, 14);
    gfx_init(lcd_frame());
    size_t n = 0;
    const char *parts[] = {"OpenScopemeter ", version, "\nScope, meter, generator\nGPL-3.0, no warranty"};
    for (unsigned p = 0; p < 3; p++) {
        for (const char *s = parts[p]; *s && n + 1 < sizeof about_buf; s++) about_buf[n++] = *s;
    }
    about_buf[n] = 0;
    measure_refresh();
    last_meas = 0;
    force = true;
}

// ---- self calibration ----

static void sc_show(const char *title, const char *text, enum sc_ui kind, const ui_key_t *keys) {
    view.msg_title = title;
    about_text = text;
    view.msg_keys = keys;
    confirm = false;
    scu = kind;
    force = true;
}

static void sc_ask_zero(void) { sc_show("Self calibration 1/2", zero_text, SCU_ASK_ZERO, keys_zero); }
static void sc_ask_image(void) { sc_show("Self calibration 2/2", image_text, SCU_ASK_IMAGE, keys_image); }
static void sc_reset_ask(void) { sc_show("Reset trims?", reset_text, SCU_ASK_RESET, keys_reset); }

static void sc_put(size_t *n, const char *s) {
    for (; *s && *n + 1 < sizeof sc_text; s++) sc_text[(*n)++] = *s;
}

static void sc_cell(size_t *n, const char *s, size_t width, bool left) {
    size_t len = 0;
    while (s[len]) len++;
    if (!left) {
        for (size_t i = len; i < width; i++) sc_put(n, " ");
    }
    sc_put(n, s);
    if (left) {
        for (size_t i = len; i < width; i++) sc_put(n, " ");
    }
}

// Per range: the offset each channel's zero trim removes (mV at the BNC, from the trim and the DAC's size), the 5A trim
// (c: copied from a neighbour, *: at its limit) and the image after it (dB below the tone), from this run if any
static void sc_show_results(void) {
    const struct ilv_cal *t = scope_ilv();
    const struct selfcal_report *rp = selfcal_report();
    size_t n = 0;
    sc_text[0] = 0;
    sc_cell(&n, "Range", 6, true);
    sc_cell(&n, "CH1mV", 7, false);
    sc_cell(&n, "CH2mV", 7, false);
    sc_cell(&n, "5A", 5, false);
    sc_cell(&n, "dB", 6, false);
    for (int r = 0; r < ILV_RANGES; r++) {
        char cell[14];
        sc_put(&n, "\n");
        sc_cell(&n, scope_range_name(r), 6, true);
        for (int ch = 1; ch <= 2; ch++) {
            float dpc = scope_dac_per_count(ch, r);
            long uv = dpc > 0 ? selfcal_offset_uv(t->r[r].zero[ch - 1], dpc, scope_range_mv(r)) : 0;
            sc_cell(&n, ui_fmt_fixed(cell, (int32_t)(uv / 100), 1), 7, false);
        }
        char *o = ui_fmt_fixed(cell, t->r[r].d5a, 0);
        while (*o) o++;
        if (rp->r[r].flags & SCR_COPIED) *o++ = 'c';
        if (rp->r[r].flags & SCR_LIMIT) *o++ = '*';
        *o = 0;
        sc_cell(&n, cell, 5, false);
        sc_cell(&n, rp->r[r].flags & SCR_IMAGE ? ui_fmt_fixed(cell, rp->r[r].db_after, 1) : "--", 6, false);
    }
    sc_show("Trim results", sc_text, SCU_TEXT, 0);
}

static void sc_failed(const char *title) { sc_show(title, selfcal_message(), SCU_TEXT, 0); }

static bool sc_start(enum selfcal_step step, uint32_t now, bool from_menu) {
    if (!selfcal_start(step, now)) {
        if (from_menu) sc_failed("Self calibration stopped");
        return false;
    }
    scu_ui_run = from_menu;
    view.toast[0] = 0;
    force = true;
    return true;
}

// A key at one of the prompts: F1 does what it offers, F2 skips the step, anything else quits
static void sc_key(int key, uint32_t now) {
    enum sc_ui s = scu;
    view.msg_title = 0;
    view.msg_keys = 0;
    scu = SCU_NONE;
    force = true;
    if (s == SCU_ASK_ZERO) {
        if (key == KEY_F1) sc_start(SELFCAL_ZERO, now, true);
        else if (key == KEY_F2) sc_ask_image();
    } else if (s == SCU_ASK_IMAGE) {
        if (key == KEY_F1) sc_start(SELFCAL_IMAGE, now, true);
        else if (key == KEY_F2) sc_show_results();
    } else if (s == SCU_ASK_RESET && key == KEY_F1) {
        selfcal_reset_trims();
        toast("Trims reset to zero", "", now);
    }
}

// A run ended (by itself): from the menu it leads to the next prompt or the results, else only a toast
static void sc_finished(uint32_t now) {
    bool ok = selfcal_state() == SELFCAL_DONE;
    bool zero = selfcal_step_now() == SELFCAL_ZERO;
    if (!scu_ui_run) {
        toast(ok ? "Self calibration done" : "Self calibration failed", "", now);
    } else if (!ok) {
        sc_failed("Self calibration stopped");
    } else if (zero) {
        sc_ask_image();
    } else {
        sc_show_results();
    }
    scu_ui_run = false;
}

// :SYSTem:TRIM:RUN: not under a prompt or Auto Setup; the menu closes
bool scope_ui_trim_start(enum selfcal_step step, uint32_t now) {
    if (view.msg_title || autoset_active() || selfcal_active()) return false;
    menu.depth = 0;
    return sc_start(step, now, false);
}

// ---- keys ----

// AUTO: starts Auto Setup, or cancels it while it runs (settings back as they were)
static void auto_toggle(uint32_t now) {
    if (autoset_active()) {
        autoset_cancel();
        toast("Auto Setup cancelled", "", now);
    } else {
        autoset_start(now);
        view.toast[0] = 0;
    }
    force = true;
}

static void direct_key(int key, unsigned rep, uint32_t now) {
    struct scope_info si;
    struct scope_trigger t;
    char buf[32];
    if (sk_key(key, rep, now, buf, sizeof buf)) {
        if (buf[0]) toast(buf, "", now);
        force = true;
        return;
    }
    scope_info(&si);
    scope_trigger(&t);
    switch (key) {
    case KEY_F4: ui_menu_open(&menu, &ui_analyze_menu, &ops); break;  // with the cursors off
    case KEY_MEASURE: ui_menu_open(&menu, &ui_measure_menu, &ops); break;
    case KEY_SYSTEM: ui_menu_open(&menu, &ui_settings_menu, &ops); break;
    case KEY_PLAY: scope_run(!si.running); break;
    case KEY_AUTO: auto_toggle(now); break;
    case KEY_CH12:
        scope_set_display(2, !ch2_on());
        toast("CH2 ", ch2_on() ? "ON" : "OFF", now);
        break;
    case KEY_HOR:
        scope_timebase_step();
        fill(&view);
        toast("Timebase ", view.timebase, now);
        break;
    case KEY_TRIG:
        scope_set_edge(!t.falling);
        toast("Trigger ", t.falling ? "rising" : "falling", now);
        break;
    case KEY_BACK:  // closes what is open: an Auto Setup, the cursors, else a toast
        if (autoset_active()) auto_toggle(now);
        else if (sk_back(buf, sizeof buf)) toast(buf, "", now);
        else view.toast[0] = 0;
        break;
    default: return;
    }
    force = true;
}

void scope_ui_key(int key, uint32_t now) {
    if (view.msg_title && scu != SCU_NONE) {
        if (scu == SCU_TEXT) {
            view.msg_title = 0;
            scu = SCU_NONE;
            force = true;
        } else {
            sc_key(key, now);
        }
        return;
    }
    if (view.msg_title) {  // any key closes the message box; F1 confirms Restore defaults
        view.msg_title = 0;
        force = true;
        if (confirm && key == KEY_F1) {
            confirm = false;
            settings_defaults();
            menu.depth = 0;  // close the menu: its rows would show the old values for a moment
            toast("Defaults restored", "", now);
        }
        confirm = false;
        return;
    }
    if (selfcal_active()) {  // only Back, which puts everything back
        if (key == KEY_BACK) {
            selfcal_cancel();
            scu_ui_run = false;
            toast("Self calibration cancelled", "", now);
        }
        return;
    }
    if (autoset_active() && key != KEY_AUTO && key != KEY_BACK) return;  // the bar says what cancels it
    if (!ui_menu_is_open(&menu)) {
        direct_key(key, 0, now);
        return;
    }
    int r = ui_menu_key(&menu, key);
    if (r != UI_MENU_IGNORED) {
        force = true;
        return;
    }
    switch (key) {  // keys the menu doesn't use keep their direct meaning
    case KEY_PLAY: case KEY_AUTO: case KEY_CH12: case KEY_HOR: case KEY_TRIG: case KEY_MEASURE: case KEY_SYSTEM:
        direct_key(key, 0, now);
        break;
    default: break;
    }
}

// A held arrow repeating: it steps the mode's value; in a menu only Up/Down and the number editor take it
void scope_ui_repeat(int key, unsigned n, uint32_t now) {
    if (view.msg_title || autoset_active() || selfcal_active()) return;
    if (!ui_menu_is_open(&menu)) {
        direct_key(key, n, now);
    } else if (menu.editing || key == KEY_UP || key == KEY_DOWN) {
        if (ui_menu_key(&menu, key) != UI_MENU_IGNORED) force = true;
    }
}

// F1-F4 or Play held (main.c): the tap that began the hold has already acted, and the hold takes it back
void scope_ui_hold(int key, uint32_t now) {
    char buf[32];
    if (view.msg_title || ui_menu_is_open(&menu) || autoset_active() || selfcal_active()) return;
    if (sk_hold(key, now, buf, sizeof buf)) {
        if (key == KEY_F4) ui_menu_open(&menu, &ui_analyze_menu, &ops);  // cursors on: F4 stepped them, now the menu
        else toast(buf, "", now);
        force = true;
    } else if (key == KEY_PLAY) {  // Run/Stop back, and the generator output the other way
        struct scope_info si;
        scope_info(&si);
        scope_run(!si.running);
        gen_output(!gen_is_on());
        toast("Generator ", gen_is_on() ? "ON" : "OFF", now);
        force = true;
    }
}

bool scope_ui_poll(uint32_t now) {
    if (autoset_active()) {
        char buf[32];
        if (autoset_poll(now, buf, sizeof buf)) toast(buf, "", now);  // finished: the result
    }
    if (selfcal_active() && selfcal_poll(now)) sc_finished(now);
    if (selfcal_active()) {  // its reads own the FPGA: no measurement, decode or screen readout meanwhile
        last_meas = now ? now : 1;
        last_decode = now ? now : 1;
    }
    if (now - last_meas >= MEAS_MS || last_meas == 0) {
        measure_refresh();
        last_meas = now ? now : 1;
    }
    struct scope_info si;
    scope_info(&si);
    if (si.running != dec_running) {  // run/stop: the record on screen changes; decode it now
        dec_running = si.running;
        last_decode = 0;
    }
    if (decode_proto() != DECODE_OFF && (now - last_decode >= DECODE_MS || last_decode == 0)) {
        decode_capture();  // the result (or why none) shows in the next fill
        last_decode = now ? now : 1;
    }
    if (view.toast[0] && (int32_t)(now - toast_until) >= 0) {
        view.toast[0] = 0;
    }
    if (now - last_draw < DRAW_MS || (!force && now - last_check < CHECK_MS)) {
        return false;
    }
    last_check = now;
    fill(&view);
    if (!force && gfx_view_hash(&view, sizeof view) == shown) {
        return false;
    }
    redraw(now);
    return true;
}

uint32_t scope_ui_flush_us(void) { return flush_us; }

void scope_ui_redraw(void) { force = true; }  // after an overlay drawn by someone else (power_ui.c)

void scope_ui_toast(const char *text, uint32_t now) { toast(text, "", now); }

uint32_t scope_ui_state(void) {
    const ui_item_t *it = ui_menu_item(&menu);
    if (!it) return 0;
    return menu.depth | (menu.editing ? 0x80U : 0U) | (uint32_t)it->id << 16;
}
