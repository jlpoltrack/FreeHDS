// The scope's backend for FreeHDS's own gateware (scope_hw.h; registers and record formats: docs/gateware-registers.md,
// the design: docs/gateware-firmware.md). Records of 4000 to 65536 values a channel; the FPGA draws the traces from
// them and measures what the screen shows.
#include "scope_hw.h"

#include <string.h>

#include "board.h"
#include "cal.h"
#include "fpga.h"
#include "hot.h"
#include "log.h"
#include "scope_priv.h"
#include "screenfreq.h"
#include "timebase.h"

// Indexes (gateware/rtl/fh_regs.vh)
#define R_LAYERS 0x03U
#define R_VERSION 0x05U
#define R_UNLOCK 0x0CU
#define R_OPEN 0x0DU
#define R_ACQ_CMD 0x10U
#define R_ACQ_MODE 0x11U
#define R_ACQ_DIV 0x12U
#define R_ACQ_PRE 0x14U
#define R_ACQ_POST 0x15U
#define R_ACQ_WAIT 0x16U
#define R_ACQ_SHIFT 0x18U
#define R_ACQ_STATUS 0x1AU
#define R_ACQ_FRAC 0x1BU
#define R_ACQ_SUB 0x1CU
#define R_ACQ_COUNT 0x1EU
#define R_ACQ_DELAY 0x20U
#define R_TRG_MODE 0x30U
#define R_TRG_LEVEL 0x31U
#define R_TRG_HYST 0x32U
#define R_TRG_LEVEL2 0x33U
#define R_TRG_COND 0x34U
#define R_TRG_T1 0x35U
#define R_TRG_T2 0x37U
#define R_TRG_HOLD 0x39U
#define R_TRG_COUNT 0x3BU
#define R_ADC_CLOCK 0x50U
#define R_ADC_DATA 0x51U
#define R_ADC_PHASE 0x53U
#define R_FE_ATT 0x60U
#define R_FE_LINES 0x61U
#define R_FE_POS1 0x62U
#define R_VRT_TRIM_A 0x64U
#define R_VRT_TRIM_B 0x65U
#define R_VRT_OFFSET 0x66U
#define R_VRT_CLIP 0x67U
#define R_VRT_POS 0x68U
#define R_RD_POS 0x70U
#define R_RD_DATA 0x71U
#define R_TRACE_CTRL 0xD0U
#define R_TRACE_START0 0xD1U
#define R_TRACE_STEP 0xD2U
#define R_TRACE_START1 0xD3U
#define R_TRACE_GAIN_A 0xD4U
#define R_TRACE_POS_A 0xD6U
#define R_TRACE_STEP_FINE 0xD8U
#define R_MEAS_SEQ 0x91U
#define R_MEAS_IDX 0x92U
#define R_MEAS_DATA 0x93U
#define R_POINTS_IDX 0x94U
#define R_POINTS_DATA 0x95U
#define R_FREQ_GATE 0x96U
#define R_FREQ_LEVEL 0x97U
#define R_REF_SHOW 0xD9U
#define R_REF_IDX 0xDAU
#define R_REF_DATA 0xDBU

#define MAP_VERSION 1U                   // the map this file drives: UNLOCK's key carries it
#define OPEN_OURS 0x0EU                  // the ADC, the front end's lines, the attenuators
#define OPEN_GEN 0x10U                   // gen.c's group: kept at boot, then gen.c's (fh_gen_group)
#define OPEN_ATT 0x08U
#ifndef BENCH_GROUPS
#define BENCH_GROUPS 0x1E                // the groups this build may open: all (CMakeLists.txt BENCH_GROUPS)
#endif
#ifndef BENCH_LOCKED
#define BENCH_LOCKED 0                   // 1: the rescue build, which never unlocks our gateware
#endif
#define GROUPS ((uint16_t)(BENCH_GROUPS & 0x1E))
#define CMD_START 1U
#define CMD_STOP 2U
#define CMD_FORCE 4U
#define ST_STATE 7U
#define ST_ARMED 3U
#define ST_AFTER 4U
#define ST_DONE 5U
#define ST_READY 8U
#define ST_REAL 0x10U
#define ST_REFUSED 0x20U
#define MODE_ONE 1U
#define MODE_ILV 2U
#define MODE_PEAK 4U
#define MODE_AUTO 0x10U
#define MODE_HRES 0x20U
#define MODE_ROLL 0x40U
#define CTRL_CH1 1U
#define CTRL_CH2 2U
#define CTRL_GRID 4U
#define CTRL_HOLD 8U
#define CTRL_DRAWN 0x40U
#define ATT_BUSY 0x100U
#define RING_WORDS 32768U
#define DELAY_MAX 0xFFFFFFU  // ACQ_DELAY's 24 bits
#define ONE_POINT 65536      // TRACE_STEP and TRACE_STEP_FINE: points a column, 1/65536

#define DEPTH_MAX 65536U      // values a channel: one channel's 32768 words
#define HYST 12               // stock's (cal_trig)
#define AC_SHIFT 20U          // AC trigger coupling: the mean over about 2^20 clocks (8 ms), our choice
#define RELAY_SETTLE_MS 100U  // after the attenuator lines moved, before the next capture (stock's RELAY_SETTLE_MS)
#define DRAW_WAIT_MS 50U      // a record's pass waited for at most this long before the next capture starts
#define AUTO_MIN_MS 100U      // Auto triggers by itself after one screen's time, at least this
#define ATT_LIMIT_MS 1000U    // an attenuator change not done by then is given up (logged): its rest is 100 ms
#define READ_TRIES 3          // a readout that a completing record overtook is read again from it
#define CENTRE2 297           // the trigger at x 160 - h: column 148 - h, whose centre is 148.5 columns in
#define COLS 300U             // the screen's columns, and POINTS' a channel
#define POINTS_NONE 0x807FU   // a column without a span
#define MEAS_WORDS 25U        // a channel's set: MAX to FALL_N
#define MEAS_CTR 64U          // CH1's counters (CH2's 8 on): SEQ, EDGES, CLOCKS
#define GATE_MIN_MS 100U      // the counters' gate: two screens' time within these (gate_ms)
#define GATE_MAX_MS 500U      // its clocks then stay below oscfmt's SCOPE_GATE_TIMEOUT
#define WIDTH_N_MAX 40        // oscfmt's limit on a width's count
#define REF_SLOTS 2U          // the reference slots: a slot's column c at screen x 11 + c, rows 20-219 drawn
#define REF_X0 11
#define REF_TOP 20
#define REF_BOTTOM 219
#define REF_NONE 0xFF00U      // a column without a span: top row below the bottom one

// A capture's format: a unit is what is read together, a word or (two channels) a min and a max word, or A's and B's
// high-resolution sums
struct layout {
    uint32_t div, step;     // clocks a sample; record values a screen column, 1/65536 (rounded: the gateware's)
    uint64_t num;           // and exactly: num / den, in 1/256 value
    uint32_t den;
    uint32_t len;           // values a channel in the record
    uint32_t nsum;          // high resolution: samples a value; its sum is shifted right by `shift`
    unsigned tb;            // its timebase
    uint16_t mode;          // ACQ_MODE without the auto bit
    uint8_t uv, uw;         // values and words in a unit
    uint8_t shift;
    bool one, ilv, peak, hres, roll;
};

