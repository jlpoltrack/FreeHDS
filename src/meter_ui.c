#include "meter_ui.h"

#include <stdbool.h>
#include <string.h>

#include "battery.h"
#include "keys.h"
#include "lcd.h"
#include "log.h"
#include "meter.h"
#include "powermgr.h"
#include "tcmeter.h"
#include "ui/meter_screen.h"
#include "ui_time.h"
#include "usb.h"

// SETTLING, FAILED and MISMATCH notes on the reading are off (owner, 2026-11-30: no use to the user); readings that would
// carry one are still left out of the statistics (meter.c, meterfmt.c). cmake -DMETER_NOTES=ON shows them again.
#ifndef METER_NOTES
#define METER_NOTES 0
#endif

#define CURRENT_ARM_MS 3000U  // the current key must be pressed twice within this time
#define DRAW_MS 100U          // at most 10 frames a second, as scope_ui.c
#define CHECK_MS 20U          // look for changes this often
#define SAMPLE_MS 20U         // the reading joins the trend's open column this often (columns: meterfmt.h spans)
#define TOAST_MS 1500U

static int current_armed;
static uint32_t armed_at, toast_until;
static char toast[sizeof((ui_meter_view_t *)0)->toast];
static ui_meter_view_t view;
static uint64_t shown;  // gfx_view_hash of the view last drawn
static bool inited, force = true, debug, big = true;  // big: the view without the trend (default; CH1/2)
static uint32_t last_draw, last_check;

static struct meter_trend *trend;  // lent by meter_ui_enter() for the time on the meter screen
static uint32_t trend_at, trend_n;
static enum meter_func trend_func = METER_FUNC_COUNT;
static bool trend_rel;
static uint8_t span = METER_SPAN_DEFAULT;  // the trend's time span (meterfmt.h), kept over power-off

// The reading shown joins the trend every SAMPLE_MS (+inf for OL, NaN without a live reading), nothing while held; a
// column of the span's slice of time keeps its lowest and highest. A new function, relative or cleared statistics
// start the trend again.
static void trend_tick(uint32_t now) {
    if (now - trend_at < SAMPLE_MS) return;
    trend_at = now;
    struct meter_session s;
    meter_session(&s);
    if (s.func != trend_func || s.rel != trend_rel || s.n < trend_n) meterfmt_trend_reset(trend);
    trend_func = s.func;
    trend_rel = s.rel;
    trend_n = s.n;
    if (s.hold || s.held) return;
    bool live = s.have && meter_link() == METER_LINK_OK;
    meterfmt_trend_step(trend, now, meterfmt_span_column_ms(span), !live ? __builtin_nanf("") : s.ol ? __builtin_inff() : (float)s.shown);
}

// Ten display counts in base units: the trend's smallest vertical span, so noise in the last digit stays flat
static float trend_min_span(const struct meter_session *s) {
    if (!s->have || s->last.scale <= 0) return 0;
    double c = s->last.scale * 10;
    for (int i = 0; i < s->last.decimals; i++) c /= 10;
    return (float)c;
}

static void hex(char *out, uint32_t v, int digits) {
    for (int i = digits - 1; i >= 0; i--, v >>= 4) out[i] = "0123456789ABCDEF"[v & 0xF];
    out[digits] = 0;
}

static void frame_hex(char *out, const uint8_t *raw) {
    for (int i = 0; i < METER_FRAME_LEN; i++) {
        hex(out + 3 * i, raw[i], 2);
        out[3 * i + 2] = i + 1 < METER_FRAME_LEN ? ' ' : 0;
    }
}

static const char *link_name(enum meter_link l) {
    static const char *const names[] = {"STARTING", "LINK OK", "STALLED", "NO LINK"};
    return names[l];
}

static void copy(char *dst, size_t n, const char *src) {
    size_t i = 0;
    for (; src && src[i] && i + 1 < n; i++) dst[i] = src[i];
    dst[i] = 0;
}

#define DEG_C UI_DEGREE "C"
#define DEG_F UI_DEGREE "F"

