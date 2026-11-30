// Scope screen: stock's FPGA boot setup (Tools-Bench hds25s/docs/fpga-registers.md, "Sequences"), in the order
// of the stock boot logged over SWD (out/firmware/swd-boot.log lines 1-234, generator table left out).
#include "scope.h"

#include "board.h"
#include "cal.h"
#include "fpga.h"
#include "log.h"
#include "timebase.h"

static uint16_t rec16(uint32_t off) { return (uint16_t)(CAL_REC[off] | CAL_REC[off + 1] << 8); }
static int16_t rec_s16(uint32_t off) { return (int16_t)rec16(off); }

// Record offsets (fpga-registers.md, "Calibration record"); 2 bytes per range, range 0 = 10 mV ... 9 = 10 V
#define REC_TRIM_CH1 0x282U   // reg 0x59, used as stored
#define REC_TRIM_CH2 0x2A2U   // reg 0x5A with both channels on
#define REC_TRIM_HALF 0x668U  // signed: reg 0x5A = 0x59 + this with CH1 alone (stock 0802317E)
#define REC_POS_A_CH1 0x202U  // position DAC at -3 div (pos -75 counts); 0x242: at +3 div
#define REC_POS_B_CH1 0x242U
#define REC_POS_A_CH2 0x222U
#define REC_POS_B_CH2 0x262U
#define REC_IL_A 0x4B0U  // interleave offset (reg 0xB3 with CH1 alone) at pos -75 and +75
#define REC_IL_B 0x4B8U
#define REC_D0 0x1EAU

#define COUNTS_PER_DIV 25
#define RANGE_MIN 5  // 500 mV: lower ranges need the attenuator switched (reg 0x2A, likely a relay): not here

static const struct {
    const char *name;
    uint16_t mv;
    uint8_t gain;  // reg 0x58 code at the BNC (fpga-registers.md, channel front end), same for CH2
} ranges[10] = {
    {"10mV", 10, 3},   {"20mV", 20, 0}, {"50mV", 50, 2}, {"100mV", 100, 6}, {"200mV", 200, 4},
    {"500mV", 500, 3}, {"1V", 1000, 0}, {"2V", 2000, 1}, {"5V", 5000, 6},   {"10V", 10000, 4},
};

// Stock's values on this unit (swd-boot.log, sweep-vdiv.txt), used only if the record looks wrong
static const uint16_t fb_trim[10] = {0x3B5, 0x3AA, 0x3B3, 0x3AC, 0x3B5, 0x3AE, 0x3B3, 0x3AF, 0x3AC, 0x3A7};
static const uint16_t fb_trim_ch2[10] = {0x3AA, 0x3AD, 0x3AD, 0x3AC, 0x3A8, 0x3AB, 0x3B0, 0x3AC, 0x3AA, 0x39F};
static const uint16_t fb_pos_ch1[10] = {0x3AAF, 0x3AA5, 0x3A79, 0x3A43, 0x39CA,
                                        0x3AB0, 0x3AA3, 0x3A89, 0x3A3C, 0x39C8};
#define FB_TRIM_HALF (-15)
#define FB_POS_CH2 0x3E7BU  // at CH2's boot setting, 100 mV and -50 counts
#define FB_IL (-9)
#define FB_D0 0x12U

struct chan {
    uint8_t range;
    int16_t pos;      // counts, 25 per division
    int16_t trig_mv;  // trigger level of this channel
    bool on;
};
// Stock's saved settings on this unit: CH1 1 V DC, trigger 480 mV rising auto; CH2 off at 100 mV, -2 div
static struct chan ch1 = {6, 0, 480, true}, ch2 = {3, -50, 0, false};
static struct {
    uint8_t source;
    bool falling;
    enum scope_sweep sweep;
} trig = {1, false, SCOPE_SWEEP_AUTO};

// Acquisition setup (fpga-registers.md, "Full acquisition setup"); 8K record
struct acq {
    uint32_t div, start, step, count, pre, post, len;
    int32_t shift;  // regs 0x22/0x23
    uint16_t mul, interp, comp, roll;
};
// The pass stock makes before its settings are loaded (swd-boot.log lines 22-53): fixed numbers
static const struct acq boot_defaults = {250, 0xFA0, 1, 300, 0xFC0, 0xFC0, 8000, -23, 1, 0, 0x96, 0};