static struct {
    bool off;                 // the gateware's map is not this file's: nothing is written
    bool run;                 // the acquisition runs: captures follow one another (Single: one)
    bool started, drawing;    // a capture is under way; its record waits for its trace pass
    bool over;                // the capture under way writes where a record would be shown: none is (begin)
    bool stop_pending;        // a Stop waits for the capture under way: its record ends the run (fh_stop_soon)
    bool refused, peak, hres;
    uint32_t depth;           // values a channel asked (scope_set_depth)
    uint16_t gate;            // FREQ_GATE as written
    uint32_t held_edges[2], held_clocks[2];  // the counters' last running count, kept with a stopped record
    bool att_wait, att_moved;  // an attenuator change: no capture until the lines moved and settled
    bool att_hold;            // from boot until the stored settings are in: the lines stay as found
    bool armed_seen, trig_seen;  // the capture under way seen armed, and after its trigger
    uint16_t clock;           // ADC_CLOCK as written
    uint16_t att;             // FE_ATT's lines as asked
    uint16_t ctrl;            // TRACE_CTRL's channel and graticule bits
    uint16_t ref_idx;         // where REF_DATA writes next, as REF_IDX moves on (0xFFFF: not known)
    uint32_t draw_at, att_at, att_since, armed_at, trig_at, wait_ms, start_at;
    struct layout cap;        // of the capture set up
    uint32_t pre, delay;      // its ACQ_PRE and ACQ_DELAY
    struct {                  // the record shown and read: the last complete one (roll: the ring as it fills)
        bool ok, real;
        struct layout l;
        int64_t trig256;      // the trigger's value index, 1/256
        uint32_t count;       // roll: words written, as last read
    } rec;
} fh;

// Every write of this backend: none under another map's gateware, whose registers mean something else
static void put(uint8_t reg, uint16_t v) {
    if (!fh.off) fpga_write(reg, v);
}

static uint32_t rd32(uint8_t reg) { return fpga_read(reg) | (uint32_t)fpga_read((uint8_t)(reg + 1)) << 16; }

static void wr32(uint8_t reg, uint32_t v) {
    put(reg, (uint16_t)v);
    put((uint8_t)(reg + 1), (uint16_t)(v >> 16));
}

static int64_t floor_div(int64_t a, int64_t b) { return a / b - (a % b != 0 && (a < 0) != (b < 0)); }

// ---- the capture's format ----

// Peak and high resolution only with a divider: at DIV 1 every sample is kept (peak's pairs would only halve the
// resolution, a sum of one sample adds none), so never interleaved
static void layout_of(unsigned t, struct layout *l) {
    struct timebase_acq a;
    l->one = !scope_two();
    timebase_acq_roll(t, l->one, scope_priv_rolls(t), &a);
    l->tb = t;
    l->ilv = a.mul == 2;
    l->div = a.div;
    l->roll = a.roll;
    l->peak = fh.peak && a.div >= 2;
    l->hres = fh.hres && a.div >= 2;
    l->uv = l->hres ? 1 : l->one || l->peak ? 2 : 1;
    l->uw = (l->peak || l->hres) && !l->one ? 2 : 1;
    l->mode = (uint16_t)((l->ilv ? MODE_ILV : l->one ? MODE_ONE : 0U) | (l->peak ? MODE_PEAK : 0U) |
                         (l->hres ? MODE_HRES : 0U) | (l->roll ? MODE_ROLL : 0U));
    // A sum of up to 256 x 128 fits 16 bits: shifted so it counts 128-256 a sample (docs/gateware-registers.md)
    l->nsum = l->hres ? a.div * (l->one ? 1U : 2U) : 1U;
    for (l->shift = 0; l->nsum > 256U << l->shift; l->shift++) {}
    // values a column: 125 MHz x mul / div x (s/div / 25), half that for two channels' sums; the gateware's step 0.025
    // at 5 ns/div is 1638, 0.02 % short, so positions far from the record take the exact one
    l->num = 32ULL * a.mul * timebase_ns(t);
    l->den = 25U * a.div * (l->hres && !l->one ? 2U : 1U);
    l->step = (uint32_t)((l->num * 256U + l->den / 2U) / l->den);
    uint32_t most = RING_WORDS * l->uv / l->uw, want = fh.depth ? fh.depth : TIMEBASE_DEPTH;
    l->len = want < most ? want : most;
}

static uint32_t words_of(const struct layout *l) { return l->len * l->uw / l->uv; }

// Clocks a value covers (not interleaved): two channels' sums take 2 x DIV for one value each
static uint32_t clocks_per_value(const struct layout *l) { return l->hres && !l->one ? 2U * l->div : l->div; }

// The time VALUES of the format take (a trigger delay's words counted as values), in ms
static float values_ms(const struct layout *l, float values) {
    float col_ms = (float)timebase_ns(l->tb) / 25e6f, cols = values * 256.0f * (float)l->den / (float)l->num;
    return cols * col_ms;
}

// A high-resolution sum in counts, rounded
static int8_t hres_count(uint16_t w, const struct layout *l) {
    int32_t n = (int32_t)(int16_t)w * (int32_t)(1U << l->shift), h = (int32_t)(l->nsum / 2U);
    int32_t q = (n >= 0 ? n + h : n - h) / (int32_t)l->nsum;
    return (int8_t)(q > 127 ? 127 : q < -128 ? -128 : q);
}

// What a measurement word counts a sample as: 256 for 8 bits, else the sum's own scale
static float meas_unit(const struct layout *l) {
    return l->hres ? (float)l->nsum / (float)(1U << l->shift) : 256.0f;
}

// The trigger's value: the screen's centre on the record's at h 0, as far as the record reaches. Before the record
// (h past half a record) PRE is 0 and DELAY the words from the trigger's to the record's first, rounded up.
static void place_trigger(const struct layout *l, int32_t h, uint32_t *pre, uint32_t *delay) {
    int64_t t = l->len / 2 - floor_div((int64_t)h * (int64_t)l->num, 256 * (int64_t)l->den);
    uint32_t even = l->uw == 2 ? ~1U : ~0U;  // a min and a max word: pairs
    if (t < 0) {
        int64_t d = (-t * l->uw + l->uv - 1) / l->uv;
        d += d & (l->uw == 2);
        *pre = 0;
        *delay = (uint32_t)(d > DELAY_MAX ? DELAY_MAX : d) & even;
        return;
    }
    *pre = ((uint32_t)(t > l->len - 1 ? l->len - 1 : t) * l->uw / l->uv) & even;
    *delay = 0;
}

// From the trigger word's start: SUB clocks, lane B's 4 ns, less FRAC of a trigger sample (8 ns, interleaved 4). The
// trigger's word is number PRE - DELAY of the record.
static int64_t trig_of(const struct layout *l, uint32_t pre, uint32_t delay, uint32_t sub, uint16_t frac) {
    int64_t base = ((int64_t)pre - delay) * l->uv / l->uw * 256, f = frac & 0xFFU;
    if (l->ilv) return base + (int64_t)sub * 512 + ((frac & 0x100U) ? 256 : 0) - f;  // two values a clock
    return base + ((int64_t)sub * 256 - f) / clocks_per_value(l);
}

// ---- the front end: scope.c's values in stock's units, which ours takes as they are ----

static void fe_lines(void) {
    uint16_t bwl = (uint16_t)(sc.ch1.bwl | sc.ch2.bwl << 1);
    put(R_FE_LINES, (uint16_t)(scope_fe_gain(true) | scope_fe_input() << 8 | bwl << 12));
}

// Half A is CH1; half B CH2, or CH1 again with one channel on (stock's B2-B7, 37/38 as one register each)
static void fe_vertical(void) {
    int32_t off, m;
    scope_fe_interleave(&off, &m);
    int16_t pos_b = scope_two() ? sc.ch2.pos : sc.ch1.pos;
    put(R_VRT_TRIM_A, scope_fe_trim(sc.ch1.range));
    put(R_VRT_TRIM_B, scope_fe_trim_b());
    put(R_VRT_OFFSET, (uint16_t)((uint8_t)off << 8));
    put(R_VRT_CLIP, (uint16_t)(m << 8 | m));
    put(R_VRT_POS, (uint16_t)((uint8_t)pos_b << 8 | (uint8_t)sc.ch1.pos));
}