// Status-bar tag and function-row title per enum meter_func
static const char *const tags[METER_FUNC_COUNT] = {
    "DC V", "AC V", "DC mV", "AC mV", UI_OHM, "CONT", "DIODE", "CAP", "DC A", "AC A", "DC mA", "AC mA", "AC Hz",
    DEG_C,
};
static const char *const titles[METER_FUNC_COUNT] = {
    "DC volts", "AC volts", "DC millivolts", "AC millivolts", "Resistance", "Continuity", "Diode test",
    "Capacitance", "DC current", "AC current", "DC current", "AC current", "AC frequency",
    "Thermocouple",
};
#define TEMP_GROUP "Temp"  // the title is too long beside DC volts and DC millivolts

// A temperature with its unit: "-12.3" DEG_C or DEG_F; "----" for none
static void deg(char *out, size_t n, double v, int decimals, bool fahrenheit) {
    char b[16];
    if (v != v) {
        copy(out, n, "----");
        return;
    }
    meterfmt_fixed(b, sizeof b, v, decimals);
    copy(out, n, b);
    size_t k = strlen(out);
    if (k + 3 <= n) memcpy(out + k, fahrenheit ? DEG_F : DEG_C, 3);
}

// The thermocouple line: type, cold junction and its source, the view
static void tc_info(char *out, size_t n) {
    char cj[24];
    double c;
    if (tcmeter_cj_c(&c)) deg(cj, sizeof cj, tcmeter_to_unit(c), 1, tcmeter_cfg()->unit);
    else copy(cj, sizeof cj, "none");
    const struct tcmeter_cfg *cfg = tcmeter_cfg();
    const char *const parts[] = {"Type ", tc_type_name((enum tc_type)cfg->type), "  CJ ", cj,
                                 cfg->cj_source == TC_CJ_FIXED ? " fixed" : " MCU", cfg->hires ? "  HI-RES" : ""};
    size_t used = 0;
    out[0] = 0;
    for (unsigned i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        size_t l = strlen(parts[i]);
        if (used + l + 1 > n) break;
        memcpy(out + used, parts[i], l + 1);
        used += l;
    }
}

static void eng(char *out, size_t n, double v, enum meter_base base) {
    char buf[24];
    meterfmt_eng(buf, sizeof buf, v, base);
    ui_meter_text(out, (int)n, buf);
}