#define TB_COUNT TIMEBASE_COUNT
#define TB_BOOT TIMEBASE_BOOT

static struct {
    bool ok, tdelay_ok;  // record parts plausible
    int16_t trim_half, il_a, il_b;
    uint8_t d0;
} cal;

static unsigned tb = TB_BOOT, tb_applied = TB_BOOT;
static bool running, ch2_applied;
static int roll_reg = -1;  // last reg 0x26, -1 before the first setup
static uint16_t layers;  // last reg 0x03
static struct scope_info info;

#define TRACE_LEN 512U
static volatile uint32_t trace[TRACE_LEN];
static uint32_t trace_n;

static void wr(uint8_t reg, uint16_t v) {
    fpga_write(reg, v);
    if (trace_n < TRACE_LEN) trace[trace_n++] = ((uint32_t)reg << 16) | v;
}

static void wr32(uint8_t reg, uint32_t v) {  // low half first, as stock
    wr(reg, (uint16_t)v);
    wr((uint8_t)(reg + 1), (uint16_t)(v >> 16));
}

static uint32_t rd32(uint8_t reg) { return fpga_read(reg) | (uint32_t)fpga_read((uint8_t)(reg + 1)) << 16; }

static void wait_ms(uint32_t ms) {
    uint32_t t0 = board_millis();
    while (board_millis() - t0 < ms) board_watchdog_feed();
}

static bool two(void) { return ch1.on && ch2.on; }
static struct chan *chan_of(int ch) { return ch == 2 ? &ch2 : &ch1; }

static uint16_t trim(uint8_t range) { return cal.ok ? rec16(REC_TRIM_CH1 + 2U * range) : fb_trim[range]; }
static uint16_t trim_ch2(uint8_t range) { return cal.ok ? rec16(REC_TRIM_CH2 + 2U * range) : fb_trim_ch2[range]; }

// Linear between the record's DAC values at -75 and +75 counts; truncation as stock (matches every logged value)
static uint16_t pos_dac(int ch, const struct chan *c) {
    if (!cal.ok) return ch == 1 ? fb_pos_ch1[c->range] : FB_POS_CH2;
    int32_t a = rec16((ch == 1 ? REC_POS_A_CH1 : REC_POS_A_CH2) + 2U * c->range);
    int32_t b = rec16((ch == 1 ? REC_POS_B_CH1 : REC_POS_B_CH2) + 2U * c->range);
    return (uint16_t)(a + (c->pos + 3 * COUNTS_PER_DIV) * (b - a) / (6 * COUNTS_PER_DIV));
}

// 0x29: DC (1) per channel; with one channel on, CH2's field carries CH1's code and 0x38 CH1's position
static void fe_link(void) {
    wr(0x37, (uint16_t)ch1.pos);
    wr(0x38, (uint16_t)(two() ? ch2.pos : ch1.pos));
    wr(0x29, 0x5);
}

// One channel: both ADC halves follow CH1's range (0x5A = 0x59 + half); two: 0x5A is CH2's own trim
static void fe_trim(void) {
    uint16_t t = trim(ch1.range);
    wr(0x59, t);
    wr(0x5A, two() ? trim_ch2(ch2.range) : (uint16_t)(t + cal.trim_half));
}

static uint16_t gain_code(void) {
    return (uint16_t)(ranges[ch1.range].gain | (ch2_applied ? ranges[ch2.range].gain << 3 : 0));
}

// CH2's code joins 0x58 only once CH2's settings are applied, as at stock's boot (swd-boot.log line 57)
static void fe_gain(void) {
    wr(0x2A, (uint16_t)((ch1.range >= RANGE_MIN ? 1U : 0U) | (ch2.range >= RANGE_MIN ? 2U : 0U)));
    wr(0x58, gain_code());
}