static void fe_pos(int ch) { put((uint8_t)(R_FE_POS1 + ch - 1), scope_fe_pos_dac(ch)); }

static void start(void);
static void take_done(bool single_ends);
static uint32_t fh_fresh_ms(void);

// CMD_START. A capture past half the ring, or any after such a record, drops the shown one (acquire.v, and this file);
// with no record (dropped, or out of roll) any capture counts so: a Stop waits for it, as there is nothing to keep
static void begin(void) {
    put(R_ACQ_CMD, CMD_START);
    fh.armed_seen = fh.trig_seen = false;
    fh.start_at = board_millis();
    fh.over = !fh.cap.roll && (!fh.rec.ok || words_of(&fh.cap) > RING_WORDS / 2U ||
                               words_of(&fh.rec.l) > RING_WORDS / 2U);
    if (fh.over) fh.rec.ok = false;
}

// FE_ATT names only the channel whose line moves, and only when it moves; the gateware keeps 100 ms between changes.
// A capture under way stops and the next waits for the switch to settle.
static void fe_att(void) {
    uint16_t want = scope_fe_att(), sel = (want ^ fh.att) & 3U;
    if (!sel || fh.att_hold || !(GROUPS & OPEN_ATT)) return;
    put(R_FE_ATT, (uint16_t)(sel << 8 | want));
    fh.att = want;
    fh.att_wait = true;
    fh.att_moved = false;
    fh.att_since = board_millis();
    if (fh.started) put(R_ACQ_CMD, CMD_STOP);
    take_done(false);  // taken at the old range: shown, but a Single waits for one at the new
    fh.started = false;
}

// ---- trigger ----

static uint16_t ctrl_now(void) { return (uint16_t)(fh.ctrl | (fh.run && fh.started && !fh.cap.roll ? CTRL_HOLD : 0U)); }

// Stopped first, so a record completed meanwhile is taken, not written over; start() then follows its pass
static void restart(void) {
    if (!fh.started) return;
    put(R_ACQ_CMD, CMD_STOP);
    take_done(false);
    if (!fh.started) return;
    begin();
}

// A channel's DC level in counts for the frequency counters, which compare raw samples (no AC mean): with AC
// coupling too, its DC level (owner, 2026-12-18: the counters follow the trigger level)
static uint8_t counter_level(struct chan *c) {
    int16_t up, lo;
    cal_trig(c->trig_uv, scope_priv_range_mv(c->range), c->pos, false, &up, &lo);
    return (uint8_t)(int8_t)up;
}

// The counters' levels: lane A CH1's, lane B CH2's or, with one channel, CH1's again
static void write_counter_levels(void) {
    put(R_FREQ_LEVEL, (uint16_t)(counter_level(&sc.ch1) | counter_level(scope_two() ? &sc.ch2 : &sc.ch1) << 8));
}

// Stock's level in counts (cal_trig, its 12-count hysteresis): the level the edge crosses; the second level (runt,
// window, slope) the same way; and the counters'
static void write_level(void) {
    struct chan *c = scope_chan(sc.trig.source);
    int16_t up, lo;
    cal_trig(*scope_level_of(c), scope_priv_range_mv(c->range), scope_level_pos(c), sc.trig.falling, &up, &lo);
    put(R_TRG_LEVEL, (uint16_t)(sc.trig.falling ? lo : up));
    cal_trig(*scope_level2_of(c), scope_priv_range_mv(c->range), scope_level_pos(c), false, &up, &lo);
    put(R_TRG_LEVEL2, (uint16_t)up);
    put(R_TRG_HYST, HYST);
    write_counter_levels();
}

// Times in the trigger's samples (8 ns, interleaved 4): T1 and T2 compare whole samples, so a strict limit of an
// exact number of samples is neither shorter nor longer (OpenOSC's rule). Recomputed at each capture's setup.
static uint32_t samples_up(uint32_t ns, uint32_t step) { return (ns + step - 1U) / step; }  // w < this: w < ns
static uint32_t samples_past(uint32_t ns, uint32_t step) { return ns / step + 1U; }       // w >= this: w > ns

// Inside and Outside take the limits in either order, as OpenOSC sorts them (trigger_qualifier.cpp)
SLOW static void write_kind(void) {
    uint32_t step = fh.cap.ilv ? 4U : 8U, lo = sc.trig.low_ns, up = sc.trig.up_ns, t1 = 0, t2 = 0;
    uint32_t a = lo < up ? lo : up, b = lo < up ? up : lo;
    uint16_t cond = 1;  // TRG_COND: 0 w < T1, 1 w >= T1, 2 T1 <= w < T2, 3 w < T1 or w >= T2
    if (scope_trig_kind_timed((enum scope_trig_kind)sc.trig.kind)) {
        switch (sc.trig.when) {
        case SCOPE_WHEN_GREATER: t1 = samples_past(lo, step); break;
        case SCOPE_WHEN_LESS: cond = 0, t1 = samples_up(up, step); break;
        case SCOPE_WHEN_INSIDE: cond = 2, t1 = samples_past(a, step), t2 = samples_up(b, step); break;
        case SCOPE_WHEN_OUTSIDE: cond = 3, t1 = samples_up(a, step), t2 = samples_past(b, step); break;
        default: break;  // any width: w >= 0
        }
    } else if (sc.trig.kind == SCOPE_TK_TIMEOUT || sc.trig.kind == SCOPE_TK_NTH) {
        t1 = samples_up(lo, step);  // the time the level stays, or the idle time before the first edge counted
    }
    put(R_TRG_COND, cond);
    wr32(R_TRG_T1, t1);
    wr32(R_TRG_T2, t2);
    wr32(R_TRG_HOLD, samples_up(sc.trig.hold_ns, step));
    put(R_TRG_COUNT, sc.trig.nth);
}

// The longest a real trigger of the kind set needs from the arming, in ns: its limit, idle time or level time, and
// the holdoff (review of 3b7d0776: Auto's own trigger came first)
static uint32_t trig_need_ns(void) {
    uint32_t lo = sc.trig.low_ns, up = sc.trig.up_ns, t = 0;
    if (scope_trig_kind_timed((enum scope_trig_kind)sc.trig.kind)) {
        switch (sc.trig.when) {
        case SCOPE_WHEN_GREATER: t = lo; break;
        case SCOPE_WHEN_LESS: t = up; break;
        case SCOPE_WHEN_ANY: break;
        default: t = lo > up ? lo : up; break;  // inside, outside
        }
    } else if (sc.trig.kind == SCOPE_TK_TIMEOUT || sc.trig.kind == SCOPE_TK_NTH) {
        t = lo;
    }
    return t + sc.trig.hold_ns;  // each at most 1 s
}

// Auto triggers by itself after one screen's time, at least AUTO_MIN_MS, and the time the kind set needs
SLOW static void write_wait(void) {
    uint64_t ms = timebase_ns(sc.tb) * 12U / 1000000U;
    ms = (ms < AUTO_MIN_MS ? AUTO_MIN_MS : ms) + (trig_need_ns() + 999999U) / 1000000U;
    fh.wait_ms = ms > 34000U ? 34000U : (uint32_t)ms;  // 32 bits of 8 ns: 34 s
    wr32(R_ACQ_WAIT, fh.wait_ms * 125000U);
}