static void fill(ui_meter_view_t *v, uint32_t now) {
    struct meter_reading r;
    struct meter_session s;
    struct meter_stats st;
    bool have = meter_latest(&r);
    meter_session(&s);
    meter_stats(&st);
    enum meter_func t = meter_target();
    memset(v, 0, sizeof *v);

    bool tf = t < METER_FUNC_COUNT;
    copy(v->func, sizeof v->func, !tf ? "?" : t == METER_TEMP && tcmeter_cfg()->unit ? DEG_F : tags[t]);
    v->title = tf ? titles[t] : "";
    const enum meter_func groups[][3] = {  // each soft key's cycle (on_key), shown whole
        {METER_DCV, METER_DCMV, METER_TEMP},
        {METER_ACV, METER_ACMV, meter_freq_enabled() ? METER_FREQ : METER_FUNC_COUNT},
        {METER_OHM, METER_CONT, METER_DIODE},
    };
    for (unsigned g = 0; g < sizeof groups / sizeof groups[0] && !v->group_n; g++) {
        int sel = -1, n = 0;
        for (; n < 3 && groups[g][n] != METER_FUNC_COUNT; n++) {
            if (groups[g][n] == t) sel = n;
        }
        if (sel < 0) continue;
        for (int i = 0; i < n; i++) {
            v->group[i] = groups[g][i] == METER_DIODE ? "Diode" : groups[g][i] == METER_TEMP ? TEMP_GROUP : titles[groups[g][i]];
        }
        v->group_n = (int8_t)n;
        v->group_sel = (int8_t)sel;
    }
    v->big = big;
    v->current = meter_is_current(t) || (have && meterfmt_is_current(r.d.func));  // either says current: band
    v->jack = meterfmt_jack(meter_is_current(t) ? t : have ? r.d.func : METER_FUNC_COUNT);
    v->armed = !v->current && current_armed && now - armed_at <= CURRENT_ARM_MS;
    v->have_frame = have;
    if (have) {
        v->autorange = r.d.autorange;
        if (t != METER_TEMP && r.d.range_label && r.d.range_label[0] != ' ') {
            ui_meter_text(v->range, sizeof v->range, r.d.range_label);
        }
        if (debug) frame_hex(v->frame_hex, r.raw);
    }
    if (t == METER_TEMP) v->have_frame = v->autorange = false;  // the range is held: no AUTO or MANUAL tag
    v->hold = s.hold;
    v->autohold = s.autohold;
    v->held = s.held;
    v->rel = s.rel;
    v->usb = usb_configured();
    v->link = (uint8_t)meter_link();
    v->battery = battery_percent();
    v->battery_low = powermgr_battery_low();
    v->battery_charging = battery_charging();
    if ((int32_t)(now - toast_until) < 0) copy(v->toast, sizeof v->toast, toast);

    enum meter_base base = meterfmt_func_base(s.func);
    bool temp = t == METER_TEMP;  // the session is in degrees only once its first frame came (s.func follows it)
    v->temp = temp;
    v->have = s.have;
    v->ol = s.ol;
    if (s.have) {
        copy(v->reading, sizeof v->reading, s.text);
        if (s.func == METER_TEMP) copy(v->unit, sizeof v->unit, s.last.unit[0] == 'F' ? DEG_F : DEG_C);
        else ui_meter_text(v->unit, sizeof v->unit, s.last.unit);
        v->bar = (int16_t)(s.func == METER_TEMP ? -1 : s.ol ? 1000 : ui_meter_permille(s.last.value, s.last.range_label));
    } else {
        v->bar = -1;
    }
    bool deg_view = s.func == METER_TEMP, fahr = s.last.unit && s.last.unit[0] == 'F';
    int dec = s.last.decimals;
    if (temp) tc_info(v->info, sizeof v->info);
    if (s.rel) {
        if (deg_view) deg(v->rel_ref, sizeof v->rel_ref, s.rel_ref, dec, fahr);
        else eng(v->rel_ref, sizeof v->rel_ref, s.rel_ref, base);
    }
#if METER_NOTES
    if (meter_failed()) {
        v->note = "FAILED";
        v->note_colour = UI_RED;
    } else if (meter_busy()) {
        v->note = "SETTLING";  // U15 switching relays: readings not valid yet
    } else if (have && r.d.func != (temp ? METER_DCMV : t)) {
        v->note = "MISMATCH";
    } else
#endif
    if (temp && tcmeter_status() != TC_OK) {
        v->note = tcmeter_status_text(tcmeter_status());
    }
    double nan = __builtin_nan("");
    if (deg_view) {
        deg(v->min, sizeof v->min, s.n ? s.min : nan, dec, fahr);
        deg(v->max, sizeof v->max, s.n ? s.max : nan, dec, fahr);
        deg(v->avg, sizeof v->avg, meterfmt_session_avg(&s), dec, fahr);
    } else {
        eng(v->min, sizeof v->min, s.n ? s.min : nan, base);
        eng(v->max, sizeof v->max, s.n ? s.max : nan, base);
        eng(v->avg, sizeof v->avg, meterfmt_session_avg(&s), base);
    }
    v->n = s.n;
    v->bad = st.bad;
    v->debug = debug;
    if (debug) v->frames = st.frames;  // only then: it would redraw the screen on every frame
    const char *const base_units[] = {"V", "A", UI_OHM, "F", "Hz", fahr ? DEG_F : DEG_C};
    if (!big) {  // else not drawn: a trend change mustn't cause a redraw
        v->trend = (ui_trend_t){trend->lo, trend->hi, METER_TREND_N, trend->first, trend->n, METER_TREND_N,
                                trend_min_span(&s), base_units[base], meterfmt_span_name(span), UI_CH2};
        v->trend_seq = trend->seq;
    }

    static const char *const key_titles[4] = {"DC", "AC", "Res", "Cap"};
    for (int i = 0; i < 4; i++) v->key_title[i] = key_titles[i];
    if (meter_is_current(t)) {  // F1/F2 pick DC or AC current and A or mA
        v->key_value[0] = t == METER_DCA ? "A" : t == METER_DCMA ? "mA" : "A/mA";
        v->key_value[1] = t == METER_ACA ? "A" : t == METER_ACMA ? "mA" : "A/mA";
    } else {
        v->key_value[0] = t == METER_DCV ? "V" : t == METER_DCMV ? "mV" : t == METER_TEMP ? (tcmeter_cfg()->unit ? DEG_F : DEG_C) : "V/mV/" DEG_C;
        v->key_value[1] = t == METER_ACV ? "V" : t == METER_ACMV ? "mV" : t == METER_FREQ ? "Hz"
                          : meter_freq_enabled() ? "V/mV/Hz" : "V/mV";
    }
    v->key_value[2] = t == METER_OHM ? UI_OHM_WIDE : t == METER_CONT ? UI_SPEAKER : t == METER_DIODE ? UI_DIODE
                      : UI_OHM_WIDE UI_SPEAKER UI_DIODE;  // the cycle when another key is active
    v->key_value[3] = "F";
    v->key_sel = (int8_t)(t == METER_DCV || t == METER_DCMV || t == METER_TEMP || t == METER_DCA || t == METER_DCMA ? 0
                          : t == METER_ACV || t == METER_ACMV || t == METER_ACA || t == METER_ACMA ||
                            t == METER_FREQ ? 1
                          : t == METER_OHM || t == METER_CONT || t == METER_DIODE ? 2 : t == METER_CAP ? 3 : -1);
}