// CH1 alone: B2 = 0, B3 = interleave offset at CH1's position, clip limits symmetric around it.
// Two channels: no interleave, full clip range (stock's CH2 on, sweep-channel.txt).
static void fe_interleave(void) {
    int32_t off = 0, m = 0x7F;
    if (!two()) {
        int32_t p = ch1.pos + 3 * COUNTS_PER_DIV;
        if (p < 0) p = -p;
        off = cal.il_a + (p * (cal.il_b - cal.il_a) / 2) / (3 * COUNTS_PER_DIV);
        int32_t hi = 127 - off > 127 ? 127 : 127 - off;
        int32_t lo = -127 - off < -127 ? -127 : -127 - off;
        m = hi < -lo ? hi : -lo;
    }
    wr(0xB2, 0);
    wr(0xB3, (uint16_t)off);
    wr(0xB4, (uint16_t)m);
    wr(0xB5, (uint16_t)m);
    wr(0xB6, (uint16_t)-m);
    wr(0xB7, (uint16_t)-m);
}

// Stock's 08021278 (cal.c): level counts + position, clamped, 12-count hysteresis on the edge's side
static void fe_levels(int ch) {
    const struct chan *c = chan_of(ch);
    int16_t up, lo;
    cal_trig(c->trig_mv, ranges[c->range].mv, c->pos, trig.falling, &up, &lo);
    wr(ch == 1 ? 0x33 : 0x35, (uint16_t)up);
    wr(ch == 1 ? 0x34 : 0x36, (uint16_t)lo);
}

static void fe_pos(int ch, bool zero) {
    wr(ch == 1 ? 0x50 : 0x51, zero ? 0 : pos_dac(ch, chan_of(ch)));
    fe_interleave();
}

// Stock's first pass per channel, before its settings load (swd-boot.log lines 3-21, 70-88): DAC 0
static void fe_prepass(int ch) {
    fe_link();
    fe_trim();
    fe_trim();
    fe_link();
    fe_pos(ch, true);
    fe_levels(ch);
}

// Stock's V/div apply (lines 54-69, 119-135); no relay-drive pulse (0xAE/0x7F), as at stock's boot
static void fe_apply(int ch) {
    if (ch == 2) ch2_applied = true;
    fe_trim();
    fe_gain();
    fe_link();
    fe_pos(ch, false);
    fe_levels(ch);
}

// 250 MS/s (0x14 = 2) only with one channel on; trigger delay from the record (08038EA4) per timebase
static void acq_of(unsigned t, struct acq *a) {
    struct timebase_acq w;
    timebase_acq(t, !two(), &w);
    *a = (struct acq){w.div, w.start, w.step, w.count, w.pre, w.post, TIMEBASE_DEPTH, 0, w.mul, w.interp, 0,
                      w.roll ? 1 : 0};
    struct cal_tdelay d;
    if (cal.tdelay_ok && cal_tdelay(CAL_REC, w.rate_msps, w.step, w.interp, true, 0, &d)) {
        a->shift = d.shift;
        a->comp = d.r24;
    } else {
        timebase_fallback_shift(t, &a->shift, &a->comp);  // stock's on this unit, one channel
    }
}

static uint16_t chan_mask(void) { return (uint16_t)((ch1.on ? 1U : 0U) | (ch2.on ? 2U : 0U)); }

static void setup(const struct acq *a, uint16_t lay) {
    wr(0x27, chan_mask());
    wr(0x03, lay);
    layers = lay;
    if (roll_reg != a->roll) {  // stock writes the roll flag only when it changes
        wr(0x26, a->roll);
        roll_reg = a->roll;
    }
    wr(0x14, a->mul);
    wr32(0x12, a->div);
    wr32(0x22, (uint32_t)a->shift);
    wr32(0x1C, a->start);
    wr32(0x1E, a->step);
    wr32(0x20, a->count);
    wr32(0x15, a->pre);
    wr32(0x17, a->post);
    wr32(0x1A, a->len);
    wr(0x25, a->interp);
    wr(0x24, a->comp);
    wr(0x60, 0);
    wr(0x61, 0x12B);
    wr(0x6C, 0x400);
    wr(0x6E, 0);
    wr(0x70, 0);
    wr(0x6D, 0x400);
    wr(0x6F, 0);
    wr(0x71, 0);
    wr(0x10, 1);
    wr(0x27, chan_mask());
}

static void setup_with(uint16_t lay) {
    struct acq a;
    acq_of(tb, &a);
    setup(&a, lay);
    tb_applied = tb;
}

// Trace layer off while Single waits for its capture, as stock (080413AE); on otherwise
static void setup_current(void) { setup_with(trig.sweep == SCOPE_SWEEP_SINGLE ? 1 : 3); }