SLOW static void write_trigger(void) {
    bool b = sc.trig.source == 2 && scope_two();
    write_kind();
    write_wait();
    put(R_TRG_MODE, (uint16_t)((sc.trig.falling ? 1U : 0U) | (b ? 4U : 0U) | (uint16_t)(sc.trig.kind & 7U) << 4 |
                               (sc.trig.ac ? AC_SHIFT << 8 : 0U)));
    write_level();
    put(R_ACQ_MODE, (uint16_t)(fh.cap.mode | (sc.trig.sweep == SCOPE_SWEEP_AUTO ? MODE_AUTO : 0U)));
}

// The counters' gate: two screens' time, so a period the screen shows is counted, within 100-500 ms
static void write_gate(void) {
    uint64_t ms = timebase_ns(sc.tb) * 24U / 1000000U;
    uint16_t g = (uint16_t)(ms < GATE_MIN_MS ? GATE_MIN_MS : ms > GATE_MAX_MS ? GATE_MAX_MS : ms);
    if (g != fh.gate) put(R_FREQ_GATE, g);
    fh.gate = g;
}

static void fh_trigger(void) {
    write_trigger();
    restart();
}

static void fh_levels(int ch) {
    if (ch != sc.trig.source) {  // the other channel's level and position still set its counter's
        write_counter_levels();
        return;
    }
    write_level();
    restart();
}

// ---- the trace view ----

struct view {
    struct layout l;
    int64_t start256, trig256;  // record values at column 0's left edge, and the trigger's, 1/256
};

// The record shown: the trigger at x 160 - h; rolling, the newest value at the right edge (positions run across the
// ring's end once roll's ring has been written through). No record yet: the capture's plan.
static void view_of(struct view *v) {
    v->l = fh.rec.ok ? fh.rec.l : fh.cap;
    if (!v->l.num) {  // no format: another map, or none planned yet
        v->trig256 = v->start256 = 0;
        return;
    }
    if (v->l.roll) {
        uint32_t w = fh.rec.count % RING_WORDS;
        if (v->l.uw == 2) w &= ~1U;
        v->trig256 = (int64_t)w * v->l.uv / v->l.uw * 256;
        v->start256 = v->trig256 - floor_div(300 * (int64_t)v->l.num, v->l.den);
        return;
    }
    v->trig256 = fh.rec.ok ? fh.rec.trig256 : ((int64_t)fh.pre - fh.delay) * fh.cap.uv / fh.cap.uw * 256;
    v->start256 = v->trig256 - floor_div((CENTRE2 - 2 * (int64_t)sc.h_win) * (int64_t)v->l.num, 2 * (int64_t)v->l.den);
}

// A stopped record drawn at the V/div now: (sample - pos) x gain + pos, as stock's 6C-71
static void view_write(void) {
    struct view v;
    view_of(&v);
    int vpp = v.l.peak ? 2 : 1;  // values a trace point: a peak point spans its max and min
    int64_t s = floor_div(v.start256, vpp);
    s = s > 0xFFFFFFF ? 0xFFFFFFF : s < -0x10000000 ? -0x10000000 : s;
    uint32_t st = v.l.step / (uint32_t)vpp;
    st = st < 1 ? 1 : st > 0xFFFFFF ? 0xFFFFFF : st;
    put(R_TRACE_START0, (uint16_t)s);
    put(R_TRACE_START1, (uint16_t)((uint32_t)s >> 16));
    put(R_TRACE_STEP, (uint16_t)(st >> 8));
    put(R_TRACE_STEP_FINE, (uint16_t)(st & 0xFFU));
    for (int k = 0; k < 2; k++) {
        const struct chan *c = k ? &sc.ch2 : &sc.ch1;
        uint32_t mv = scope_priv_range_mv(c->range), was = scope_priv_range_mv(scope_priv_rec_range(c));
        uint32_t g = (was << 8) / mv;
        if (v.l.hres) g = (uint32_t)(((uint64_t)g << (8U + v.l.shift)) / v.l.nsum);  // a sum is nsum >> shift a count
        put((uint8_t)(R_TRACE_GAIN_A + k), (uint16_t)(g > 0xFFFF ? 0xFFFF : g));
        put((uint8_t)(R_TRACE_POS_A + k), (uint16_t)(c->pos - (int32_t)(c->pos * (int32_t)was / (int32_t)mv)));
    }
    fh.ctrl = (uint16_t)(CTRL_CH1 | (sc.ch2.on ? CTRL_CH2 : 0U) | CTRL_GRID);
    put(R_TRACE_CTRL, ctrl_now());
}

// ---- acquisition ----

// The record's pass is drawn before the next capture: with the columns held meanwhile, every record shows with its
// own trigger's view (a view applied late would draw it a sample off)
static void start(void) {
    if (fh.off || !fh.run || fh.started || fh.drawing || fh.att_wait || fh.refused) return;
    fh.started = true;
    put(R_TRACE_CTRL, ctrl_now());
    begin();
}

// The ADC's clocks on, half B's late for interleaving, each half's data on its clean edge, and with CH1 alone its input
// on both halves at every timebase (G3 high), as stock's `27` = 1 gives
static void adc_clock(bool late) {
    uint16_t v = (uint16_t)((late ? 3U : 1U) | (scope_chan_mask() == 1U ? 0x20U : 0U));
    v |= FH_ADC_EDGES(v);
    if (v == fh.clock) return;
    if ((v ^ fh.clock) & 2U) put(R_ADC_CLOCK, (uint16_t)(v & ~1U));  // lateness is taken only while the clocks are off
    put(R_ADC_CLOCK, v);
    fh.clock = v;
}

static void fh_capture(void) {
    if (fh.started) put(R_ACQ_CMD, CMD_STOP);  // a record completed during the writes below isn't lost
    take_done(false);  // before the setup it was taken with changes
    struct layout *l = &fh.cap;
    layout_of(sc.tb, l);
    adc_clock(l->ilv);
    put(R_LAYERS, sc.layers);
    fh.pre = fh.delay = 0;
    if (!l->roll) place_trigger(l, sc.h_win, &fh.pre, &fh.delay);
    wr32(R_ACQ_DIV, l->div);
    put(R_ACQ_SHIFT, l->shift);
    put(R_ACQ_PRE, (uint16_t)fh.pre);
    put(R_ACQ_POST, (uint16_t)(words_of(l) - fh.pre));
    wr32(R_ACQ_DELAY, fh.delay);
    write_trigger();  // ACQ_WAIT too
    write_gate();
    if (l->roll || fh.rec.l.roll) {  // roll writes over the shown record, and shows its ring at once
        fh.rec.ok = l->roll;
        fh.rec.l = *l;
        fh.rec.count = 0;
    }
    fh.refused = false;
    fh.started = fh.drawing = false;  // a new start below, also over one under way (the gateware restarts)
    start();
    view_write();
}

// single_ends: a Single's capture ends the run (not when a new setup takes over)
static void take_record(uint16_t s, bool single_ends) {
    uint32_t sub = rd32(R_ACQ_SUB);
    uint16_t frac = fpga_read(R_ACQ_FRAC);
    fh.rec.ok = true;
    fh.rec.real = (s & ST_REAL) != 0;
    fh.rec.l = fh.cap;
    fh.rec.trig256 = trig_of(&fh.cap, fh.pre, fh.delay, sub, frac);
    fh.started = false;
    if (single_ends && (sc.trig.sweep == SCOPE_SWEEP_SINGLE || fh.stop_pending)) fh.run = false;  // scope_poll: stopped
    if (!fh.run) fh.stop_pending = false;
    fh.drawing = fh.run && (sc.layers & 2U);
    fh.draw_at = board_millis();
    view_write();
}