void meter_ui_init(void) {
    uint16_t pal[14];
    memcpy(pal, gfx_palette, sizeof gfx_palette);
    pal[13] = GFX_PALETTE_CD;
    lcd_palette(pal, 14);  // the toolkit's colours, as image 3 loads them
    gfx_init(lcd_frame());
    inited = true;
    force = true;
}

void meter_ui_enter(struct meter_trend *storage, uint32_t now) {
    trend = storage;
    meterfmt_trend_reset(trend);
    trend_func = METER_FUNC_COUNT;
    trend_n = 0;
    trend_at = now;
    current_armed = 0;
    meter_ui_init();
}

bool meter_ui_poll(uint32_t now) {
    if (!trend) return false;  // not entered yet
    if (!inited) meter_ui_init();
    trend_tick(now);
    if (now - last_draw < DRAW_MS || (!force && now - last_check < CHECK_MS) || lcd_flush_busy()) return false;
    last_check = now;
    fill(&view, now);
    if (!force && gfx_view_hash(&view, sizeof view) == shown) return false;
    ui_time_begin(UI_TIME_METER);
    ui_meter_draw(&view);
    ui_time_end(UI_TIME_METER);
    lcd_flush_begin();
    gfx_dirty_clear();
    shown = gfx_view_hash(&view, sizeof view);
    force = false;
    last_draw = now;
    return true;
}

void meter_ui_redraw(void) { force = true; }  // after an overlay drawn by someone else (power_ui.c)

void meter_ui_toast(const char *text, uint32_t now) {
    copy(toast, sizeof toast, text);
    toast_until = now + TOAST_MS;
    force = true;
}

void meter_ui_log(void) {
    struct meter_reading r;
    struct meter_session s;
    struct meter_stats st;
    char hx[3 * METER_FRAME_LEN], label[16];
    meter_stats(&st);
    if (!meter_latest(&r)) {
        log_printf("meter: no frame yet (%s, line errors %lu)", link_name(meter_link()), st.line_errors);
        return;
    }
    meter_session(&s);
    frame_hex(hx, r.raw);
    meterfmt_lcd_label(r.d.range_label, label, sizeof label);
    log_printf("frame %s = %s %s %s %s%s shown %s%s%s n=%lu bad=%lu hb=%lu %s", hx, r.d.text, r.d.unit,
               meter_func_name(r.d.func), label, r.d.autorange ? " auto" : " manual", s.text, s.hold ? " HOLD" : "",
               s.rel ? " REL" : "", st.frames, st.bad, st.hb_repeats, link_name(meter_link()));
}

