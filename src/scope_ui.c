#include "scope_ui.h"

#include <string.h>

#include "battery.h"
#include "gd32f303.h"
#include "gen.h"
#include "hw.h"
#include "keys.h"
#include "lcd.h"
#include "log.h"
#include "oscfmt.h"
#include "scope.h"
#include "ui/menu_scope.h"
#include "ui/scope_screen.h"
#include "usb.h"

#define DRAW_MS 100U     // at most 10 frames a second
#define CHECK_MS 20U     // look for changes this often (about scope_poll's rate)
#define MEAS_MS 500U     // measurement panel refresh
#define TOAST_MS 1500U
#define LEVEL_STEP 5     // Up/Down move the trigger level by 0.2 div (counts)
#define COUNTS_PER_DIV 25

static ui_menu_t menu;
static ui_scope_view_t view, shown;
static bool force = true;
static uint32_t last_draw, last_check, last_meas, toast_until, flush_us, cycles_per_us;
static bool timed;
static const char *about_text;
static char about_buf[64];

// Settings kept here: what the panel measures, and the screen
static uint8_t meas_ch = 1;
static uint16_t meas_on = 1U << 0 | 1U << 2 | 1U << 3 | 1U << 4;  // Freq, Pk-pk, Max, Min (bit = row in MEAS)
static bool readouts = true;
static int32_t brightness = 5;  // stock's scale 1-10; boot duty 300 is about 5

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
static char meas_text[MEAS_N][14];

static int meas_row(uint16_t id) {
    for (unsigned i = 0; i < MEAS_N; i++) {
        if (MEAS[i].id == id) return (int)i;
    }
    return -1;
}


// ---- channels ----

// The menu steps one range; scope.c refuses those below 500 mV. From an unsettable range (CH2's boot 100 mV)
// any step lands on the lowest settable one.
static void range_step_to(int ch, int want) {
    struct scope_channel c;
    scope_channel(ch, &c);
    if (scope_range_settable(want)) {
        scope_set_range_ch(ch, want);
    } else if (!scope_range_settable(c.range)) {
        for (int r = 0; r < (int)scope_range_count(); r++) {
            if (scope_range_settable(r)) {
                scope_set_range_ch(ch, r);
                break;
            }
        }
    }
}

static int level_counts(const struct scope_trigger *t, const struct scope_channel *src) {
    long mv = (long)scope_range_mv(src->range);
    long n = (long)t->level_mv * COUNTS_PER_DIV;
    return (int)((n + (n < 0 ? -mv / 2 : mv / 2)) / mv);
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

static const char *level_text(char *buf, int mv) { return ui_fmt_si_short(buf, mv * 1e-3, "V"); }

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
    case UI_CH1_VDIV: case UI_CH2_VDIV: return c.range;
    case UI_CH1_POS: case UI_CH2_POS: return c.pos * 4;  // hundredths of a division
    case UI_TB_SCALE: return si.timebase;  // menu row = scope.c's index (test_timebase checks the lists)
    case UI_TRIG_SOURCE: return t.source - 1;
    case UI_TRIG_EDGE: return t.falling;
    case UI_TRIG_LEVEL: return t.level_mv;
    case UI_TRIG_SWEEP: return t.sweep;
    case UI_ACQ_DEPTH: return 1;  // 8K
    case UI_MEAS_SOURCE: return meas_ch - 1;
    case UI_DISP_READOUTS: return readouts;
    case UI_SYS_BRIGHTNESS: return brightness;
    case UI_SYS_POWERKEY: return 20;  // 2.0 s, main.c's POWER_OFF_MS
    case UI_GEN_OUTPUT: return gen_is_on();
    case UI_GEN_SHAPE: return (int32_t)gen_shape_now();  // menu order: sine, square, ramp (pulse not yet)
    case UI_GEN_FREQ: return (int32_t)(gen_freq() + 0.5);
    case UI_GEN_AMP: return (int32_t)gen_amplitude_mv();
    case UI_GEN_OFFSET: return (int32_t)gen_offset_mv();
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
    case UI_CH1_VDIV: case UI_CH2_VDIV: range_step_to(ch_of(id), (int)v); break;
    case UI_TB_SCALE: scope_set_timebase((unsigned)v); break;
    case UI_TRIG_SOURCE: scope_set_source((int)v + 1); break;
    case UI_TRIG_EDGE: scope_set_edge(v != 0); break;
    case UI_TRIG_LEVEL: scope_set_trigger_mv((int)v); break;
    case UI_TRIG_SWEEP: scope_set_sweep((enum scope_sweep)v); break;
    case UI_MEAS_SOURCE: meas_ch = (uint8_t)(v + 1); last_meas = 0; break;
    case UI_DISP_READOUTS: readouts = v != 0; break;
    case UI_SYS_BRIGHTNESS: {
        uint32_t b = (uint32_t)v * 10U;  // stock's 08031F24: b * (b / 10) + 60 for 10 x the setting
        brightness = v;
        lcd_backlight((uint16_t)(b * (b / 10U) + 60U > 1000U ? 1000U : b * (b / 10U) + 60U));
        break;
    }
    case UI_GEN_OUTPUT: gen_output(v != 0); break;
    case UI_GEN_SHAPE:
        if (v >= GEN_SINE && v <= GEN_PULSE) gen_shape((enum gen_shape)v);  // turns the output on, as stock
        break;
    case UI_GEN_FREQ: gen_set_freq((double)v); break;
    case UI_GEN_AMP: gen_set_amplitude(v); break;
    case UI_GEN_OFFSET: gen_set_offset(v); break;
    default: break;
    }
}