// Before a capture under way is dropped (a stop, an attenuator change, a new setup): a record it completed since the
// last poll is the one the gateware now shows and reads, so its format and trigger are taken. A stop keeps a done one.
static void take_done(bool single_ends) {
    if (!fh.started || fh.cap.roll) return;
    uint16_t s = fpga_read(R_ACQ_STATUS);
    for (int k = 0; k < 8 && (s & ST_STATE) == ST_DONE && !(s & ST_READY); k++) s = fpga_read(R_ACQ_STATUS);
    if (s & ST_READY) take_record(s, single_ends);
}

static uint32_t roll_count(void) {
    uint32_t lo = fpga_read(R_ACQ_COUNT);  // 1E first: it passes its high half to 1F
    return lo | (uint32_t)fpga_read(R_ACQ_COUNT + 1) << 16;
}

static void meas_poll(struct scope_hw_status *st);
static void fh_run(bool run);

static void fh_poll(struct scope_hw_status *st) {
    if (fh.off) {
        *st = (struct scope_hw_status){.r3e = true, .stopped = true};
        return;
    }
    uint16_t s = fpga_read(R_ACQ_STATUS);
    uint32_t now = board_millis();
    // A Stop waits for a capture: none under way (refused, an attenuator change, a setup that rolls) stops now
    if (fh.stop_pending && (fh.cap.roll || !fh.started)) fh_run(false);
    if (fh.run && fh.cap.roll) {
        uint32_t c = roll_count();
        if (c != fh.rec.count) {
            fh.rec.count = c;
            view_write();
        }
    } else if (fh.started && (s & ST_REFUSED)) {
        fh.started = false;
        fh.refused = true;  // until the next setup: a refused one would only be refused again
        log_printf("FreeHDS gateware: capture refused (mode %04X)", fpga_read(R_ACQ_MODE));
    } else if (fh.started && (s & ST_READY)) {
        take_record(s, true);
    } else if (fh.started && (s & ST_STATE) == ST_ARMED && !fh.armed_seen) {
        fh.armed_seen = true;
        fh.armed_at = now;
    } else if (fh.started && (s & ST_STATE) == ST_AFTER && !fh.trig_seen) {
        fh.trig_seen = true;
        fh.trig_at = now;
    }
    // signed: take_record above may set draw_at after `now` was read (review of 3b7d0776)
    if (fh.drawing && ((fpga_read(R_TRACE_CTRL) & CTRL_DRAWN) || (int32_t)(now - fh.draw_at) >= (int32_t)DRAW_WAIT_MS))
        fh.drawing = false;
    if (fh.att_wait && now - fh.att_since >= ATT_LIMIT_MS) {
        log_printf("FreeHDS gateware: the attenuator lines did not move in %u ms (FE_ATT %04X): captures go on",
                   ATT_LIMIT_MS, fpga_read(R_FE_ATT));
        fh.att_wait = false;
    }
    if (fh.att_wait) {
        if (fpga_read(R_FE_ATT) & ATT_BUSY) {
            fh.att_moved = false;
        } else if (!fh.att_moved) {
            fh.att_moved = true;
            fh.att_at = now;
        } else if (now - fh.att_at >= RELAY_SETTLE_MS) {
            fh.att_wait = false;
        }
    }
    start();
    // Normal: no longer triggered once a capture waits armed longer than Auto would
    bool waits = fh.started && fh.armed_seen && (s & ST_STATE) == ST_ARMED && now - fh.armed_at > fh.wait_ms;
    *st = (struct scope_hw_status){.r3e = !fh.run, .r3c = s, .stopped = !fh.run, .triggered = fh.rec.real && !waits};
    meas_poll(st);
}

// A capture under way that wrote over the shown record and isn't complete (its ACQ_STATUS in *s): stopping it now
// would leave no record
static bool busy(uint16_t *s) {
    if (fh.off || !fh.run || !fh.started || !fh.over || fh.cap.roll) return false;
    *s = fpga_read(R_ACQ_STATUS);
    return !(*s & (ST_READY | ST_REFUSED));
}

// Its time left: after the trigger, the post-trigger words' (review of 5bedc87a: a late trigger read as past its
// time); else fresh_ms's from its start. Armed past that, not known (Normal or Single waiting for a trigger).
static uint32_t fh_busy_ms(void) {
    uint16_t s;
    if (!busy(&s)) return 0;
    uint32_t now = board_millis(), need = fh_fresh_ms(), gone = now - fh.start_at;
    if ((s & ST_STATE) == ST_AFTER) {
        if (!fh.trig_seen) fh.trig_seen = true, fh.trig_at = now;
        float values = (float)(words_of(&fh.cap) - fh.pre + fh.delay) * (float)fh.cap.uv / (float)fh.cap.uw;
        uint32_t post = (uint32_t)(values_ms(&fh.cap, values) * 1.125f) + 5U, since = now - fh.trig_at;
        return since < post ? post - since : 1U;
    }
    if (gone < need) return need - gone;
    return (s & ST_STATE) == ST_ARMED ? UINT32_MAX : 1U;
}

// A Stop lets such a capture finish: its record ends the run (take_record), however long it takes (no wait here)
static bool fh_stop_soon(void) {
    uint16_t s;
    if (!busy(&s)) return false;
    fh.stop_pending = true;
    return true;
}

static bool fh_has_record(void) { return fh.rec.ok; }

static void fh_run(bool run) {
    fh.stop_pending = false;
    if (run) {  // scope.c's full setup follows and starts it
        fh.run = true;
        return;
    }
    put(R_ACQ_CMD, CMD_STOP);  // the last complete record stays, shown and read
    take_done(false);
    if (fh.started && fh.over && !fh.rec.ok) log_printf("FreeHDS gateware: stopped mid-capture: no record");
    if (fh.run && fh.cap.roll) fh.rec.count = roll_count();
    fh.run = false;
    fh.started = false;
    fh.drawing = false;
    view_write();
}

static void fh_force(void) {
    if (fh.started) put(R_ACQ_CMD, CMD_FORCE);
}

static void fh_peak(bool on) { fh.peak = on; }
static void fh_hires(bool on) { fh.hres = on; }
static void fh_set_depth(uint32_t values) { fh.depth = values; }

static void fh_layers(void) { put(R_LAYERS, sc.layers); }

static void fh_view(void) {
    put(R_LAYERS, sc.layers);
    view_write();
}

// ---- the front end's calls ----

static void fh_channel(int ch) {
    fe_vertical();
    fe_att();
    fe_lines();
    fe_pos(ch);
    fh_levels(ch);
}

static void fh_position(int ch) {
    fe_pos(ch);
    fe_vertical();
    fh_levels(ch);
}

static void fh_ch2(bool on) {
    (void)on;
    fe_vertical();
    fe_lines();
    fe_pos(2);
    write_trigger();
    view_write();  // CH2's trace shown or not
}

// Stock's D0 moves the interleaved halves apart; ours has one fixed phase (FH_ADC_PHASE), so d0 changes nothing
static void fh_trims(bool d0, bool zero1, bool zero2) {
    (void)d0;
    fe_vertical();
    if (zero1) fe_pos(1);
    if (zero2) fe_pos(2);
}

// No relay pulse in ours. Before a hand-over the lock shuts every group, as docs/gateware-plan.md "Safety" asks.
static void fh_relay_poll(void) {}
static void fh_relay_release(void) { put(R_UNLOCK, 0); }

// ---- readings ----

struct reader {
    struct layout l;
    bool b, none;    // channel 2's byte; a channel the record doesn't hold (zeros)
    int64_t unit;    // the unit held
    int8_t v[2];
};