static void choose(enum meter_func f) { meter_select(f, false); }

static bool trig_was_rel;  // relative mode before Trig's tap, which a hold takes back

// Trig/REL held 1 s: auto hold on or off (the tap before it toggled relative mode, which goes back to what it was)
void meter_ui_hold(int key, uint32_t now) {
    if (key != KEY_TRIG) return;
    struct meter_session s;
    meter_session(&s);
    meter_rel(trig_was_rel);
    if (s.autohold) {
        meter_autohold(false);
        meter_ui_toast("Auto hold off", now);
    } else {
        meter_hold(false);
        meter_autohold(true);
        meter_ui_toast("Auto hold: holds a steady reading", now);
    }
    force = true;
}

static enum meter_func before_current = METER_DCV;  // where a single HOR press leaves current for

// The thermocouple mode's keys (the range keys do nothing there): Measure the high-resolution view, Auto the type,
// Left the cold junction's source, Right the unit (degC or degF), Up and Down the fixed value (0.5 degC, 1 degF).
// Each ends the statistics and the trend.
static void temp_key(int key, uint32_t now) {
    const struct tcmeter_cfg *c = tcmeter_cfg();
    char msg[32], num[16];
    size_t k;
    msg[0] = 0;
    switch (key) {
        case KEY_MEASURE:
            tcmeter_set_hires(!c->hires);
            copy(msg, sizeof msg, c->hires ? "Hi-res: 0.01 " UI_DEGREE "C, smoothed" : "Normal: 0.1 " UI_DEGREE "C");
            break;
        case KEY_AUTO:
            tcmeter_set_type((c->type + 1) % TC_TYPES);
            copy(msg, sizeof msg, "Thermocouple type ");
            copy(msg + 18, sizeof msg - 18, tc_type_name((enum tc_type)c->type));
            break;
        case KEY_RIGHT:
            tcmeter_set_unit(!c->unit);
            copy(msg, sizeof msg, c->unit ? "Unit: " DEG_F : "Unit: " DEG_C);
            break;
        case KEY_LEFT:
            tcmeter_set_cj_source(c->cj_source == TC_CJ_MCU ? TC_CJ_FIXED : TC_CJ_MCU);
            copy(msg, sizeof msg, c->cj_source == TC_CJ_MCU ? "Junction: MCU sensor" : "Junction: fixed value");
            break;
        default:  // Up, Down: the fixed value in half degrees
            if (c->cj_source != TC_CJ_FIXED) {
                copy(msg, sizeof msg, "Left selects the fixed junction");
                break;
            }
            tcmeter_set_cj_fixed(tcmeter_from_unit(tcmeter_to_unit(tcmeter_cj_fixed()) + (c->unit ? 1.0 : 0.5) * (key == KEY_UP ? 1 : -1)));
            meterfmt_fixed(num, sizeof num, tcmeter_to_unit(tcmeter_cj_fixed()), 1);
            copy(msg, sizeof msg, "Fixed junction ");
            copy(msg + 15, sizeof msg - 15, num);
            k = strlen(msg);
            if (k + 3 <= sizeof msg) memcpy(msg + k, c->unit ? DEG_F : DEG_C, 3);
            break;
    }
    meterfmt_trend_reset(trend);
    meter_ui_toast(msg, now);
}