// Trigger word (08041BE8): edge bit 0, sweep bits 13:12, source bit 14; then coupling 0x2F (DC)
static void write_trigger(void) {
    wr32(0x31, (trig.falling ? 1U : 0U) | (uint32_t)trig.sweep << 12 | (uint32_t)(trig.source - 1) << 14);
    wr(0x2F, 0);
}

void scope_init(void) {
    unsigned bad = cal_check(CAL_REC);
    cal.ok = !(bad & CAL_BAD_FRONT);
    cal.tdelay_ok = !(bad & CAL_BAD_TDELAY);
    cal.trim_half = cal.ok ? rec_s16(REC_TRIM_HALF) : FB_TRIM_HALF;
    cal.il_a = cal.ok ? rec_s16(REC_IL_A) : FB_IL;
    cal.il_b = cal.ok ? rec_s16(REC_IL_B) : FB_IL;
    cal.d0 = cal.ok ? CAL_REC[REC_D0] : FB_D0;
    info.fallbacks = (cal.tdelay_ok ? 0U : SCOPE_FB_SHIFT) | (cal.ok ? 0U : SCOPE_FB_RECORD);
    if (bad) {
        log_printf("cal record 0x0807D800: check %X, FALLBACK to stock's values on this unit for those parts", bad);
    } else {
        log_printf("cal record 0x0807D800 plausible: values from it");
    }
    struct acq a;
    acq_of(TB_BOOT, &a);
    log_printf("cal 59=%04X 5A=%04X 50=%04X 51=%04X B3=%04X D0=%02X 22=%d 24=%04X (stock: 03B3 03A4 3AA3 3E7B "
               "FFF7 12 -147 0000)",
               trim(ch1.range), (uint16_t)(trim(ch1.range) + cal.trim_half), pos_dac(1, &ch1), pos_dac(2, &ch2),
               (uint16_t)cal.il_a, cal.d0, (int)a.shift, a.comp);

    wr(0xB8, 1);  // generator off (complement of 0x90)
    wr(0xF8, 1);
    fe_prepass(1);
    setup(&boot_defaults, 1);
    fe_apply(1);
    fe_prepass(2);
    setup(&boot_defaults, 1);
    fe_apply(2);
    wr(0x27, chan_mask());
    fe_link();
    wr(0x2D, 0);  // run
    wr(0xD0, cal.d0);
    wait_ms(2);
    wr(0xD1, 1);
    setup_with(1);  // stock's boot setups keep the trace layer off; its loop turns it on below
    setup_with(1);
    wr(0x2C, 0);  // XY off
    wr(0x76, 0);
    wr(0x2B, 0);  // sample mode
    write_trigger();  // CH1, rising, auto, DC
    fe_levels(1);
    fe_levels(2);
    wr(0x75, 0);  // no reference waveforms
    wr(0x90, 0);  // generator output off; its table and DACs are loaded by gen.c when asked
    wr(0xB8, 1);
    wr(0x03, 3);  // trace layer on, as stock's loop does in Auto (0802168A)
    layers = 3;
    wr(0xAE, 0);  // relay drive (likely) idle, as stock's loop leaves it
    wr(0x7F, 0);
    running = true;
    info.running = true;
    log_printf("scope_init: %lu writes, trace at 0x%08lX", trace_n, (uint32_t)(uintptr_t)trace);
}

// Stock's loop, every pass (08045528, emu-idle.log): period comparator D6/D7 (CH1), D8/D9 (CH2) from max/min,
// F2/F3 from E8/F1. Bypasses the trace, as the readout does. Without them a sine's noise counted as periods.
static void meas_levels(int16_t max, int16_t min, int k) {
    int16_t up, lo;
    cal_period_levels(max, min, &up, &lo);
    fpga_write((uint8_t)(0xD6 + 2 * k), (uint16_t)up);
    fpga_write((uint8_t)(0xD7 + 2 * k), (uint16_t)lo);
    fpga_write((uint8_t)(0xF2 + k), cal_edge_levels(fpga_read((uint8_t)(k ? 0xF1 : 0xE8))));
}