static void rd_begin(struct reader *r, const struct layout *l, int ch) {
    r->l = *l;
    r->b = ch == 2;
    r->none = ch == 2 && l->one;
    r->unit = -2;
}

// Value k of the record (rolling: of the ring, wrapping); 0 outside it. A unit after the last is read on, others seek.
static int8_t rd_value(struct reader *r, int64_t k) {
    const struct layout *l = &r->l;
    if (r->none) return 0;
    if (l->roll) {
        int64_t n = (int64_t)RING_WORDS * l->uv / l->uw;
        k = (k % n + n) % n;
    } else if (k < 0 || k >= l->len) {
        return 0;
    }
    int64_t u = k / l->uv;
    if (u != r->unit) {
        if (u != r->unit + 1) put(R_RD_POS, (uint16_t)((u * l->uw) & (RING_WORDS - 1)));
        uint16_t w0 = fpga_read(R_RD_DATA), w1 = l->uw == 2 ? fpga_read(R_RD_DATA) : 0;
        int8_t lo0 = (int8_t)(uint8_t)w0, hi0 = (int8_t)(uint8_t)(w0 >> 8);
        if (l->hres) {  // a sum a word: two channels A's, then B's
            r->v[0] = hres_count(r->b && l->uw == 2 ? w1 : w0, l);
        } else if (l->uw == 2) {  // a min word, B over A, then the max word: max first
            r->v[0] = r->b ? (int8_t)(uint8_t)(w1 >> 8) : (int8_t)(uint8_t)w1;
            r->v[1] = r->b ? hi0 : lo0;
        } else if (l->uv == 1) {  // two channels: B over A
            r->v[0] = r->b ? hi0 : lo0;
        } else {  // one channel: the earlier sample low; peak: max high, min low, max first
            r->v[0] = l->peak ? hi0 : lo0;
            r->v[1] = l->peak ? lo0 : hi0;
        }
        r->unit = u;
    }
    return r->v[k % l->uv];
}

// While captures follow each other, one may complete before or during a readout: the gateware then shows and reads
// the new record (ACQ_STATUS bit 3). Take it first, as fh_poll would; true if one completed since the last call.
static bool overtaken(void) {
    if (!fh.started) return false;
    uint16_t s = fpga_read(R_ACQ_STATUS);
    if (!(s & ST_READY)) return false;
    take_record(s, true);
    return true;
}

static void screen_once(int ch, int8_t *dst, unsigned n);

// The 600 screen points as the shown pass drew them (POINTS_DATA's top bytes, before gain and position), read between
// two equal MEAS_SEQ: 300 reads, against a record readout's up to thousands. False if no pass of the record shows.
static bool screen_points(int ch, int8_t *dst) {
    if (!(fpga_read(R_TRACE_CTRL) & CTRL_DRAWN)) return false;
    for (int k = 0; k < READ_TRIES; k++) {
        uint16_t seq = fpga_read(R_MEAS_SEQ);
        put(R_POINTS_IDX, ch == 2 ? 0x200U : 0U);
        for (unsigned c = 0; c < COLS; c++) {
            uint16_t w = fpga_read(R_POINTS_DATA);
            dst[2 * c] = w == POINTS_NONE ? 0 : (int8_t)(uint8_t)(w >> 8);
            dst[2 * c + 1] = w == POINTS_NONE ? 0 : (int8_t)(uint8_t)w;
        }
        if (fpga_read(R_MEAS_SEQ) == seq) return true;
    }
    return false;
}

// 300 columns of the view as (max, min), all from one record: the screen's points, else (no pass shown yet, sums not
// counting 256 a sample) the record read as the gateware's columns span it
static int fh_screen(int ch, int8_t *dst, unsigned n) {
    overtaken();
    if (!fh.rec.ok) return -1;
    struct view v;
    view_of(&v);
    bool points = n == 2 * COLS && !v.l.roll && (!v.l.hres || meas_unit(&v.l) == 256.0f);
    if (!points || !screen_points(ch, dst)) {
        for (int k = 0; k < READ_TRIES; k++) {
            screen_once(ch, dst, n);
            if (!overtaken()) break;
        }
    }
    sc.info.readouts++;
    return (int)n;
}

// At a sample a column or less, the sample at its centre twice. Edges in 1/65536 value, as the gateware places them.
static void screen_once(int ch, int8_t *dst, unsigned n) {
    struct view v;
    view_of(&v);
    struct reader r;
    rd_begin(&r, &v.l, ch);
    int64_t step = v.l.step;
    for (unsigned c = 0; c < n / 2; c++) {
        int64_t lo = v.start256 * 256 + (int64_t)c * step, hi = lo + step;
        if (step <= ONE_POINT) {
            dst[2 * c] = dst[2 * c + 1] = rd_value(&r, floor_div(lo + hi, 2 * ONE_POINT));
            continue;
        }
        int8_t mx = -128, mn = 127;
        for (int64_t k = floor_div(lo + ONE_POINT - 1, ONE_POINT), e = floor_div(hi + ONE_POINT - 1, ONE_POINT); k < e;
             k++) {
            int8_t x = rd_value(&r, k);
            mx = x > mx ? x : mx;
            mn = x < mn ? x : mn;
        }
        dst[2 * c] = mx;
        dst[2 * c + 1] = mn;
    }
}

// From value first; rolling, of the len values up to the newest
static bool fh_record(int ch, int8_t *dst, uint32_t first, unsigned n, uint32_t len, struct deep_info *d) {
    (void)len;
    d->mode_wait_ms = d->ready_wait_ms = 0;
    overtaken();
    if (!fh.rec.ok) {
        log_printf("deep read CH%d: no record yet", ch);
        return false;
    }
    for (int k = 0; k < READ_TRIES; k++) {
        struct view v;
        view_of(&v);
        struct reader r;
        rd_begin(&r, &v.l, ch);
        int64_t k0 = v.l.roll ? v.trig256 / 256 - (int64_t)v.l.len + first : (int64_t)first;
        for (unsigned i = 0; i < n; i++) {
            dst[i] = rd_value(&r, k0 + i);
            if (i % DEEP_BLOCK == DEEP_BLOCK - 1) board_watchdog_feed();
        }
        if (!overtaken()) break;
    }
    return true;
}

// The shown record's values a second: its own timebase's, which a Stop before a new setup's first record keeps
static double value_rate(const struct layout *l) {
    return l->num ? timebase_rate(l->tb, l->one) / (l->hres && !l->one ? 2 : 1) : 0;
}

static void fh_window(struct scope_window *w) {
    struct view v;
    view_of(&v);
    struct timebase_acq a;
    timebase_acq_roll(v.l.tb, v.l.one, v.l.roll, &a);
    int64_t t = floor_div(v.trig256, 256), len = v.l.len;
    t = t < 0 ? 0 : t > len ? len : t;  // rolling, the newest value's place in the ring
    *w = (struct scope_window){
        .start = (int32_t)floor_div(v.start256, 256),
        .step = a.step,
        .columns = 300,
        .rate_hz = value_rate(&v.l),
        .len = v.l.len,
        .roll = v.l.roll,
        .trig = (double)v.trig256 / 256.0,  // exact: a delay puts it past float's 2^24
        .pre = (uint32_t)t,
        .post = (uint32_t)(len - t),
    };
}