// Up = a longer span, Down a shorter one (10 s, 1 min, 10 min, 1 h); each restarts the trend, whose columns change size
static void span_key(int key, uint32_t now) {
    char msg[32] = "Trend span ";
    if (big) {
        copy(msg, sizeof msg, "CH1/2 shows the trend");
    } else if ((key == KEY_UP && span + 1 >= METER_SPANS) || (key == KEY_DOWN && span == 0)) {
        copy(msg + 11, sizeof msg - 11, meterfmt_span_name(span));
        copy(msg + strlen(msg), sizeof msg - strlen(msg), ", limit");
    } else {
        span = (uint8_t)(span + (key == KEY_UP ? 1 : -1));
        meterfmt_trend_reset(trend);
        copy(msg + 11, sizeof msg - 11, meterfmt_span_name(span));
    }
    meter_ui_toast(msg, now);
}

uint8_t meter_ui_trend_span(void) { return span; }
void meter_ui_set_trend_span(uint8_t s) {
    span = s < METER_SPANS ? s : METER_SPAN_DEFAULT;
    if (trend) meterfmt_trend_reset(trend);
}

// Returns the new "armed" state of the current key.
static int on_key(int key, uint32_t now, int armed) {
    enum meter_func t = meter_target();
    bool cur = meter_is_current(t);
    struct meter_session s;
    meter_session(&s);
    switch (key) {
        case KEY_F1:
            if (cur) {
                meter_select(t == METER_DCA ? METER_DCMA : METER_DCA, true);  // A and mA: different jacks
            } else {
                choose(t == METER_DCV ? METER_DCMV : t == METER_DCMV ? METER_TEMP : METER_DCV);  // DC V, mV, degC
            }
            break;
        case KEY_F2:
            if (cur) {
                meter_select(t == METER_ACA ? METER_ACMA : METER_ACA, true);
            } else {
                // AC V, then mV, then (once command 05 is enabled) frequency, and back
                choose(t == METER_ACV ? METER_ACMV : t == METER_ACMV && meter_freq_enabled() ? METER_FREQ : METER_ACV);
            }
            break;
        case KEY_F3: choose(t == METER_OHM ? METER_CONT : t == METER_CONT ? METER_DIODE : METER_OHM); break;
        case KEY_F4: choose(METER_CAP); break;
        case KEY_MEASURE:
            if (t == METER_TEMP) temp_key(key, now);
            else meter_range_step();
            break;
        case KEY_AUTO:
            if (t == METER_TEMP) temp_key(key, now);
            else meter_autorange();
            break;
        case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN:
            // Up/Down: the trend's span; in temperature mode they set the fixed junction in the big view and when it is fixed
            if (key == KEY_UP || key == KEY_DOWN) {
                if (t == METER_TEMP && (big || tcmeter_cfg()->cj_source == TC_CJ_FIXED)) temp_key(key, now);
                else span_key(key, now);
            } else if (t == METER_TEMP) {
                temp_key(key, now);
            }
            break;
        case KEY_PLAY:  // stock's hold key (080350A8, key 18); in auto hold it lets go of the held reading
            if (!s.autohold) meter_hold(!s.hold);
            else if (s.held) meter_autohold_release();
            else meter_ui_toast("Auto hold: no steady reading", now);
            break;
        case KEY_TRIG: trig_was_rel = s.rel; meter_rel(!s.rel); break;  // stock's relative key (key 17)
        case KEY_BACK: meter_clear_stats(); meterfmt_trend_reset(trend); break;
        case KEY_SYSTEM: debug = !debug; break;  // frame counters and the raw frame, for bring-up
        case KEY_CH12: big = !big; break;        // with or without the trend graph
        case KEY_HOR:
            if (cur) {
                choose(before_current);  // leaving is always safe: one press
            } else if (armed && now - armed_at <= CURRENT_ARM_MS) {
                before_current = t;
                meter_select(METER_DCA, true);
            } else {
                log_printf("current armed: HOR again within 3 s");
                return 1;
            }
            break;
        default: break;
    }
    return 0;
}

void meter_ui_key(int key, uint32_t now) {
    int live = current_armed && now - armed_at <= CURRENT_ARM_MS;  // an expired arm counts as none
    int armed = on_key(key, now, live);
    if (armed && !live) armed_at = now;
    current_armed = armed;
    force = true;
}