static void op_action(uint16_t id) {
    if (id == UI_SYS_ABOUT) {
        view.msg_title = "About";
        about_text = about_buf;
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
    case UI_TRIG_SWEEP: case UI_DISP_READOUTS: case UI_SYS_BRIGHTNESS: case UI_SYS_ABOUT: case UI_GEN_OUTPUT:
    case UI_GEN_FREQ: case UI_GEN_AMP: case UI_GEN_OFFSET: case UI_GEN_SHAPE:
        return true;
    case UI_TRIG_SOURCE: case UI_MEAS_SOURCE: return ch2_on();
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
        ui_fmt_si(o, MEAS[i].unit[0] == 's' ? v * 1e-12 : v, MEAS[i].unit);  // times come in picoseconds
    }
}

static void copy(char *dst, size_t n, const char *src) {
    size_t i = 0;
    for (; src[i] && i + 1 < n; i++) dst[i] = src[i];
    dst[i] = 0;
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
    memcpy(toast_keep, v->toast, sizeof toast_keep);
    memset(v, 0, sizeof *v);
    memcpy(v->toast, toast_keep, sizeof toast_keep);
    v->msg_title = msg;
    v->msg_text = msg ? about_text : 0;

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
    level_text(v->trig_level, t.level_mv);
    const struct scope_channel *src = &c[t.source == 2 ? 1 : 0];
    v->trig_y = (int16_t)(level_counts(&t, src) + src->pos);
    v->trig_x = 0;  // stock's horizontal offset 0: the trigger point sits at the grid's centre (likely)
    v->battery = battery_percent();
    v->usb = usb_configured();
    v->gen = gen_is_on();
    for (int i = 0; i < 2; i++) {
        v->ch[i].on = c[i].on;
        copy(v->ch[i].vdiv, sizeof v->ch[i].vdiv, scope_range_name(c[i].range));
        v->ch[i].coupling = "DC";
        v->ch[i].probe = "1X";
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
    static const char *const titles[4] = {"CH1", "CH2", "Trig", "Gen"};
    for (int i = 0; i < 4; i++) v->key_title[i] = titles[i];
    copy(v->key_value[0], sizeof v->key_value[0], scope_range_name(c[0].range));
    copy(v->key_value[1], sizeof v->key_value[1], c[1].on ? scope_range_name(c[1].range) : "OFF");
    copy(v->key_value[2], sizeof v->key_value[2], ui_sweep_names[t.sweep]);
    copy(v->key_value[3], sizeof v->key_value[3], v->gen ? "ON" : "OFF");
    v->key_colour[0] = UI_CH1;
    v->key_colour[1] = c[1].on ? UI_CH2 : 0;
    v->key_colour[3] = v->gen ? UI_GREEN : 0;
    v->gen_hz = (int32_t)(gen_freq() + 0.5);
    v->gen_mvpp = (int32_t)gen_amplitude_mv();
    v->gen_offset_mv = (int32_t)gen_offset_mv();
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
    shown = view;
    force = false;
    last_draw = now;
}

void scope_ui_init(const char *version) {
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

// ---- keys ----

static void direct_key(int key, uint32_t now) {
    struct scope_info si;
    struct scope_trigger t;
    struct scope_channel c1;
    char buf[24];
    scope_info(&si);
    scope_trigger(&t);
    scope_channel(1, &c1);
    switch (key) {
    case KEY_F1: ui_menu_open(&menu, &ui_ch1_menu, &ops); break;
    case KEY_F2: ui_menu_open(&menu, &ui_ch2_menu, &ops); break;
    case KEY_F3: ui_menu_open(&menu, &ui_trigger_menu, &ops); break;
    case KEY_F4: ui_menu_open(&menu, &ui_gen_menu, &ops); break;
    case KEY_MEASURE: ui_menu_open(&menu, &ui_measure_menu, &ops); break;
    case KEY_SYSTEM: ui_menu_open(&menu, &ui_scope_menu, &ops); break;
    case KEY_PLAY: scope_run(!si.running); break;
    case KEY_AUTO:
        gen_output(!gen_is_on());
        toast("Generator ", gen_is_on() ? "ON" : "OFF", now);
        break;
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
    case KEY_UP:
    case KEY_DOWN: {
        struct scope_channel src;
        scope_channel(t.source, &src);
        int step = (int)(scope_range_mv(src.range) * LEVEL_STEP / COUNTS_PER_DIV);
        scope_set_trigger_mv(t.level_mv + (key == KEY_UP ? step : -step));
        toast("Trigger level ", level_text(buf, scope_trigger_mv()), now);
        break;
    }
    case KEY_LEFT:
    case KEY_RIGHT:
        if (scope_set_range(c1.range + (key == KEY_RIGHT ? 1 : -1))) {
            scope_channel(1, &c1);
            toast("CH1 ", scope_range_name(c1.range), now);
        } else {
            toast("CH1 V/div: 500mV-10V", "", now);
        }
        break;
    case KEY_BACK:
        view.toast[0] = 0;
        break;
    default: return;
    }
    force = true;
}

void scope_ui_key(int key, uint32_t now) {
    if (view.msg_title) {  // any key closes the message box
        view.msg_title = 0;
        force = true;
        return;
    }
    if (!ui_menu_is_open(&menu)) {
        direct_key(key, now);
        return;
    }
    int r = ui_menu_key(&menu, key);
    if (r != UI_MENU_IGNORED) {
        force = true;
        return;
    }
    switch (key) {  // keys the menu doesn't use keep their direct meaning
    case KEY_PLAY: case KEY_AUTO: case KEY_CH12: case KEY_HOR: case KEY_TRIG: case KEY_MEASURE: case KEY_SYSTEM:
        direct_key(key, now);
        break;
    default: break;
    }
}

bool scope_ui_poll(uint32_t now) {
    if (now - last_meas >= MEAS_MS || last_meas == 0) {
        measure_refresh();
        last_meas = now ? now : 1;
    }
    if (view.toast[0] && (int32_t)(now - toast_until) >= 0) {
        view.toast[0] = 0;
    }
    if (now - last_draw < DRAW_MS || (!force && now - last_check < CHECK_MS)) {
        return false;
    }
    last_check = now;
    fill(&view);
    if (!force && !memcmp(&view, &shown, sizeof view)) {
        return false;
    }
    redraw(now);
    return true;
}

uint32_t scope_ui_flush_us(void) { return flush_us; }

void scope_ui_redraw(void) { force = true; }  // after an overlay drawn by someone else (power_ui.c)

uint32_t scope_ui_state(void) {
    const ui_item_t *it = ui_menu_item(&menu);
    if (!it) return 0;
    return menu.depth | (menu.editing ? 0x80U : 0U) | (uint32_t)it->id << 16;
}