// The marks where the view draws the trace: the trigger's x from its value, the map from the view's columns; rolling,
// stock's (no trigger: x of h, no map). A cursor's column is a 25th of the record's own timebase.
static void fh_display(struct scope_display *d) {
    struct view v;
    view_of(&v);
    *d = (struct scope_display){.trig_x = -sc.h_win, .s_per_col = (float)timebase_ns(v.l.tb) / 25e9f,
                                .rate_hz = (float)value_rate(&v.l)};
    if (v.l.roll || !v.l.num) return;  // !num: no format (another map, or none taken yet)
    // value u (1/256) from column 0's left edge sits at x 11.5 + u den / num: the nearest pixel right of x 160
    d->trig_x = (int32_t)floor_div((v.trig256 - v.start256) * v.l.den - 148 * (int64_t)v.l.num, (int64_t)v.l.num);
    d->map_len = v.l.len;
    d->map_start = (int32_t)floor_div(v.start256, 256);
    d->map_span = (int32_t)((300U * v.l.num + v.l.den * 128ULL) / (v.l.den * 256ULL));
    d->map_trig = v.trig256 >= 0 && v.trig256 < (int64_t)v.l.len * 256 ? (int32_t)(v.trig256 / 256) : -1;
}

// gen.c's group, open from its gen_init on: 1 when it was shut (54 and 56 cleared, writes dropped), -1 when
// this build or the gateware can't open it
static int fh_gen_group(bool open) {
    if (fh.off || !(GROUPS & OPEN_GEN)) return open ? -1 : 0;
    uint16_t was = fpga_read(R_OPEN), now = (uint16_t)(open ? was | OPEN_GEN : was & ~OPEN_GEN);
    if (now != was) put(R_OPEN, now);
    if (open && !(fpga_read(R_OPEN) & OPEN_GEN)) return -1;  // locked (the PLL's lock was lost): it doesn't take
    return open && !(was & OPEN_GEN) ? 1 : 0;
}

// ---- measurements: the gateware's set of the shown pass, in stock's units (scope.h struct scope_meas) ----

// n words from idx between two equal SEQ reads (MEAS_SEQ, or a counter's own SEQ at idx): one set's
static bool meas_read(uint8_t idx, uint16_t *w, unsigned n, bool counter) {
    if (fh.off) return false;
    for (int k = 0; k < READ_TRIES; k++) {
        put(R_MEAS_IDX, idx);
        uint16_t seq = counter ? fpga_read(R_MEAS_DATA) : fpga_read(R_MEAS_SEQ);
        for (unsigned i = 0; i < n; i++) w[i] = fpga_read(R_MEAS_DATA);
        if (counter) put(R_MEAS_IDX, idx);
        if ((counter ? fpga_read(R_MEAS_DATA) : fpga_read(R_MEAS_SEQ)) == seq) return true;
    }
    return false;
}

static uint32_t u32_of(const uint16_t *w) { return w[0] | (uint32_t)w[1] << 16; }
static int64_t u48_of(const uint16_t *w) { return (int64_t)(w[0] | (uint64_t)w[1] << 16 | (uint64_t)w[2] << 32); }
static int64_t s48_of(const uint16_t *w) {
    int64_t v = u48_of(w);
    return v >= (int64_t)1 << 47 ? v - ((int64_t)1 << 48) : v;
}

static int16_t counts_of(int16_t v, float unit) {
    float c = (float)v / unit;
    return (int16_t)(c < 0 ? c - 0.5f : c + 0.5f);
}

// A width's events as stock's (sum, count) pair: count up to 40, the sum within 16 bits, in units of 2^j points
static void width_pair(const uint16_t *w, unsigned j, int16_t *sum, int16_t *n) {
    uint32_t total = u32_of(w), k = w[2];
    *sum = *n = 0;
    if (!k) return;
    float avg = (float)total / (float)k / (float)(1U << j);
    int out = k > WIDTH_N_MAX ? WIDTH_N_MAX : (int)k;
    while (out > 1 && avg * (float)out > 32767.0f) out--;
    if (avg * (float)out > 32767.0f) return;
    *sum = (int16_t)(avg * (float)out + 0.5f);
    *n = (int16_t)out;
}

// Max, min, mean, RMS over the screen's points, as stock's: counts on the screen (the position added), the RMS about
// the position; periods, widths and edges in points (in 2^j of them where a count passes 16 bits) at the matching rate;
// the frequency from the counter, its count kept while stopped as stock's
static void fh_measure(int ch, struct scope_meas *m) {
    const struct chan *c = scope_chan(ch);
    struct view v;
    view_of(&v);
    int k = ch == 2 ? 1 : 0;
    *m = (struct scope_meas){.on = c->on, .pos = c->pos, .values = SCOPE_SCREEN_POINTS, .max = c->pos, .min = c->pos};
    m->mv = scope_priv_range_mv(scope_priv_rec_range(c)) * c->probe;
    if (!v.l.num) return;  // no format: nothing measured
    uint16_t ctr[5];
    if (sc.running && !sc.paused && meas_read((uint8_t)(MEAS_CTR + 8 * k), ctr, 5, true)) {
        fh.held_edges[k] = u32_of(ctr);
        fh.held_clocks[k] = u32_of(ctr + 2) | (ctr[4] ? 0x80000000U : 0U);  // past 32 bits: oscfmt gives none
    }
    m->gate_cycles = fh.held_edges[k];
    m->gate_ticks = fh.held_clocks[k];
    uint16_t w[MEAS_WORDS];
    uint32_t n = 0;
    if (meas_read((uint8_t)(32 * k), w, MEAS_WORDS, false)) n = u32_of(w + 8);
    float point_hz = (float)value_rate(&v.l) / (v.l.peak ? 2.0f : 1.0f);  // a peak point is a pair of values
    m->rate_hz = (double)point_hz;  // float's 7 digits: the readings show 4 or 5
    m->avg_sum = 600 * c->pos;
    if (!n) return;  // no points in view (or CH2 in a one-channel record): 0 V, no edges
    float u = meas_unit(&v.l);
    m->max = (int16_t)(counts_of((int16_t)w[0], u) + c->pos);
    m->min = (int16_t)(counts_of((int16_t)w[1], u) + c->pos);
    int32_t span = m->max - m->min;
    m->vamp = (uint16_t)(span > 255 ? 255 : span);  // no top and base: the swing
    float pts2 = 2.0f * (float)n;
    m->avg_sum = (int32_t)(((float)s48_of(w + 2) / pts2 / u + (float)c->pos) * 600.0f);
    m->rms_sum = (int32_t)((float)u48_of(w + 5) / pts2 / (u * u) * 600.0f);
    unsigned j = 0;
    while ((n >> j) > 32767U) j++;
    float rate = point_hz / (float)(1U << j);
    m->rate_hz = (double)rate;
    // Edges as screenfreq.c takes the screen's: a swing of SF_MIN_SWING, a period of 2 points at least (the halves'
    // mismatch can cross the level a few times at one crossing), on the screen 4.5 (pairs 8) to 150 columns
    uint32_t periods = w[10] >= 2 ? w[10] - 1U : 0U, pspan = (uint32_t)(uint16_t)(w[12] - w[11]) >> j;
    if (periods && span >= SF_MIN_SWING && pspan >= 2U * periods) {
        m->periods = (int16_t)(periods > 32767U ? 32767U : periods);
        m->span = (int16_t)pspan;
        m->ctr_reads = m->ctr_group = 1;  // one set, consistent in itself
        float cols = (float)pspan / (float)periods * (float)(1U << j) * 65536.0f * (v.l.peak ? 2.0f : 1.0f) /
                     (float)v.l.step;
        if (periods >= 2 && cols >= (v.l.peak ? SF_MIN_COLS_PAIRS : SF_MIN_COLS) && cols <= SF_MAX_COLS)
            m->scr_hz = (double)(rate * (float)periods / (float)pspan);
    }
    if (span < SF_MIN_SWING) return;  // no edges in a flat trace: no widths or edge times either, as no period
    width_pair(w + 13, j, &m->pw_sum, &m->pw_n);
    width_pair(w + 16, j, &m->nw_sum, &m->nw_n);
    width_pair(w + 19, j, &m->rt_sum, &m->rt_n);
    width_pair(w + 22, j, &m->ft_sum, &m->ft_n);
}