// Stock's 08021584: Auto shows TRIG or AUTo; Normal TRIG or READy, trace layer on at the first trigger;
// Single READy until the FPGA stops (0x3E = 1, likely), then STOP with the captured trace shown.
void scope_poll(void) {
    uint16_t s = fpga_read(0x3E), t = fpga_read(0x3C);
    info.r3e = s;
    info.r3c = t;
    info.max = (int16_t)fpga_read(0x62);
    info.min = (int16_t)fpga_read(0x63);
    meas_levels(info.max, info.min, 0);
    meas_levels((int16_t)fpga_read(0x65), (int16_t)fpga_read(0x66), 1);
    info.polls++;
    if (t) info.trig_polls++;
    if (!running || s == 1) {
        if (running && trig.sweep == SCOPE_SWEEP_SINGLE) {
            running = false;
            info.running = false;
            wr(0x03, 3);
            layers = 3;
            log_printf("single capture done (3E=1, 3C=%04X)", t);
        }
        info.state = SCOPE_STOP;
    } else if (trig.sweep == SCOPE_SWEEP_AUTO) {
        info.state = t ? SCOPE_TRIG : SCOPE_AUTO;
    } else if (trig.sweep == SCOPE_SWEEP_NORMAL && t) {
        if (layers != 3) {
            wr(0x03, 3);
            layers = 3;
        }
        info.state = SCOPE_TRIG;
    } else {
        info.state = SCOPE_READY;
    }
    if (info.polls <= 4) {
        log_printf("poll %lu: 3E=%04X 3C=%04X 62=%04X 63=%04X", info.polls, s, t, (uint16_t)info.max,
                   (uint16_t)info.min);
    }
}

void scope_run(bool run) {
    if (run) {
        wr(0x2D, 0);
        setup_current();
    } else {
        wr(0x2D, 1);
    }
    running = run;
    info.running = run;
    log_printf("%s at %s", run ? "run" : "stop", timebase_name(tb_applied));
}

// Back from another screen: both front ends, the trigger and its levels as set, then the acquisition running
// (stock's 0801050C(0) on :MODe OSC) or, stopped, the screen's window over the record kept
void scope_resume(bool run) {
    fe_apply(1);
    fe_apply(2);
    write_trigger();
    fe_levels(1);
    fe_levels(2);
    running = run;
    info.running = run;
    if (run) {
        wr(0x2D, 0);
        setup_current();
    } else {
        wr(0x2D, 1);
        scope_deep_restore();  // stopped: the window only, as its stopped branch
    }
    log_printf("scope resumed (%s) at %s", run ? "run" : "stop", timebase_name(tb_applied));
}

bool scope_set_range_ch(int ch, int r) {
    struct chan *c = chan_of(ch);
    if (r < RANGE_MIN || r > 9) {
        log_printf("CH%d V/div stays %s: limit (500mV-10V without the attenuator relay)", ch, ranges[c->range].name);
        return false;
    }
    c->range = (uint8_t)r;
    fe_apply(ch);
    log_printf("CH%d %s: 59=%04X 58=%04X 5%d=%04X", ch, ranges[r].name, trim(ch1.range), gain_code(),
               ch == 1 ? 0 : 1, pos_dac(ch, c));
    return true;
}

bool scope_set_range(int r) { return scope_set_range_ch(1, r); }

void scope_vdiv_step(int dir) { scope_set_range(ch1.range + dir); }

// Stock's :CH2:DISPlay ON/OFF (emulated, sweep-channel.txt): front end for the new channel set, then a full
// setup. OFF also rewrites B2-B7 for one channel, which stock leaves at the two-channel values.
bool scope_set_display(int ch, bool on) {
    if (ch != 2) return on;  // CH1 stays on
    if (on == ch2.on) return true;
    ch2.on = on;
    if (on) {
        fe_link();
        fe_trim();
        fe_link();
        fe_interleave();
        fe_levels(2);
    } else {
        fe_link();
        fe_trim();
        fe_trim();
        fe_link();
        fe_pos(2, false);
        fe_levels(2);
        if (trig.source == 2) {
            trig.source = 1;
            write_trigger();
        }
    }
    if (running) {
        setup_current();
    }
    log_printf("CH2 %s: 27=%u", on ? "on" : "off", chan_mask());
    return true;
}