// CH1's maximum and minimum of the last shown pass, screen counts as stock's 62 and 63; 0 without points
static void meas_poll(struct scope_hw_status *st) {
    uint16_t w[2];
    if (!meas_read(0, w, 2, false) || (int16_t)w[0] < (int16_t)w[1]) return;
    struct view v;
    view_of(&v);
    float u = meas_unit(&v.l);
    st->max = (int16_t)(counts_of((int16_t)w[0], u) + sc.ch1.pos);
    st->min = (int16_t)(counts_of((int16_t)w[1], u) + sc.ch1.pos);
}

static void fh_wait_stop(void) {}  // a stop is at once

static const volatile uint32_t *fh_trace(uint32_t *count) {
    static const volatile uint32_t none[1];
    *count = 0;
    return none;
}

// ---- reference slots ----

// A column of slot s, cut to the rows drawn; REF_IDX is written only where the last column's write didn't leave it
static void fh_ref_column(unsigned slot, int x, int top, int bottom) {
    int c = x - REF_X0;
    if (slot >= REF_SLOTS || c < 0 || c >= (int)COLS) return;
    top = top < REF_TOP ? REF_TOP : top;
    bottom = bottom > REF_BOTTOM ? REF_BOTTOM : bottom;
    uint16_t idx = (uint16_t)(slot << 9 | (unsigned)c);
    if (idx != fh.ref_idx) put(R_REF_IDX, idx);
    put(R_REF_DATA, top > bottom ? (uint16_t)REF_NONE : (uint16_t)(top << 8 | bottom));
    fh.ref_idx = c == (int)COLS - 1 ? (uint16_t)((slot ^ 1U) << 9) : (uint16_t)(idx + 1U);
}

static void fh_ref_show(unsigned mask) { put(R_REF_SHOW, (uint16_t)(mask & 3U)); }
static unsigned fh_ref_slots(void) { return fh.off ? 0U : REF_SLOTS; }  // another map's: the MCU draws them all

// ---- boot ----

// UNLOCK carries the map's version: a gateware of another stays locked, its hardware groups shut
static void fh_init(void) {
    bool peak = fh.peak, hres = fh.hres;
    uint32_t depth = fh.depth;
    memset(&fh, 0, sizeof fh);  // a reloaded gateware holds no record and runs nothing
    fh.peak = peak;  // scope.c's settings stand
    fh.hres = hres;
    fh.depth = depth;
    fh.ref_idx = 0xFFFFU;  // a core-only reset may find REF_IDX anywhere
    uint16_t version = fpga_read(R_VERSION);
    fh.off = version != MAP_VERSION || BENCH_LOCKED;
    if (fh.off) {
        log_printf("FreeHDS gateware map %u, this build drives %u: left locked, nothing written", version,
                   MAP_VERSION);
        return;
    }
    put(R_UNLOCK, (uint16_t)(0x5A00U | MAP_VERSION));
    put(R_OPEN, (uint16_t)(((fpga_read(R_OPEN) & OPEN_GEN) | OPEN_OURS) & GROUPS));
    put(R_ADC_DATA, 0);  // two's complement (docs/gateware-tracing.md)
    put(R_ADC_CLOCK, 0);  // half B's lateness (bit 1) is taken only with the clocks off: a core reset may leave them on
    put(R_ADC_PHASE, FH_ADC_PHASE);
    fh.clock = 0;
    adc_clock(false);
    fe_vertical();
    fe_lines();
    fe_pos(1);
    fe_pos(2);
    // The attenuators hold their state through boot: the lines as they are, until the stored ranges are in (fh_settled)
    uint16_t att = fpga_read(R_FE_ATT);
    fh.att = att & 3U;
    fh.att_hold = true;
    fh.att_wait = (att & ATT_BUSY) != 0;  // a request still waits: captures wait for it
    fh.att_moved = false;
    fh.att_since = board_millis();
    fh.run = true;
    scope_priv_setup(3);
    log_printf("FreeHDS gateware: version %u, build %04X%04X, unlocked %u, open %02X", version, fpga_read(0x07),
               fpga_read(0x06), fpga_read(R_UNLOCK), fpga_read(R_OPEN));
}

// The stored settings are in: FE_ATT once, naming only a channel whose line differs from the lines found at boot
static void fh_settled(void) {
    if (fh.off) return;
    fh.att_hold = false;
    fe_att();
}

// A record begun after a setup is in by: its time (the delay's too) and an eighth, Auto's own trigger's wait, 5 ms
static uint32_t fh_fresh_ms(void) {
    const struct layout *l = &fh.cap;
    if (l->roll || !l->num) return 0;
    float values = (float)l->len + (float)fh.delay * (float)l->uv / (float)l->uw;
    uint32_t wait = sc.trig.sweep == SCOPE_SWEEP_AUTO ? fh.wait_ms : 0U;
    return (uint32_t)(values_ms(l, values) * 1.125f) + wait + 5U;
}

// The next capture's length: the one asked, as its format holds it
static uint32_t fh_capture_depth(void) {
    struct layout l;
    layout_of(sc.tb, &l);
    return l.len;
}

// Stopped, the stored record's length (the pan's limits); else the next capture's
static uint32_t fh_depth(void) { return !fh.run && fh.rec.ok && !fh.rec.l.roll ? fh.rec.l.len : fh_capture_depth(); }

static void fh_shown(unsigned *tb, bool *one) {
    if (!fh.rec.ok || fh.rec.l.roll || !fh.rec.l.num) return;
    *tb = fh.rec.l.tb;
    *one = fh.rec.l.one;
}

const struct scope_hw scope_hw_fh = {
    .depth = fh_depth,
    .capture_depth = fh_capture_depth,
    .depth_max = DEPTH_MAX,
    .autoset = true,   // measure() reads the gateware's set since step 5 (docs/gateware-firmware.md)
    .selfcal = false,  // trims found before stage 4 maps the ADC clock's phase would be stored for the wrong one
    .trig_kinds = true,
    .init = fh_init,
    .poll = fh_poll,
    .relay_poll = fh_relay_poll,
    .relay_release = fh_relay_release,
    .channel = fh_channel,
    .position = fh_position,
    .ch2 = fh_ch2,
    .input = fe_lines,
    .bwl = fe_lines,
    .trims = fh_trims,
    .levels = fh_levels,
    .trigger = fh_trigger,
    .force = fh_force,
    .run = fh_run,
    .stop_soon = fh_stop_soon,
    .busy_ms = fh_busy_ms,
    .has_record = fh_has_record,
    .peak = fh_peak,
    .hires = fh_hires,
    .set_depth = fh_set_depth,
    .capture = fh_capture,
    .layers = fh_layers,
    .view = fh_view,
    .window = fh_window,
    .display = fh_display,
    .shown = fh_shown,
    .gen_group = fh_gen_group,
    .settled = fh_settled,
    .fresh_ms = fh_fresh_ms,
    .measure = fh_measure,
    .screen = fh_screen,
    .ref_slots = fh_ref_slots,
    .ref_column = fh_ref_column,
    .ref_show = fh_ref_show,
    .record = fh_record,
    .wait_stop = fh_wait_stop,
    .trace = fh_trace,
};