bool scope_set_timebase(unsigned i) {
    if (i >= TB_COUNT) return false;
    tb = i;
    if (running) {
        setup_current();
    }
    log_printf("timebase %s%s%s%s", timebase_name(tb), timebase_verified(tb) ? "" : " (emulated values)",
               timebase_roll(tb) ? ", roll" : "", running ? "" : ", applies at run");
    return true;
}

void scope_timebase_step(void) { scope_set_timebase((tb + 1) % TB_COUNT); }

// Stock rewrites only 0x31 on an edge change; the thresholds move to the new edge's side here too
void scope_set_edge(bool falling) {
    trig.falling = falling;
    write_trigger();
    fe_levels(1);
    fe_levels(2);
    log_printf("trigger edge %s", falling ? "FALL" : "RISE");
}

bool scope_set_source(int ch) {
    if (ch != 1 && !(ch == 2 && ch2.on)) return false;
    trig.source = (uint8_t)ch;
    write_trigger();
    log_printf("trigger source CH%d", ch);
    return true;
}

// Stock (sweep-trigger.txt): trigger word, 0x2D = 0, full setup
void scope_set_sweep(enum scope_sweep s) {
    trig.sweep = s;
    write_trigger();
    wr(0x2D, 0);
    setup_current();
    running = true;
    info.running = true;
    log_printf("trigger sweep %s", s == SCOPE_SWEEP_AUTO ? "AUTO" : s == SCOPE_SWEEP_NORMAL ? "NORMAL" : "SINGLE");
}

// Kept to whole counts (stock: 250 mV at 200 mV/div reads back 248 mV), the level within +-4 div on screen
void scope_set_trigger_mv(int mv) {
    struct chan *c = chan_of(trig.source);
    long vdiv = ranges[c->range].mv;
    int n = cal_trig_counts(mv, vdiv);
    if (n + c->pos > 100) n = 100 - c->pos;
    if (n + c->pos < -100) n = -100 - c->pos;
    c->trig_mv = (int16_t)(n * vdiv / COUNTS_PER_DIV);
    fe_levels(trig.source);
    log_printf("trigger level CH%d %d mV (%d counts)", trig.source, c->trig_mv, n);
}

void scope_trigger(struct scope_trigger *t) {
    t->source = trig.source;
    t->falling = trig.falling;
    t->sweep = trig.sweep;
    t->level_mv = chan_of(trig.source)->trig_mv;
}

// Reads only; stock reads the same registers for :MEASurement (0803885C), the scaling is oscfmt.c's
void scope_measure(int ch, struct scope_meas *m) {
    const struct chan *c = chan_of(ch);
    int k = ch == 2 ? 1 : 0;
    struct acq a;
    acq_of(tb_applied, &a);
    m->on = c->on;
    m->max = (int16_t)fpga_read((uint8_t)(0x62 + 3 * k));
    m->min = (int16_t)fpga_read((uint8_t)(0x63 + 3 * k));
    m->vamp = fpga_read((uint8_t)(0xB0 + k));
    m->avg_sum = (int32_t)rd32((uint8_t)(0x68 + 2 * k));
    m->rms_sum = (int32_t)rd32((uint8_t)(0xF4 + 2 * k));
    m->periods = (int16_t)fpga_read((uint8_t)(0xD4 + k));
    m->span = (int16_t)fpga_read((uint8_t)(0xDE + k));
    uint8_t w = ch == 2 ? 0xE9 : 0xE0;  // sum, count pairs: PWID, NWID, RTime, FTime
    m->pw_sum = (int16_t)fpga_read(w);
    m->pw_n = (int16_t)fpga_read((uint8_t)(w + 1));
    m->nw_sum = (int16_t)fpga_read((uint8_t)(w + 2));
    m->nw_n = (int16_t)fpga_read((uint8_t)(w + 3));
    m->rt_sum = (int16_t)fpga_read((uint8_t)(w + 4));
    m->rt_n = (int16_t)fpga_read((uint8_t)(w + 5));
    m->ft_sum = (int16_t)fpga_read((uint8_t)(w + 6));
    m->ft_n = (int16_t)fpga_read((uint8_t)(w + 7));
    m->pos = c->pos;
    m->mv = ranges[c->range].mv;
    m->rate_hz = 125000000UL * a.mul / a.div;
    m->values = (uint16_t)a.count;
}

// Stock's screen readout (fpga-registers.md, "Screen points"). Its writes bypass the trace, which keeps setups.
int scope_read_screen(int ch, int8_t *dst, unsigned n) {
    uint8_t src = ch == 2 ? 0x4C : 0x4B;
    fpga_write(0x3A, 1);
    if (!running) fpga_write(0x11, 1);  // stopped: the FPGA resamples the stored record
    uint32_t t0 = board_millis();
    bool ready;
    while (!(ready = fpga_read(0x3B) == 1) && board_millis() - t0 < SCOPE_READOUT_TIMEOUT_MS) {
        board_watchdog_feed();
    }
    info.readout_wait_ms = board_millis() - t0;
    if (!ready) {
        fpga_write(0x4D, 1);
        info.readout_timeouts++;
        log_printf("readout CH%d: 3B not 1 after %lu ms", ch, info.readout_wait_ms);
        return -1;
    }
    (void)fpga_read(src);  // stock discards the first value
    for (unsigned i = 0; i < n; i++) dst[i] = (int8_t)(uint8_t)fpga_read(src);
    fpga_write(0x4D, 1);
    info.readouts++;
    return (int)n;
}

void scope_info(struct scope_info *s) {
    *s = info;
    s->timebase = (uint8_t)tb;
    s->range = ch1.range;
}
const char *scope_vdiv_name(void) { return ranges[ch1.range].name; }
const char *scope_timebase_name(void) { return timebase_name(tb); }
bool scope_timebase_verified(void) { return timebase_verified(tb); }
int scope_trigger_mv(void) { return chan_of(trig.source)->trig_mv; }

unsigned scope_range_count(void) { return 10; }
bool scope_range_settable(int r) { return r >= RANGE_MIN && r <= 9; }
uint32_t scope_range_mv(int r) { return r >= 0 && r <= 9 ? ranges[r].mv : 0; }
const char *scope_range_name(int r) { return r >= 0 && r <= 9 ? ranges[r].name : "?"; }
unsigned scope_timebase_count(void) { return TB_COUNT; }
uint64_t scope_timebase_ns(unsigned i) { return timebase_ns(i); }

void scope_channel(int ch, struct scope_channel *c) {
    const struct chan *s = chan_of(ch);
    c->on = s->on;
    c->range = s->range;
    c->pos = s->pos;
}

unsigned scope_timebase_applied(void) { return tb_applied; }
double scope_timebase_rate_hz(unsigned i) { return timebase_rate(i, !two()); }
const char *scope_timebase_name_of(unsigned i) { return timebase_name(i); }

const char *scope_state_name(enum scope_state s) {
    static const char *const names[] = {"STOP", "AUTO", "TRIG", "READY"};
    return names[s];
}

const volatile uint32_t *scope_trace(uint32_t *count) {
    *count = trace_n;
    return trace;
}

void scope_window(struct scope_window *w) {
    struct acq a;
    acq_of(tb_applied, &a);
    w->start = (int32_t)a.start + a.shift;
    w->step = a.step;
    w->columns = a.count / 2;  // 600 values are 300 (max, min) pairs
    w->rate_hz = timebase_rate(tb_applied, !two());  // nominal: stock's slow dividers are one below
    w->len = a.len;
    w->roll = a.roll != 0;
}

// Stock: 0x11 when stopped or waiting for a trigger (0804165E, 0803F052)
bool scope_redraw_needed(void) { return !running || info.state == SCOPE_READY; }

// Stock resumes a running acquisition with a full setup (08023FA6). Stopped, it leaves the deep window;
// we rewrite the screen's as its stopped redraw 0804132C(1) does, so readouts and display match again.
void scope_deep_restore(void) {
    if (running) {
        setup_current();
        return;
    }
    struct acq a;
    acq_of(tb_applied, &a);
    wr(0x03, layers);
    wr32(0x22, (uint32_t)a.shift);
    wr32(0x1C, a.start);
    wr32(0x1E, a.step);
    wr32(0x20, a.count);
    wr(0x25, a.interp);
    wr(0x24, a.comp);
    wr(0x27, chan_mask());
    wr(0x60, 0);
    wr(0x61, 0x12B);
    wr(0x6C, 0x400);
    wr(0x6E, 0);
    wr(0x70, 0);
    wr(0x6D, 0x400);
    wr(0x6F, 0);
    wr(0x71, 0);
    wr(0x11, 1);
}
