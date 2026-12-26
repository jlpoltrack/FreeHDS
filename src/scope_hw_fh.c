// The scope's backend for FreeHDS's own gateware (scope_hw.h; registers and record formats: docs/gateware-registers.md,
// the design: docs/gateware-firmware.md). Records of 4000 to 65536 values a channel; the FPGA draws the traces from
// them and measures what the screen shows.
#include "scope_hw.h"

#include <string.h>

#include "adc_ls.h"
#include "board.h"
#include "cal.h"
#include "fpga.h"
#include "hot.h"
#include "log.h"
#include "scope_priv.h"
#include "screenfreq.h"
#include "sinc.h"
#include "timebase.h"
#include "topbase.h"
#ifdef __arm__
#include "gd32f303.h"
#endif

// Indexes (gateware/rtl/fh_regs.vh)
#define R_LAYERS 0x03U
#define R_VERSION 0x05U
#define R_STATUS 0x08U
#define R_SCRATCH 0x09U
#define R_UNLOCK 0x0CU
#define R_OPEN 0x0DU
#define R_ACQ_CMD 0x10U
#define R_ACQ_MODE 0x11U
#define R_ACQ_DIV 0x12U
#define R_ACQ_PRE 0x14U
#define R_ACQ_POST 0x15U
#define R_ACQ_WAIT 0x16U
#define R_ACQ_SHIFT 0x18U
#define R_ACQ_RECORDS 0x19U
#define R_ACQ_STATUS 0x1AU
#define R_ACQ_FRAC 0x1BU
#define R_ACQ_SUB 0x1CU
#define R_ACQ_COUNT 0x1EU
#define R_ACQ_DELAY 0x20U
#define R_ACQ_PLACE 0x22U
#define R_SEG_SETUP 0x23U
#define R_SEG_DONE 0x24U
#define R_SEG_FIRST 0x25U
#define R_SEG_PLACE 0x26U
#define R_SEG_SHOW 0x27U
#define R_AVG_SHIFT 0x28U
#define R_SEG_COUNT 0x2AU
#define R_ACQ_FAST 0x2CU     // the HDS2202S's: bits 1:0 the rate, 125 MSa/s << n with DIV 1; bit 2 as below
#define FAST_PLACE 4U        // the trigger's place told in 1/256 ns at every rate (ACQ_FRAC signed)
#define FAST_SPARE 32U       // words a record above 125 MSa/s leaves free (ls_acquire.v)
#define R_TRG_MODE 0x30U
#define TRG_GEN 8U                       // its bit 3: the generator's cycle, +-64 counts about 0
#define R_TRG_LEVEL 0x31U
#define R_TRG_HYST 0x32U
#define R_TRG_LEVEL2 0x33U
#define R_TRIG_OUT 0x3CU
#define R_TRIG_OUT_WIDTH 0x3DU
#define R_TRG_COND 0x34U
#define R_TRG_T1 0x35U
#define R_TRG_T2 0x37U
#define R_TRG_HOLD 0x39U
#define R_TRG_COUNT 0x3BU
#define R_TRG_GEN_DELAY 0x3EU
#define R_TRG_SERIAL 0x3FU
#define TRG_GEN_DELAY 22U  // clocks: featcheck on the HDS242S, 2026-12-20 (21.86 and 22.03)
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
#define R_SHOT_ON 0xA5U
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
#define R_TRACE_PERSIST 0xDCU
#define R_TRACE_INTERP 0xDDU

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
#define CMD_PAUSE 8U         // the next capture of a run waits, the trigger running on; any other write ends it (REF_CURVE's images)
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
#define MODE_REPEAT 0x80U
#define MODE_SEG 0x100U
#define MODE_AVG 0x200U
#define SEG_RING 0x800U      // SEG_SETUP: go round until a stop
#define SEG_MAX 239U
#define RD_RAW 0x8000U       // RD_POS: an address of the whole memory
#define AVG_ONCE 0x100U      // AVG_SHIFT: stop with N captures in
#define CTRL_CH1 1U
#define CTRL_CH2 2U
#define CTRL_GRID 4U
#define CTRL_HOLD 8U
#define CTRL_DRAWN 0x40U
#define CTRL_LIVE 0x80U
#define CTRL_PASS 0x10U
#define CTRL_GATHER 0x100U
#define PLACE_REAL 0x8000U
#define ATT_BUSY 0x100U
#define RING_WORDS 32768U
#define DELAY_MAX 0xFFFFFFU  // ACQ_DELAY's 24 bits
#define ONE_POINT 65536      // TRACE_STEP and TRACE_STEP_FINE: points a column, 1/65536

#define DEPTH_MAX 65536U      // values a channel: one channel's 32768 words
#define SPAN_DIVS 16U         // a full-memory record spans at least this, as stock's 8000 values do
#define SHIFT_CIC2 0x100U     // ACQ_SHIFT's filter
#define CIC2_SHORTEST 3U      // samples a value it takes, a channel: to 2^20 - 1
#define CIC2_LONGEST 0xFFFFFU
#define HRES_MEAN 0x4D4EU     // in SCRATCH: high resolution stays the mean, for a bench's comparison
#define HRES_LEN 8000U  // values a channel of a high-resolution record and of an average, running and Single
#define AVG_STOP_READS 4000  // of ACQ_STATUS, 0.1 us or more each: an average under way at a stop ends within 0.2 ms
#define HYST 12               // stock's (cal_trig), counts
#define TRIM_ONE 1024U        // VRT_TRIM: samples as they come
#define HYST_NREJ 24          // with noise reject: about a division
#define AC_SHIFT 21U          // AC trigger coupling: a mean over 2^21 clocks, a corner of 125 MHz / 2 pi 2^21 = 9.5 Hz
#define LFR_SHIFT 9U          // LF reject: 2^9 clocks, 38.9 kHz (Keysight's 4000X: 10 Hz and 50 kHz)
#define RELAY_SETTLE_MS 100U  // after the attenuator lines moved, before the next capture (stock's RELAY_SETTLE_MS)
#define UART_LATE 7U          // clocks of 8 ns from a bit's middle to the trigger's sample (docs/gateware-registers.md)
#define I2C_LATE 18U          // and from an I2C line's edge
#define I2C_BYTE_NS 900000U   // nine bits at 10 kHz, the slowest bus
#define PERSIST_SETTLE_MS 200U  // after a change the front end still moves: persistence is cleared once more then
#define KEPT_DRAW_MS 20U      // after a Stop, until the last record is in the picture: a frame and a pass
#define DRAW_WAIT_MS 50U      // a record's pass waited for at most this long before the next capture starts
#define LIVE_MAX_MS 33.0f     // captures this long follow by themselves (live): to 2 ms/div; at 5 DIV is past 255
#define AUTO_MIN_MS 100U      // Auto triggers by itself after one screen's time, at least this
#define ATT_LIMIT_MS 1000U    // an attenuator change not done by then is given up (logged): its rest is 100 ms
#define SEG_PASS_MS 5U        // a segment's pass when several are drawn: 0.5 ms at most
#define READ_TRIES 3          // a readout that a completing record overtook is read again from it
#define CENTRE2 297           // the trigger at x 160 - h: column 148 - h, whose centre is 148.5 columns in
#define COLS 300U             // the screen's columns, and POINTS' a channel
#define CURVE_VALUES 4U       // of the sin(x)/x curve a column: the gateware's points then
#define CURVE_MS 50U          // the MCU's curve: a picture at most this often while running, as its frame
#define CURVE_POINTS (COLS + 2U + SINC_POINTS)  // a picture's: a point a column at most
#define POINTS_NONE 0x807FU   // a column without a span
#define MEAS_WORDS 27U        // a channel's set: MAX to FMIN
#define MEAS_FMAX 25U         // the maximum and minimum over the picture's captures: FMAX, FMIN
#define MEAS_CTR 64U          // CH1's counters (CH2's 8 on): SEQ, EDGES, CLOCKS
#define GATE_MIN_MS 100U      // the counters' gate: two screens' time within these (gate_ms)
#define GATE_MAX_MS 500U      // its clocks then stay below oscfmt's SCOPE_GATE_TIMEOUT
#ifndef GW_MS_CLOCKS
#define GW_MS_CLOCKS 125000U  // the gate's millisecond; the tests' quick model has a shorter one
#endif
#define WIDTH_N_MAX 40        // oscfmt's limit on a width's count
#define REF_CURVE 4U          // REF_SHOW: the slots are CH1's and CH2's bright rows, in their colours (docs/hds2202s-curve.md)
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
    uint32_t nsum;          // high resolution, an average: a count in a value is nsum / 2^shift
    unsigned tb;            // its timebase
    uint16_t mode;          // ACQ_MODE without the auto bit
    uint8_t uv, uw;         // values and words in a unit
    uint8_t shift;
    uint8_t lg;             // values a clock at DIV 1, 1 << lg: 1 interleaved, to 3 on the HDS2202S
    uint16_t filter;        // ACQ_SHIFT: the gateware's shift and its filter
    bool one, ilv, peak, hres, roll;
    uint8_t seg, slot;      // of N segments, 0 none; each in a slot of 128 << slot words
    bool avg;               // an average: as high resolution a value a word (wide), of one sample each
    bool full;              // all the memory at the rate that fills it, not a set length at the timebase's
};

// The view as TRACE_START0-POS_B and STEP_FINE hold it
struct look {
    uint32_t start, step;
    uint32_t curve;  // TRACE_INTERP bit 0: 0 lines, else the s/div the curve is drawn at, ns
    uint16_t gain[2], pos[2], ctrl, thin;  // thin: TRACE_INTERP bit 1
};

// What places the trace: persistence starts again when any of it changes
struct placed {
    uint32_t depth, tb, low_ns, up_ns, hold_ns;
    int32_t h_win, level, level2;
    uint32_t uv[2];  // V/div, which names its range too
    uint16_t nth;
    int16_t pos[2];
    uint8_t input[2], bwl[2];
    uint8_t ch2, source, edge, coupling, kind, when, peak, hres, trims, nrej, gen;  // hres: 1, or 2 + an average's log2 N
    uint8_t curve;    // drawn, not only set; bit 1 the thin pen
    uint8_t ser[2];   // no padding: compared whole
};
_Static_assert(sizeof(struct placed) == 64, "no padding");

static struct {
    bool off;                 // the gateware's map is not this file's: nothing is written
    bool ls;                  // the HDS2202S's image: another ADC, whose gain adc_ls.c sets (docs/hds2202s.md)
    bool away;                // another screen is shown
    uint32_t used_at;         // the ADC last had a use: the scope's screen, or a run
    bool down;                // off until the next init: the gateware lost its registers (gwfault.c)
    bool run;                 // the acquisition runs: captures follow one another (Single: one)
    bool pass;                // the trace pass numbered pass_seq drew the shown record with the view set
    uint16_t pass_seq;
    bool started, drawing;    // a capture is under way; its record waits for its trace pass
    bool over;                // the capture under way writes where a record would be shown: none is (begin)
    bool stop_pending;        // a Stop waits for the capture under way: its record ends the run (fh_stop_soon)
    bool refused, peak, hres, avg;
    uint8_t avg_log2;         // of how many captures
    bool can_trgout;          // the image has FEATURES' TRGOUT
    bool can_serial;          // and its SERIAL
    bool can_i2c;             // and its I2C
    uint8_t late;             // clocks of 8 ns the trigger of the capture under way comes after its event (late_now)
    bool can_cic2, mean;      // the image has FEATURES' CIC2; a host wants the mean all the same
    bool can_average;         // the image has FEATURES' AVERAGE
    bool can_segment;         // and its SEGMENTS
    uint8_t segs;             // the segments asked, 0 off
    struct {
        uint16_t base, first;  // of the one read while they run: its slot's first word, the oldest one in it
        uint32_t count;       // SEG_COUNT as it was picked
        uint8_t held, newest, shown;  // stopped: how many, the newest's slot, the one shown (1: the oldest)
        bool all, drawn;      // all of them drawn, with the view in `look`
        bool used;            // paused: the one picked has been read
    } seg;
    bool can_repeat;          // the image has FEATURES' REPEAT
    bool can_extremes;        // and its EXTREMES: FMAX, FMIN
    bool can_persist;         // and TRACE_PERSIST
    bool can_sinc, lines;     // and TRACE_INTERP; Interpolation Linear
    bool can_mcu, mcu;        // and REF_SHOW's REF_CURVE; the MCU draws the curve (struct cv)
    bool can_thin, thin;      // and its bit 1; Thin trace
    uint32_t set_curve;       // `look`'s curve as the pass on the screen, so MEAS, has it (set_note)
    bool live;                // the setup's captures follow by themselves, a frame's drawn as one picture
    bool joined;              // a record came since the view was last written: LIVE's picture has one of it
    bool kept;                // stopped, and the last frame's picture still shows, LIVE: no record comes any more
    struct look look;         // the stopped record's own view then: another one redraws
    uint32_t kept_at;
    bool persist, p_on;       // persistence as set, and as TRACE_PERSIST has it (off while rolling)
    bool p_again;             // cleared once more PERSIST_SETTLE_MS after p_at
    uint8_t trims;            // counts the trims' changes
    uint32_t p_at;
    struct placed placed;     // as persistence was last cleared
    uint16_t records;         // ACQ_RECORDS as last taken
    uint32_t depth;           // values a channel asked (scope_set_depth); 0, or all its format holds: the full memory
    uint16_t gate, gate_was;  // FREQ_GATE as written, and the least a gate published so far may have had
    uint32_t gate_at;         // when it was written
    bool gate_mixed;          // within the gate written before it
    uint32_t held_edges[2], held_clocks[2];  // the counters' last running count, kept with a stopped record
    uint32_t held_len[2], before_edges[2], before_clocks[2];  // that gate's clocks (0: unknown), and the count before it
    uint16_t held_seq[2];
    bool att_wait, att_moved;  // an attenuator change: no capture until the lines moved and settled
    bool att_hold;            // from boot until the stored settings are in: the lines stay as found
    bool armed_seen, trig_seen;  // the capture under way armed at the last poll (armed_at), and seen after its trigger
    bool waited;              // `waits` went past wait_ms, and no record since
    uint16_t clock;           // ADC_CLOCK as written
    uint16_t att;             // FE_ATT's lines as asked
    uint16_t ctrl, ctrl_put;  // TRACE_CTRL's channel and graticule bits; all of it as written
    uint16_t ref_idx;         // where REF_DATA writes next, as REF_IDX moves on (0xFFFF: not known)
    uint32_t draw_at, att_at, att_since, armed_at, trig_at, wait_ms, start_at;
    uint32_t waits;           // ms armed since the last record, over all its captures: a decoder's read restarts them
    struct layout cap;        // of the capture set up
    uint32_t pre, delay;      // its ACQ_PRE and ACQ_DELAY
    struct {                  // the record shown and read: the last complete one (roll: the ring as it fills)
        bool ok, real;
        struct layout l;
        int64_t trig256;      // the trigger's value index, 1/256
        uint32_t count;       // roll: words written, as last read
    } rec;
} fh;

// The curve drawn by the MCU in the reference slots, where the image has none of its own, or on trial (docs/hds2202s-curve.md)
static struct {
    bool forced;         // :DEBug:CURVe MCU: also where the FPGA has it
    bool want;           // the view is one of the curve: the slots are, or will be, its own
    bool used;           // they hold a curve the references' side hasn't been told of (fh_ref_slots)
    bool stale;          // the picture isn't of the newest record and view
    uint8_t refs;        // the slots that show a reference
    uint8_t have, show;  // the slots holding the curve; REF_SHOW as written for it, 0 off
    uint32_t at;         // of the last picture
    uint32_t pictures, again, stops, ticks, ticks_max;  // for :DEBug:CURVe?
} cv;

static uint32_t ticks(void) {
#ifdef __arm__
    return DWT->CYCCNT;  // main.c has it run
#else
    return 0;
#endif
}

// Every write of this backend: none under another map's gateware, whose registers mean something else
static void put(uint8_t reg, uint16_t v) {
    if (!fh.off) fpga_write(reg, v);
}

static void ctrl_put(uint16_t v) {
    put(R_TRACE_CTRL, v);
    fh.ctrl_put = v;
}

static uint32_t rd32(uint8_t reg) { return fpga_read(reg) | (uint32_t)fpga_read((uint8_t)(reg + 1)) << 16; }

static void wr32(uint8_t reg, uint32_t v) {
    put(reg, (uint16_t)v);
    put((uint8_t)(reg + 1), (uint16_t)(v >> 16));
}

static int64_t floor_div(int64_t a, int64_t b) { return a / b - (a % b != 0 && (a < 0) != (b < 0)); }

// ---- the capture's format ----

static uint32_t full_len(const struct layout *l) { return RING_WORDS * l->uv / l->uw; }

// The format's longest record: all the memory, running half, so the shown record stays while the next is taken. High
// resolution gives up length for samples a value, so for less noise: HRES_LEN always (owner, both 2026-12-19)
static bool wide(const struct layout *l) { return l->hres || l->avg; }  // a value a 16-bit word

static uint32_t spare_of(const struct layout *l) { return fh.ls && l->lg ? FAST_SPARE : 0U; }  // words

static uint32_t whole_len(const struct layout *l, bool running) {
    uint32_t spare = spare_of(l) * l->uv / l->uw;
    if (l->seg) return (128U << l->slot) * l->uv / l->uw - spare;
    return wide(l) ? HRES_LEN : full_len(l) / (running ? 2U : 1U) - spare;
}

// The HDS2102's gateware makes 8 samples a clock of the ADC's 4, so at 1 GSa/s half a record would be means: never asked
static uint32_t lg_most(void) { return sc.ls100 ? 2U : 3U; }

// The HDS2202S: at the fastest rate, to 1 GSa/s, at which the record holds the span, a set length too
SLOW static void layout_fast(struct layout *l, uint64_t v, bool running) {
    if (l->hres && !l->one) v = (v + 1U) / 2U;
    uint32_t asked = fh.depth < whole_len(l, false) ? fh.depth : 0U;
    for (l->lg = l->peak || l->hres || l->roll ? 0U : lg_most();; l->lg--) {
        uint32_t most = whole_len(l, running && asked <= full_len(l) / 2U);
        l->len = asked && asked < most ? asked : most;
        if (!l->lg || v << l->lg <= l->len) break;
    }
    l->div = l->lg ? 1U : (uint32_t)((v + l->len - 1U) / l->len);
    if ((l->peak || l->hres) && l->div < 2U + (l->hres && l->one)) l->div = 2U + (l->hres && l->one);
}

// Values the span takes at 125 MS/s
static uint64_t span_values(unsigned tb) { return SPAN_DIVS * timebase_ns(tb) / 8U; }

// The record by default: DIV is the smallest whose SPAN_DIVS divisions fit, 250 MS/s where one channel's do
static void layout_fill(struct layout *l) {
    bool running = sc.trig.sweep != SCOPE_SWEEP_SINGLE || l->roll;
    uint64_t v = span_values(l->tb);
    if (fh.ls) {
        layout_fast(l, v, running);
        return;
    }
    l->len = whole_len(l, running);
    if (l->hres && !l->one) v = (v + 1U) / 2U;
    bool sums = l->peak || l->hres;
    l->ilv = l->one && !sums && 2U * v <= l->len;
    l->div = (uint32_t)((v + l->len - 1U) / l->len);
    // A sum of two leaves TRACE_GAIN no room for a fine V/div (up to 2.5 rows a count): look_of
    if (sums && l->div < 2U + (l->hres && l->one)) l->div = 2U + (l->hres && l->one);
}

// Values a column at a timebase: 125 MHz x 2^lg / div x (s/div / 25), half that for two channels' sums; the gateware's
// step 0.025 at 5 ns/div is 1638, 0.02 % short, so positions far from the record take the exact one
static uint64_t num_at(const struct layout *l, unsigned t) { return (32ULL << l->lg) * timebase_ns(t); }
static void set_step(struct layout *l, unsigned t) {
    l->num = num_at(l, t);
    l->step = (uint32_t)((l->num * 256U + l->den / 2U) / l->den);
}

// CIC2 in place of the sum where it takes the window (docs/gateware-cic.md): N^2 a count before its shift. nsum and
// shift keep 22 bits of that, off by 5e-7 at most, so a value's scale stays within 32 bits (hres_count)
SLOW static void cic2(struct layout *l) {
    if (l->nsum < CIC2_SHORTEST || l->nsum > CIC2_LONGEST) return;
    uint64_t count = (uint64_t)l->nsum * l->nsum;
    unsigned s = 0;
    while (count > 256ULL << s) s++;
    l->filter = (uint16_t)(SHIFT_CIC2 | s);
    l->shift = (uint8_t)(s > 14U ? 14U : s);
    l->nsum = (uint32_t)(count >> (s - l->shift));
}

// The units, the length and the rate
static void layout_size(struct layout *l) {
    l->uv = wide(l) ? 1 : l->one || l->peak ? 2 : 1;
    l->uw = (l->peak || wide(l)) && !l->one ? 2 : 1;
    l->len = fh.depth;
    l->lg = 0;
    l->full = fh.ls || !fh.depth || fh.depth >= whole_len(l, false);
    if (l->full) layout_fill(l);
    if (l->ilv) l->lg = 1;
}

// Peak and high resolution only with a divider: at DIV 1 every sample is kept (peak's pairs would only halve the
// resolution, a sum of one sample adds none), so never interleaved; from 10 us/div, where the timebase's own divides
static void layout_of(unsigned t, struct layout *l) {
    struct timebase_acq a;
    l->one = !scope_two();
    timebase_acq_roll(t, l->one, scope_priv_rolls(t), &a);
    l->tb = t;
    l->ilv = a.mul == 2 && !fh.ls;
    l->div = a.div;
    l->roll = a.roll;
    l->peak = fh.peak && a.div >= 2 && !fh.ls;
    l->hres = fh.hres && a.div >= 2;
    l->avg = fh.avg && !a.roll;
    l->seg = a.roll ? 0 : fh.segs;
    // The longest slot that fits N + 1 of them and the table, 8 words each (docs/gateware-registers.md "Segments")
    for (l->slot = 6; l->seg && (l->seg + 1U) * ((128U << l->slot) + 8U) > RING_WORDS; l->slot--) {}
    layout_size(l);
    if (fh.ls && fh.peak && l->lg < lg_most()) {  // peak where not every sample of the ADC is kept
        l->peak = true;
        layout_size(l);
    }
    l->mode = (uint16_t)((l->ilv ? MODE_ILV : l->one ? MODE_ONE : 0U) | (l->peak ? MODE_PEAK : 0U) |
                         (l->hres ? MODE_HRES : 0U) | (l->roll ? MODE_ROLL : 0U) | (l->avg ? MODE_AVG : 0U) | (l->seg ? MODE_SEG : 0U));
    // A sum of up to 256 x 128 fits 16 bits: shifted so it counts 128-256 a sample (docs/gateware-registers.md)
    l->nsum = l->avg ? 256U : l->hres ? l->div * (l->one ? 1U : 2U) : 1U;  // an average: as of 256 samples
    for (l->shift = 0; l->nsum > 256U << l->shift; l->shift++) {}
    l->filter = l->shift;
    if (l->hres && fh.can_cic2 && !fh.mean) cic2(l);
    l->den = 25U * l->div * (l->hres && !l->one ? 2U : 1U);
    set_step(l, t);
}

static uint32_t words_of(const struct layout *l) { return l->len * l->uw / l->uv; }
static bool in_half(const struct layout *l) { return words_of(l) + spare_of(l) <= RING_WORDS / 2U; }

// Clocks a value covers (not interleaved): two channels' sums take 2 x DIV for one value each
static uint32_t clocks_per_value(const struct layout *l) { return l->hres && !l->one ? 2U * l->div : l->div; }

// The time VALUES of the format take (a trigger delay's words counted as values), in ms
static float values_ms(const struct layout *l, float values) {
    float col_ms = (float)timebase_ns(l->tb) / 25e6f, cols = values * 256.0f * (float)l->den / (float)l->num;
    return cols * col_ms;
}

// A high-resolution sum, or an average, in counts, rounded
static int8_t hres_count(uint16_t w, const struct layout *l) {
    int32_t n = (int32_t)(int16_t)w * (int32_t)(1U << l->shift), h = (int32_t)(l->nsum / 2U);
    int32_t q = (n >= 0 ? n + h : n - h) / (int32_t)l->nsum;
    return (int8_t)(q > 127 ? 127 : q < -128 ? -128 : q);
}

// What a measurement word counts a sample as: 256 for 8 bits, else the sum's own scale
static float meas_unit(const struct layout *l) {
    return wide(l) ? (float)l->nsum / (float)(1U << l->shift) : 256.0f;
}

// The UART and I2C receivers say so some clocks after the sample that is the event's: a bit's middle, a line's edge
static int64_t late256(const struct layout *l) {
    return ((int64_t)fh.late * 256 << l->lg) / clocks_per_value(l);
}

// The trigger's value: the screen's centre on the record's at h 0, as far as the record reaches. Before the record
// (h past half a record) PRE is 0 and DELAY the words from the trigger's to the record's first, rounded up.
static void place_trigger(const struct layout *l, int32_t h, uint32_t *pre, uint32_t *delay) {
    int64_t t = l->len / 2 - floor_div((int64_t)h * (int64_t)l->num, 256 * (int64_t)l->den);
    uint32_t even = l->uw == 2 || l->avg ? ~1U : ~0U;  // a min and a max word: pairs; an average's words come in twos
    if (t < 0) {
        int64_t d = (-t * l->uw + l->uv - 1) / l->uv;
        d += d & (l->uw == 2 || l->avg);
        *pre = 0;
        *delay = (uint32_t)(d > DELAY_MAX ? DELAY_MAX : d) & even;
        return;
    }
    *pre = ((uint32_t)(t > l->len - 1 ? l->len - 1 : t) * l->uw / l->uv) & even;
    *delay = 0;
}

// From the trigger word's start: SUB clocks, lane B's 4 ns, less FRAC of a trigger sample (8 ns, interleaved 4). The
// trigger's word is number PRE - DELAY of the record. The HDS2202S gives FRAC signed and in 1/256 ns, from that word on.
SLOW static int64_t ls_trig(const struct layout *l, uint32_t sub, uint16_t frac) {
    return ((int64_t)sub * 2048 + (int16_t)frac) / (int64_t)((8U >> l->lg) * clocks_per_value(l));
}
static int64_t trig_of(const struct layout *l, uint32_t pre, uint32_t delay, uint32_t sub, uint16_t frac) {
    int64_t base = ((int64_t)pre - delay) * l->uv / l->uw * 256 - late256(l), f = frac & 0xFFU;
    if (fh.ls) return base + ls_trig(l, sub, frac);
    if (l->ilv) return base + (int64_t)sub * 512 + ((frac & 0x100U) ? 256 : 0) - f;  // two values a clock
    return base + ((int64_t)sub * 256 - f) / clocks_per_value(l);
}

// ---- the front end: scope.c's values in stock's units, which ours takes as they are ----

static void fe_lines(void) {
    uint16_t bwl = (uint16_t)(sc.ch1.bwl | sc.ch2.bwl << 1);
    if (fh.ls) bwl ^= 3U;  // its lines are high without the limit
    put(R_FE_LINES, (uint16_t)(scope_fe_gain(true) | scope_fe_input() << 8 | bwl << 12));
}

static void break_off(void);

// The HDS2202S's samples come from an ADC that is up and has the gains set: until then no capture
SLOW static bool ls_ready(void) { return adc_ls_state() == ADC_LS_ON && !adc_ls_busy(); }
static bool adc_ready(void) { return !fh.ls || ls_ready(); }

// The HDS2202S's trims are the ADC's own gain, a few words each
SLOW static void ls_gains(void) {
    adc_ls_gain(1, scope_fe_trim(sc.ch1.range));
    adc_ls_gain(2, scope_fe_trim_b());
    if (!adc_ready()) break_off();
    put(R_VRT_TRIM_A, TRIM_ONE);
    put(R_VRT_TRIM_B, TRIM_ONE);
}

// Half A is CH1; half B CH2, or CH1 again with one channel on (stock's B2-B7, 37/38 as one register each)
static void fe_vertical(void) {
    int32_t off, m;
    scope_fe_interleave(&off, &m);
    int16_t pos_b = scope_two() || fh.ls ? sc.ch2.pos : sc.ch1.pos;
    if (fh.ls) {
        ls_gains();
    } else {
        put(R_VRT_TRIM_A, scope_fe_trim(sc.ch1.range));
        put(R_VRT_TRIM_B, scope_fe_trim_b());
    }
    put(R_VRT_OFFSET, (uint16_t)((uint8_t)off << 8));
    put(R_VRT_CLIP, (uint16_t)(m << 8 | m));
    put(R_VRT_POS, (uint16_t)((uint8_t)pos_b << 8 | (uint8_t)sc.ch1.pos));
}

static void fe_pos(int ch) { put((uint8_t)(R_FE_POS1 + ch - 1), scope_fe_pos_dac(ch)); }

static void start(void);
static void take_done(bool single_ends);
static uint32_t fh_fresh_ms(void);
static uint16_t ctrl_now(void);
static void gain_now(void);
static bool set_note(void);
static uint8_t late_now(void);
static void view_write(void);

// Live only while running: stopped, each frame draws the last record alone
static bool live(void) { return fh.live && fh.run; }
static bool averaging(void) { return fh.cap.avg && fh.run; }  // each frame draws the average as it stands

// CMD_START. A capture past half the ring, or any after such a record, drops the shown one (acquire.v, and this file);
// with no record (dropped, or out of roll) any capture counts so: a Stop waits for it, as there is nothing to keep
static void begin(void) {
    if (sc.paused) {  // held while it runs (fh_reads_on): what a host reads goes with this restart
        sc.paused = false;
        sc.info.setup_ms = board_millis();
    }
    uint8_t late = late_now();
    bool moved = late != fh.late && (live() || averaging());
    fh.late = late;  // from here on: a record taken before keeps its own
    if (moved) view_write();
    else if (live() || fh.cap.roll) gain_now();  // drawn as they come in; others by take_record
    if (fh.live || fh.cap.avg) fh.records = fpga_read(R_ACQ_RECORDS);  // what came before is another setup's, or taken
    if (fh.cap.seg) fh.rec.ok = false;  // the memory is theirs from now on
    if (fh.cap.avg) {  // averages are written over the shown record: its picture is held until the first is in
        fh.rec.ok = false;
        set_note();
        ctrl_put(ctrl_now());
    }
    put(R_ACQ_CMD, CMD_START);
    fh.armed_seen = fh.trig_seen = false;
    fh.start_at = board_millis();
    fh.over = !fh.cap.roll && (!fh.rec.ok || !in_half(&fh.cap) || !in_half(&fh.rec.l));
    if (fh.over) fh.rec.ok = false;
}

// The record before isn't one of the gain now set: a read or a Stop waits for the next. Rolling, the ring stays it
SLOW static void ls_drop(void) {
    if (!fh.run || fh.cap.roll) return;
    fh.rec.ok = false;
    fh.drawing = false;
}

// The capture under way stops; one it completed is shown, but a Single waits for one with the front end as it is now
static void break_off(void) {
    if (fh.started) put(R_ACQ_CMD, CMD_STOP);
    take_done(false);
    fh.started = false;
    fh.joined = false;
    if (fh.ls) ls_drop();
}

// A run whose capture waits for the ADC or the attenuator, with no record meanwhile: it starts by itself
SLOW static bool ls_held_up(void) {
    enum adc_ls_state s = adc_ls_state();
    return fh.run && !fh.started && !fh.rec.ok && !fh.refused && !fh.cap.roll && !fh.cap.seg &&
           (fh.att_wait || s == ADC_LS_ON || s == ADC_LS_STARTING);
}
static bool held_up(void) { return fh.ls && ls_held_up(); }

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
    break_off();
}

// ---- trigger ----

static bool segs_run(void) { return fh.cap.seg && fh.run; }  // read raw: the shown one may change at any moment

// Paused with one segment picked (fh_reads_on): it stays the record read while the others go on
static bool seg_held(void) { return segs_run() && sc.paused && sc.paused_on; }

// With the MCU's curve on, the FPGA's rows are lines: only what lies dim below the last capture's stays, and only an image
// with REF_CURVE can show that alone
static bool dims(void) { return fh.can_mcu && (live() || fh.kept || fh.p_on); }

static uint16_t ctrl_now(void) {
    bool hold = fh.run && fh.started && !fh.cap.roll && !(fh.cap.avg && fh.rec.ok);
    unsigned shown = cv.show && !dims() ? fh.ctrl & ~(CTRL_CH1 | CTRL_CH2) : fh.ctrl;
    return (uint16_t)(shown | (live() || (!fh.run && fh.seg.all) ? CTRL_LIVE : hold ? CTRL_HOLD : 0U));
}

// ---- persistence (TRACE_PERSIST): cleared after TRACE_CTRL is written, so it waits for a picture of the new view ----

// The UART trigger's settings, in the fields of the kinds that have times
SLOW static void placed_serial(struct placed *p) {
    const struct scope_serial *s = &sc.trig.ser;
    p->low_ns = scope_priv_bit_time();
    p->up_ns = s->burst ? s->idle_us : 0U;
    p->nth = (uint16_t)s->burst;
    p->when = (uint8_t)(sc.trig.line.bits | sc.trig.line.parity << 4 | sc.trig.line.inverted << 6);
    p->ser[0] = (uint8_t)(s->event | s->qual << 4);
    p->ser[1] = s->value;
}

// The I2C trigger, both lines there: with a channel off, the falling edge of the other one triggers meanwhile
static bool i2c_on(void) { return sc.trig.kind == SCOPE_TK_I2C && scope_two(); }

struct i2c_words {
    uint32_t t1, t2;
    uint16_t serial, count, cond;
};

// A second byte asked for is the one compared, the first then the byte before it
SLOW static void i2c_words(struct i2c_words *w) {
    const struct scope_i2c *s = &sc.trig.i2c;
    bool data = s->event == SCOPE_IE_DATA, two = data && s->mask2;
    uint8_t mask = !data ? 0U : two ? s->mask2 : s->mask, amask = 0;
    if (s->event >= SCOPE_IE_ADDRESS) amask = (uint8_t)(s->addr_mask << 1 | (s->dir != SCOPE_ID_ANY ? 1 : 0));
    unsigned ack = s->event == SCOPE_IE_NACK ? (unsigned)SCOPE_IA_NACK : s->event >= SCOPE_IE_ADDRESS ? s->ack : 0U;
    w->serial = (uint16_t)(((two ? s->value2 : s->value) & mask) | (s->event + 1U) << 8 | 3U << 11 |
                           (ack == SCOPE_IA_ACK ? 0x2000U : 0U) | (ack == SCOPE_IA_NACK ? 0x4000U : 0U) | 0x8000U);
    w->t1 = two ? (uint32_t)(s->value & s->mask) | (uint32_t)s->mask << 8 : 0U;
    w->t2 = ((uint32_t)(s->addr << 1 | (s->dir == SCOPE_ID_READ)) & amask) | (uint32_t)amask << 8 | (uint32_t)mask << 16;
    w->count = (uint16_t)(data && s->nth ? s->nth + two : 0);
    w->cond = mask ? s->qual : 0U;  // any byte: equal under no bit
}

SLOW static void placed_i2c(struct placed *p) {
    struct i2c_words w;
    i2c_words(&w);
    p->low_ns = w.t1;
    p->up_ns = w.t2;
    p->nth = w.count;
    p->when = (uint8_t)(w.cond | sc.trig.sda << 2);
    p->ser[0] = (uint8_t)(w.serial >> 8);
    p->ser[1] = (uint8_t)w.serial;
    p->level = sc.ch1.trig_uv;
    p->level2 = sc.ch2.trig_uv;
}

static void placed_now(struct placed *p) {
    const struct chan *t = scope_chan(sc.trig.source);
    bool ac = scope_trig_ac();
    *p = (struct placed){.depth = fh.depth, .tb = sc.tb, .h_win = sc.h_win, .low_ns = sc.trig.low_ns,
                         .up_ns = sc.trig.up_ns, .hold_ns = sc.trig.hold_ns, .nth = sc.trig.nth,
                         .level = ac ? t->trig_ac_uv : t->trig_uv,
                         .level2 = ac ? t->trig2_ac_uv : t->trig2_uv, .ch2 = sc.ch2.on,
                         .source = sc.trig.source, .edge = sc.trig.edge, .coupling = ac ? sc.trig.coupling : 0U,
                         .kind = sc.trig.kind, .nrej = sc.trig.nrej, .gen = sc.trig.gen,
                         .when = sc.trig.when, .peak = fh.peak,
                         .hres = fh.avg ? (uint8_t)(2U + fh.avg_log2) : fh.hres, .trims = fh.trims,
                         .curve = (uint8_t)((fh.look.curve != 0) | fh.look.thin << 1)};
    if (sc.trig.kind == SCOPE_TK_SERIAL) placed_serial(p);
    else if (i2c_on()) placed_i2c(p);
    for (unsigned k = 0; k < (sc.ch2.on ? 2U : 1U); k++) {
        const struct chan *c = k ? &sc.ch2 : &sc.ch1;
        p->pos[k] = c->pos;
        p->uv[k] = c->uv;
        p->input[k] = c->input;
        p->bwl[k] = c->bwl;
    }
}

SLOW static void persist_look(void) {
    bool on = fh.persist && !fh.cap.roll;
    struct placed p;
    placed_now(&p);
    if (on == fh.p_on && (!on || !memcmp(&p, &fh.placed, sizeof p))) return;
    put(R_TRACE_PERSIST, on ? 3U : 0U);
    fh.p_on = on;
    fh.placed = p;
    fh.p_again = on;
    fh.p_at = board_millis();
}

static void persist_check(void) {
    if (fh.can_persist && (fh.persist || fh.p_on)) persist_look();
}

// The frame's picture starts again, so none mixes two setups; nor does persistence
static void picture_again(void) {
    set_note();
    if (live() || fh.p_on) ctrl_put(ctrl_now());
    fh.joined = false;
    persist_check();
}

// Stopped first, so a record completed meanwhile is taken, not written over; start() then follows its pass
static void restart(void) {
    if (!fh.started) return;
    put(R_ACQ_CMD, CMD_STOP);
    take_done(false);
    if (!fh.started) return;
    picture_again();
    begin();
}

// A channel's DC level in counts for the frequency counters, which compare raw samples (no AC mean): with AC
// coupling too, its DC level (owner, 2026-12-18: the counters follow the trigger level)
static uint8_t counter_level(struct chan *c) {
    int16_t up, lo;
    cal_trig(c->trig_uv, scope_priv_range_mv(c->range), c->pos, false, &up, &lo);
    return (uint8_t)(int8_t)up;
}

// The counters' levels: lane A CH1's, lane B CH2's or, with one channel, CH1's again (on the HDS2202S it stays CH2's)
static void write_counter_levels(void) {
    put(R_FREQ_LEVEL, (uint16_t)(counter_level(&sc.ch1) | counter_level(scope_two() || fh.ls ? &sc.ch2 : &sc.ch1) << 8));
}

// TRG_HYST, also the frequency counters' (docs/gateware-registers.md): noise reject's wider band as far as the samples
// reach past the levels (DC: CLIP x TRIM / 1024) and for a runt half its band; past those nothing would trigger. At
// least HYST, what the level has without it.
SLOW static uint16_t trig_hyst(int level, int level2) {
    if (!sc.trig.nrej) return HYST;
    int32_t off, reach;
    scope_fe_interleave(&off, &reach);
    uint16_t a = fh.ls ? TRIM_ONE : scope_fe_trim(sc.ch1.range), b = fh.ls ? TRIM_ONE : scope_fe_trim_b();
    reach = scope_trig_ac() ? 127 : reach * (a < b ? a : b) / 1024;
    int lo = level, hi = level, room = HYST_NREJ;  // a rise is armed below lo, a fall above hi
    if (scope_trig_two_levels() || i2c_on()) {
        if (level2 < lo) lo = level2;
        else hi = level2;
    }
    bool one_way = sc.trig.kind == SCOPE_TK_EDGE || sc.trig.kind == SCOPE_TK_NTH;
    if (!(one_way && sc.trig.edge == SCOPE_EDGE_FALL) && reach + lo < room) room = reach + lo;
    if (!(one_way && sc.trig.edge == SCOPE_EDGE_RISE) && reach - hi < room) room = reach - hi;
    if (sc.trig.kind == SCOPE_TK_RUNT && (hi - lo) / 2 < room) room = (hi - lo) / 2;
    return (uint16_t)(room < HYST ? HYST : room);
}

// Stock's level in counts (cal_trig): the level the edge crosses; the second level (runt, window, slope) the same way;
// the hysteresis; and the counters' levels
static void write_level(void) {
    if (sc.trig.gen) {
        put(R_TRG_GEN_DELAY, TRG_GEN_DELAY);
        put(R_TRG_LEVEL, 0);
        put(R_TRG_HYST, HYST);
        write_counter_levels();
        return;
    }
    bool i2c = i2c_on();  // SDA's level, and SCL's as the second
    struct chan *c = scope_chan(i2c ? sc.trig.sda : sc.trig.source);
    int16_t up, lo;
    cal_trig(*scope_level_of(c), scope_priv_range_mv(c->range), scope_level_pos(c), false, &up, &lo);
    int level = up;  // either way round: the band is TRG_HYST's
    put(R_TRG_LEVEL, (uint16_t)level);
    int32_t *second = scope_level2_of(c);
    if (i2c) c = scope_chan(3 - sc.trig.sda), second = &c->trig_uv;
    cal_trig(*second, scope_priv_range_mv(c->range), scope_level_pos(c), false, &up, &lo);
    put(R_TRG_LEVEL2, (uint16_t)up);
    put(R_TRG_HYST, trig_hyst(level, up));
    write_counter_levels();
}

// Times in the trigger's samples (8 ns, interleaved 4): T1 and T2 compare whole samples, so a strict limit of an
// exact number of samples is neither shorter nor longer (OpenOSC's rule). Recomputed at each capture's setup.
static uint32_t samples_up(uint32_t ns, uint32_t step) { return (ns + step - 1U) / step; }  // w < this: w < ns
static uint32_t samples_past(uint32_t ns, uint32_t step) { return ns / step + 1U; }       // w >= this: w > ns

// The UART trigger with a bit time to give it: without one the start bit's edge triggers (write_trigger), so captures
// still come and the decoder can find the baud rate
SLOW static bool serial_on(void) { return sc.trig.kind == SCOPE_TK_SERIAL && scope_priv_bit_time() != 0; }

SLOW static void write_serial(void) {
    const struct scope_serial *s = &sc.trig.ser;
    const struct scope_serial_line *l = &sc.trig.line;
    unsigned setup = (s->event == SCOPE_SE_DATA ? s->value : 0U) | (s->event + 1U) << 8 | (l->bits - 5U) << 11 |
                     (l->parity ? 0x2000U : 0U) | (l->parity == 1U ? 0x4000U : 0U);
    put(R_TRG_SERIAL, (uint16_t)setup);
}

static uint8_t late_now(void) { return i2c_on() ? I2C_LATE : sc.trig.kind == SCOPE_TK_SERIAL && serial_on() ? UART_LATE : 0U; }

// Inside and Outside take the limits in either order, as OpenOSC sorts them (trigger_qualifier.cpp)
SLOW static void write_kind(void) {
    uint32_t step = fh.cap.ilv ? 4U : 8U, lo = sc.trig.low_ns, up = sc.trig.up_ns, t1 = 0, t2 = 0;
    uint32_t a = lo < up ? lo : up, b = lo < up ? up : lo;
    uint16_t count = sc.trig.nth, cond = 1;  // TRG_COND: 0 w < T1, 1 w >= T1, 2 T1 <= w < T2, 3 w < T1 or w >= T2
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
    } else if (serial_on()) {  // its times are in clocks of 8 ns whatever the mode
        const struct scope_serial *s = &sc.trig.ser;
        cond = s->event == SCOPE_SE_DATA ? s->qual : 0U;
        t1 = s->burst ? s->idle_us * 125U : 0U;
        t2 = scope_priv_bit_time();
        count = (uint16_t)s->burst;
    } else if (i2c_on()) {
        struct i2c_words w;
        i2c_words(&w);
        t1 = w.t1, t2 = w.t2;
        cond = w.cond, count = w.count;
        put(R_TRG_SERIAL, w.serial);
    }
    put(R_TRG_COND, cond);
    wr32(R_TRG_T1, t1);
    wr32(R_TRG_T2, t2);
    wr32(R_TRG_HOLD, samples_up(sc.trig.hold_ns, step));
    put(R_TRG_COUNT, count);
}

// The longest a real trigger of the kind set needs from the arming, in ns: its limit, idle time or level time, and
// the holdoff (review of 3b7d0776: Auto's own trigger came first)
SLOW static uint64_t trig_need_ns(void) {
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
    } else if (serial_on()) {  // the silence before a burst, and a frame of 12 bits (a bit is 1/256 of 8 ns)
        uint64_t idle = sc.trig.ser.burst ? (uint64_t)sc.trig.ser.idle_us * 1000U : 0U;
        return idle + (uint64_t)scope_priv_bit_time() * 3U / 8U + sc.trig.hold_ns;
    }
    if (i2c_on()) return (uint64_t)(sc.trig.i2c.nth + 2U) * I2C_BYTE_NS + sc.trig.hold_ns;  // the address, and the bytes up to it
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
    unsigned mean = sc.trig.gen || !scope_trig_ac() ? 0U : sc.trig.coupling == SCOPE_TC_LFREJ ? LFR_SHIFT : AC_SHIFT;
    unsigned from = sc.trig.gen ? TRG_GEN : b ? 4U : 0U;
    bool serial = serial_on();
    unsigned kind = sc.trig.kind, way = sc.trig.edge;
    if (kind == SCOPE_TK_SERIAL) {  // the line's idle level, or as an edge the start bit's direction
        way = serial == sc.trig.line.inverted ? 1U : 0U;
        kind = serial ? kind : SCOPE_TK_EDGE;
    } else if (kind == SCOPE_TK_I2C) {
        way = scope_two() ? 0U : 1U;
        from = scope_two() ? (sc.trig.sda == 2 ? 4U : 0U) : from;
        kind = scope_two() ? SCOPE_TK_SERIAL : SCOPE_TK_EDGE;
    }
    put(R_TRG_MODE, (uint16_t)(way | from | (kind & 7U) << 4 | mean << 8));
    write_level();
    if (serial) write_serial();
    put(R_ACQ_MODE, (uint16_t)(fh.cap.mode | (sc.trig.sweep == SCOPE_SWEEP_AUTO ? MODE_AUTO : 0U) |
                               (fh.live && !fh.cap.seg ? MODE_REPEAT : 0U)));
    unsigned once = sc.trig.sweep == SCOPE_SWEEP_SINGLE ? AVG_ONCE : 0U;
    if (fh.can_average) put(R_AVG_SHIFT, (uint16_t)(fh.avg_log2 | once));
}

// The least length of the gate published last: once the one set has passed, none of before is left
static bool gate_passed(void) { return board_millis() - fh.gate_at > fh.gate; }
static uint16_t gate_least(void) { return gate_passed() || fh.gate < fh.gate_was ? fh.gate : fh.gate_was; }

// The clocks of the gate that counted this many: a longer count than the least has the one set, unless another was set
// just before it, whose gate may have ended between the two. 0: not known, and the count isn't judged
static uint32_t gate_clocks(uint32_t counted) {
    uint32_t least = gate_least() * GW_MS_CLOCKS;
    if (counted <= least) return least;
    return fh.gate_mixed && !gate_passed() ? 0 : fh.gate * GW_MS_CLOCKS;
}

// The counters' gate: two screens' time, so a period the screen shows is counted, within 100-500 ms
static void write_gate(void) {
    uint64_t ms = timebase_ns(sc.tb) * 24U / 1000000U;
    uint16_t g = (uint16_t)(ms < GATE_MIN_MS ? GATE_MIN_MS : ms > GATE_MAX_MS ? GATE_MAX_MS : ms);
    if (g == fh.gate) return;
    put(R_FREQ_GATE, g);
    fh.gate_was = gate_least();
    fh.gate_mixed = !gate_passed();
    fh.gate = g;
    fh.gate_at = board_millis();
}

static void fh_trigger(void) {
    write_trigger();
    restart();
}

static void fh_levels(int ch) {
    if (ch != sc.trig.source && !i2c_on()) {  // the other channel's level and position still set its counter's
        write_counter_levels();
        return;
    }
    write_level();
    restart();
}

// ---- the trace view ----

struct view {
    struct layout l;            // the record's, its num and step at tb
    unsigned tb;                // the timebase shown: a record is drawn at the one set, where it can be
    int32_t h;                  // and its position: a stopped one as it was taken keeps its own
    int64_t start256, trig256;  // record values at column 0's left edge, and the trigger's, 1/256
};

// The trigger word's first value, 1/256: where the capture set up has its trigger, but for the place in that word
static int64_t planned_trig(void) { return ((int64_t)fh.pre - fh.delay) * fh.cap.uv / fh.cap.uw * 256 - late256(&fh.cap); }

#define H_MAX (1L << 29)  // columns: positions are shown in hundredths of a division, 4 a column, in 32 bits

// Whether a record can be drawn at timebase t: a column 1/256 trace point (START's step) to just under 256 (TRACE_STEP's
// 8 whole bits); a roll's ring at most once on the screen; the trigger's column within H_MAX
static bool draws(const struct layout *l, int64_t trig256, unsigned t) {
    uint64_t num = num_at(l, t), point = num * 256U / l->den / (l->peak ? 2U : 1U);
    if (point < 256U || point > 0xFFFFFFU || (l->roll && 300U * num > (uint64_t)full_len(l) * 256U * l->den)) return false;
    return (trig256 < 0 ? -trig256 : trig256) / (int64_t)num < (int64_t)(H_MAX / l->den);
}

static bool stopped(void) { return !sc.running && sc.cap.valid; }

static void show_at_set(struct view *v, int64_t trig256) {
    if (v->tb == sc.tb) return;
    if (!draws(&v->l, trig256, sc.tb)) {  // as it was taken
        if (stopped()) v->h = sc.cap.h;
        return;
    }
    v->tb = sc.tb;
    set_step(&v->l, sc.tb);
}

static void centre(struct view *v) {
    v->start256 = v->trig256 - floor_div((CENTRE2 - 2 * (int64_t)v->h) * (int64_t)v->l.num, 2 * (int64_t)v->l.den);
}

// How far a stopped roll record's h = 0 lies before its newest value, 1/256 value: the screen's centre at the Stop, at
// the position then (cap.h). l: the record's own
static int64_t roll_back(const struct layout *l) {
    return -floor_div(-(303 + 2 * (int64_t)sc.cap.h) * (int64_t)l->num, 2 * (int64_t)l->den);
}

// Rolling, where the newest value ends in the ring, 1/256 value
static int64_t newest256(void) {
    uint32_t w = fh.rec.count % RING_WORDS;
    if (fh.rec.l.uw == 2) w &= ~1U;
    return (int64_t)w * fh.rec.l.uv / fh.rec.l.uw * 256;
}

// The record shown, at the timebase set: the trigger at x 160 - h; rolling, the newest value at the right edge
// (positions run across the ring's end once roll's ring has been written through). No record yet: the capture's plan.
static void view_of(struct view *v) {
    v->l = fh.rec.ok ? fh.rec.l : fh.cap;
    v->tb = v->l.tb;
    v->h = sc.h_win;
    if (!v->l.num) {  // no format: another map, or none planned yet
        v->trig256 = v->start256 = 0;
        return;
    }
    if (v->l.roll) {
        int64_t newest = newest256();
        v->trig256 = newest;
        if (stopped()) {
            v->trig256 -= roll_back(&v->l);
            show_at_set(v, newest);
            centre(v);
            v->trig256 = newest;
            return;
        }
        v->start256 = v->trig256 - floor_div(300 * (int64_t)v->l.num, v->l.den);
        return;
    }
    v->trig256 = fh.rec.ok ? fh.rec.trig256 : planned_trig();
    show_at_set(v, v->trig256);
    centre(v);
}

// The records to come, each drawn from its own trigger: START counts from the trigger word's start (LIVE)
static void view_plan(struct view *v) {
    *v = (struct view){.l = fh.cap, .tb = fh.cap.tb, .h = sc.h_win, .trig256 = planned_trig()};
    if (v->l.num) centre(v);
}

// The gateware, or the MCU, draws the curve at a point a column or less. Not on a decimated record: what the divider let through
// above half its rate would ring around every edge
static bool curved(const struct view *v) {
    const struct layout *l = &v->l;
    return (fh.can_sinc || fh.mcu) && !fh.lines && l->num && l->div == 1 && !l->peak && !l->roll && l->step <= ONE_POINT;
}

// A stopped record drawn at the V/div and position now: (sample - its position) x gain + pos, as stock's 6C-71
static void look_of(struct look *o) {
    struct view v;
    if (live() || averaging()) view_plan(&v);
    else view_of(&v);
    if (!fh.run && fh.seg.all) v.start256 -= fh.rec.trig256 - planned_trig();  // each gets its own place added
    int vpp = v.l.peak ? 2 : 1;  // values a trace point: a peak point spans its max and min
    int64_t s = floor_div(v.start256, vpp);
    s = s > 0xFFFFFFF ? 0xFFFFFFF : s < -0x10000000 ? -0x10000000 : s;
    uint32_t st = v.l.step / (uint32_t)vpp;
    st = st < 1 ? 1 : st > 0xFFFFFF ? 0xFFFFFF : st;
    memset(o, 0, sizeof *o);  // compared whole
    o->start = (uint32_t)(int32_t)s;
    o->step = st;
    o->curve = curved(&v) && !fh.mcu ? (uint32_t)timebase_ns(v.tb) : 0;
    o->thin = fh.can_thin && fh.thin;
    for (int k = 0; k < 2; k++) {
        const struct chan *c = k ? &sc.ch2 : &sc.ch1;
        uint32_t was = scope_priv_range_mv(scope_priv_rec_range(c)) * 1000U;  // running, its range: 1 but for a fine V/div
        uint32_t g = ((was << 8) + c->uv / 2U) / c->uv;
        if (wide(&v.l)) g = (uint32_t)(((uint64_t)g << (8U + v.l.shift)) / v.l.nsum);  // a value is nsum >> shift a count
        if (g > 0xFFFF) g = 0xFFFF;
        // The record's zero where the gain written draws it (nsum is 1 but for wide values), to the nearest row
        int64_t one = wide(&v.l) ? 0x10000LL << v.l.shift : 256, at = (int64_t)scope_priv_rec_pos(c) * g * v.l.nsum;
        o->gain[k] = (uint16_t)g;
        o->pos[k] = (uint16_t)(c->pos - floor_div(2 * at + one, 2 * one));
    }
    o->ctrl = (uint16_t)(CTRL_CH1 | (sc.ch2.on ? CTRL_CH2 : 0U) | CTRL_GRID);
}

// After a Stop the last frame's picture stays until the record would be drawn another way: then it alone
static void segs_draw(void);
static void view_write(void) {
    struct look o;
    look_of(&o);
    if ((fh.kept || (fh.seg.all && fh.seg.drawn)) && !memcmp(&o, &fh.look, sizeof o)) return;
    set_note();
    cv.stale = true;
    fh.kept = fh.joined = fh.pass = false;
    put(R_TRACE_START0, (uint16_t)o.start);
    put(R_TRACE_START1, (uint16_t)(o.start >> 16));
    put(R_TRACE_STEP, (uint16_t)(o.step >> 8));
    put(R_TRACE_STEP_FINE, (uint16_t)(o.step & 0xFFU));
    for (unsigned k = 0; k < 2; k++) {
        put((uint8_t)(R_TRACE_GAIN_A + k), o.gain[k]);
        put((uint8_t)(R_TRACE_POS_A + k), o.pos[k]);
    }
    if (fh.can_sinc || fh.can_thin) put(R_TRACE_INTERP, (uint16_t)((o.curve != 0) | o.thin << 1));
    fh.ctrl = o.ctrl;
    fh.look = o;
    if (!fh.run && fh.seg.all) segs_draw();
    else ctrl_put(ctrl_now());
    persist_check();
}

// Running, a V/div or position changed: the view only where that moves its gains or rows (a fine V/div)
SLOW static void gain_now(void) {
    struct look o;
    look_of(&o);
    if (memcmp(o.gain, fh.look.gain, sizeof o.gain) || memcmp(o.pos, fh.look.pos, sizeof o.pos)) view_write();
}

static void fh_rescale(void) {
    if (fh.run) gain_now();
}

// ---- acquisition ----

// A pass of the record and view set is on the screen. A capture's start clears the bit (it writes TRACE_CTRL) and holds
// the picture, so until the next pass ends that one still stands.
static bool drawn(void) {
    if (fpga_read(R_TRACE_CTRL) & CTRL_DRAWN) {
        fh.pass = true;
        fh.pass_seq = fpga_read(R_MEAS_SEQ);
        return true;
    }
    return fh.pass && fpga_read(R_MEAS_SEQ) == fh.pass_seq;
}

// Whether the view set is on the screen: MEAS is then of its curve or lines. Asked before each TRACE_CTRL write, which
// clears the bit, so that until the next pass shows it is known what the set on the screen is of
static bool set_note(void) {
    if (!fh.can_sinc) return true;
    if (!(fpga_read(R_TRACE_CTRL) & CTRL_DRAWN)) return false;
    fh.set_curve = fh.look.curve;
    return true;
}

// The record's pass is drawn before the next capture: with the columns held meanwhile, every record shows with its
// own trigger's view (a view applied late would draw it a sample off)
static void start(void) {
    if (fh.off || !fh.run || fh.started || fh.drawing || fh.att_wait || fh.refused || !adc_ready()) return;
    fh.started = true;
    set_note();
    ctrl_put(ctrl_now());
    persist_check();
    begin();
}

// The ADC's clocks on, each half's data on its clean edge. Interleaving, half B's late and CH1's input on both halves (G3
// high); stock has it there at every timebase, which costs noise near 0 V (docs/gateware-registers.md "ADC timing")
static void adc_clock(bool late) {
    if (fh.ls) return;  // its registers there are another ADC's: adc_ls.c
    uint16_t v = late ? 0x23U : 1U;
    v |= FH_ADC_EDGES(v);
    if (v == fh.clock) return;
    if ((v ^ fh.clock) & 2U) put(R_ADC_CLOCK, (uint16_t)(v & ~1U));  // lateness is taken only while the clocks are off
    put(R_ADC_CLOCK, v);
    fh.clock = v;
}

// The gateware starts the next capture by itself where one fits half the ring (a Single's doesn't), also one longer
// than a frame: the MCU's own start would wait for the record's pass first
SLOW static bool live_fits(const struct layout *l) {
    if (l->seg) return true;  // each re-arms by itself, at any length
    if (!fh.can_repeat || l->roll || l->avg || sc.trig.sweep == SCOPE_SWEEP_SINGLE || l->div > 255U) return false;
    float values = (float)l->len + (float)fh.delay * (float)l->uv / (float)l->uw;
    return in_half(l) && values_ms(l, values) <= LIVE_MAX_MS;
}

static void fh_capture(void) {
    if (fh.started) put(R_ACQ_CMD, CMD_STOP);  // a record completed during the writes below isn't lost
    take_done(false);  // before the setup it was taken with changes
    struct layout *l = &fh.cap;
    fh.mean = fh.hres && fh.can_cic2 && fpga_read(R_SCRATCH) == HRES_MEAN;
    layout_of(sc.tb, l);
    adc_clock(l->ilv);
    put(R_LAYERS, sc.layers);
    fh.pre = fh.delay = 0;
    if (!l->roll) place_trigger(l, sc.h_win, &fh.pre, &fh.delay);
    wr32(R_ACQ_DIV, l->div);
    if (fh.ls) put(R_ACQ_FAST, FAST_PLACE | l->lg);
    put(R_ACQ_SHIFT, l->filter);
    if (fh.can_segment)
        put(R_SEG_SETUP, (uint16_t)(l->seg | l->slot << 8 | (sc.trig.sweep == SCOPE_SWEEP_SINGLE ? 0U : SEG_RING)));
    put(R_ACQ_PRE, (uint16_t)fh.pre);
    put(R_ACQ_POST, (uint16_t)(words_of(l) - fh.pre));
    wr32(R_ACQ_DELAY, fh.delay);
    fh.live = live_fits(l);
    write_trigger();  // ACQ_WAIT too
    write_gate();
    if (l->roll || fh.rec.l.roll) {  // roll writes over the shown record, and shows its ring at once
        fh.rec.ok = l->roll;
        fh.rec.l = *l;
        fh.rec.count = 0;
    }
    fh.refused = false;
    fh.started = fh.drawing = false;  // a new start below, also over one under way (the gateware restarts)
    if (live()) view_write();  // before the first record: the old picture stays until it is drawn
    start();
    if (!live()) view_write();
}

static void recorded(void) {
    fh.waited = false;
    fh.waits = 0;
}

// single_ends: a Single's capture ends the run (not when a new setup takes over)
static void take_record(uint16_t s, bool single_ends) {
    uint32_t sub = rd32(R_ACQ_SUB);
    uint16_t frac = fpga_read(R_ACQ_FRAC);
    fh.rec.ok = true;
    fh.rec.real = (s & ST_REAL) != 0;
    recorded();
    fh.rec.l = fh.cap;
    // each capture of an average is laid on its own trigger
    fh.rec.trig256 = fh.cap.avg ? planned_trig() : trig_of(&fh.cap, fh.pre, fh.delay, sub, frac);
    fh.started = false;
    if (single_ends && (sc.trig.sweep == SCOPE_SWEEP_SINGLE || fh.stop_pending)) fh.run = false;  // scope_poll: stopped
    if (!fh.run) fh.stop_pending = false;
    fh.drawing = fh.run && (sc.layers & 2U);
    fh.draw_at = board_millis();
    view_write();
}

// Live: the newest record, if one completed since the last call. The count is read first: a record in between shows
// as new at the next call again.
static bool take_live(void) {
    if (seg_held()) return false;
    uint16_t n = fpga_read(R_ACQ_RECORDS), p = fpga_read(R_ACQ_PLACE);
    if (n == fh.records) return false;
    fh.records = n;
    int32_t at = (int32_t)((p & 0x7FFU) ^ 0x400U) - 0x400;  // 11 bits signed, 1/256 trace point
    fh.rec.ok = true;
    fh.rec.real = (p & PLACE_REAL) != 0;
    recorded();
    fh.rec.l = fh.cap;
    fh.rec.trig256 = planned_trig() + at * (fh.cap.peak ? 2 : 1);
    fh.over = false;
    fh.joined = cv.stale = true;
    fh.armed_seen = false;  // the next fills before it arms, 16 ms at 2 ms/div
    return true;
}

// Averaging, the count rises with a start's first average only, whose trigger stands where it was planned (PLACE 0);
// its picture, held since the start, then follows the average. True with that one.
static bool take_average(uint16_t s) {
    if ((s & ST_STATE) != ST_ARMED) recorded();
    if (!take_live()) {
        if (fh.rec.ok) fh.rec.real = (fpga_read(R_ACQ_PLACE) & PLACE_REAL) != 0;
        return false;
    }
    fh.joined = false;  // LIVE's
    view_write();
    return true;
}

// Before a capture under way is dropped (a stop, an attenuator change, a new setup): a record it completed since the
// last poll is the one the gateware now shows and reads, so its format and trigger are taken. A stop keeps a done one.
static void take_done(bool single_ends) {
    if (!fh.started || fh.cap.roll) return;
    uint16_t s = fpga_read(R_ACQ_STATUS);
    for (int k = 0; k < 8 && (s & ST_STATE) == ST_DONE && !(s & ST_READY); k++) s = fpga_read(R_ACQ_STATUS);
    if (fh.live) {
        take_live();
        return;
    }
    if (fh.cap.avg) {  // stopped within an average: it is finished first
        for (int k = 0; k < AVG_STOP_READS && (s & ST_STATE) == ST_DONE && !(s & ST_READY); k++)
            s = fpga_read(R_ACQ_STATUS);
        take_average(s);
        return;
    }
    if (s & ST_READY) take_record(s, single_ends);
}

static uint32_t roll_count(void) {
    uint32_t lo = fpga_read(R_ACQ_COUNT);  // 1E first: it passes its high half to 1F
    return lo | (uint32_t)fpga_read(R_ACQ_COUNT + 1) << 16;
}

// ---- segments (docs/gateware-registers.md "Segments") ----

// The entry of a slot, in eight words at the memory's top
static void seg_entry(unsigned slot, uint16_t e[8]) {
    put(R_RD_POS, (uint16_t)(RD_RAW | ((~slot & 0xFFFU) << 3)));
    for (unsigned i = 0; i < 8; i++) e[i] = fpga_read(R_RD_DATA);
}

static int64_t seg_trig(const struct layout *l, const uint16_t e[8]) {
    return trig_of(l, fh.pre, fh.delay, e[4] | (uint32_t)(e[5] & 0x1FFU) << 16, e[6]);
}

// The newest segment's numbers; false with none complete
static bool seg_done(uint8_t *held, uint8_t *newest, uint32_t *count) {
    uint16_t d = fpga_read(R_SEG_DONE);  // first: it passes the count of the same moment on
    *count = rd32(R_SEG_COUNT);
    *held = (uint8_t)d;
    *newest = (uint8_t)(d >> 8);
    return *held != 0;
}

// Whether the one picked hasn't been written over: at most N - 1 more completed since
static bool seg_whole(void) {
    uint8_t held, newest;
    uint32_t count;
    return seg_done(&held, &newest, &count) && count - fh.seg.count < fh.cap.seg;
}

// While they run: the newest one becomes the record read
static bool seg_pick(void) {
    uint16_t e[8];
    for (int k = 0; k < READ_TRIES; k++) {
        uint8_t held, newest;
        if (!seg_done(&held, &newest, &fh.seg.count)) break;
        seg_entry(newest, e);
        if (!seg_whole()) continue;
        fh.seg.base = (uint16_t)(newest * (128U << fh.cap.slot));
        fh.seg.first = e[0];
        fh.rec.ok = true;
        fh.rec.real = true;
        recorded();
        fh.rec.l = fh.cap;
        fh.rec.trig256 = seg_trig(&fh.cap, e);
        return true;
    }
    fh.rec.ok = false;
    return false;
}

static unsigned seg_slot(unsigned i) {  // of segment i, 1 the oldest, in a ring of N + 1 slots
    unsigned n = fh.rec.l.seg + 1U;
    return (fh.seg.newest + 1U + n - fh.seg.held + i - 1U) % n;
}

// Stopped: segment i shown, with its trigger's place for a picture of several
SLOW static void seg_show(unsigned i) {
    uint16_t e[8];
    unsigned slot = seg_slot(i);
    seg_entry(slot, e);
    fh.rec.trig256 = seg_trig(&fh.rec.l, e);
    int64_t place = (fh.rec.trig256 - planned_trig()) / (fh.rec.l.peak ? 2 : 1);
    put(R_SEG_FIRST, e[0]);
    put(R_SEG_PLACE, (uint16_t)(((uint64_t)place & 0x7FFU) | (e[5] & PLACE_REAL)));
    put(R_SEG_SHOW, (uint16_t)slot);
}

// All of them as one picture, the shown one last, so it is the bright one; TRACE_CTRL bit 8 holds the picture until then
SLOW static void segs_draw(void) {
    ctrl_put((uint16_t)(ctrl_now() | CTRL_GATHER));
    for (unsigned k = 1; k <= fh.seg.held; k++) {
        seg_show(k == fh.seg.held ? fh.seg.shown : k < fh.seg.shown ? k : k + 1U);
        uint32_t at = board_millis();
        while ((fpga_read(R_TRACE_CTRL) & CTRL_PASS) && board_millis() - at < SEG_PASS_MS) {}
        board_watchdog_feed();
    }
    ctrl_put(ctrl_now());
    fh.seg.drawn = true;
    fh.kept_at = board_millis();
}

static bool segs_stored(void) { return !fh.off && !fh.run && fh.rec.ok && fh.rec.l.seg; }

// The one just asked for is on the screen: its numbers are the pass's
SLOW static void seg_wait(void) {
    while ((!drawn() && !fh.seg.all) || board_millis() - fh.kept_at < KEPT_DRAW_MS) {
        if (board_millis() - fh.kept_at >= DRAW_WAIT_MS) return;
    }
}

SLOW static void fh_seg_state(struct scope_segs *s) {
    *s = (struct scope_segs){0};
    if (fh.off) return;
    if (segs_run()) {
        uint8_t newest;
        s->n = fh.cap.seg;
        seg_done(&s->held, &newest, &s->total);
    } else if (segs_stored()) {
        uint8_t held, newest;
        seg_done(&held, &newest, &s->total);
        *s = (struct scope_segs){.total = s->total, .n = fh.rec.l.seg, .held = fh.seg.held, .shown = fh.seg.shown,
                                 .all = fh.seg.all};
    }
}

SLOW static bool fh_seg_show(unsigned i, bool all) {
    if (!segs_stored() || i < 1 || i > fh.seg.held) return false;
    fh.seg.shown = (uint8_t)i;
    fh.seg.all = all;
    fh.seg.drawn = false;
    if (!all) seg_show(i);
    fh.kept_at = board_millis();
    view_write();
    return true;
}

// The stamp in 8 ns, lane B's 4 ns, less FRAC of a trigger sample (8 ns, interleaved 4)
SLOW static bool fh_seg_time(unsigned i, int64_t *t64) {
    uint16_t e[8];
    if (!segs_stored() || i < 1 || i > fh.seg.held) return false;
    seg_entry(seg_slot(i), e);
    int64_t stamp = (int64_t)(e[1] | (uint64_t)e[2] << 16 | (uint64_t)e[3] << 32);
    if (fh.ls) {  // FRAC from the trigger word on, which is one of those its clock wrote
        unsigned lg = fh.rec.l.lg && fh.rec.l.one ? fh.rec.l.lg - 1U : fh.rec.l.lg;  // of a clock's words
        uint32_t word = (e[0] + fh.pre - fh.delay) & ((1U << lg) - 1U);
        *t64 = stamp * 512 + (int64_t)word * (512 >> lg) + (int16_t)e[6] / 4;
        return true;
    }
    *t64 = stamp * 512 + ((e[6] & 0x100U) ? 256 : 0) - (e[6] & 0xFFU) * (fh.rec.l.ilv ? 1 : 2);
    return true;
}

// The run has ended: the newest one shown alone, or no record
SLOW static void seg_stopped(void) {
    uint32_t count;
    uint16_t s = fpga_read(R_ACQ_STATUS);  // a capture that waited for a pass: SEG_SHOW isn't taken before
    for (int k = 0; k < AVG_STOP_READS && (s & ST_STATE) != 0 && !(s & ST_READY); k++) s = fpga_read(R_ACQ_STATUS);
    fh.rec.ok = seg_done(&fh.seg.held, &fh.seg.newest, &count);
    if (count != fh.seg.count) sc.info.setup_ms = board_millis();  // another than the one a host's pause held
    fh.seg.shown = fh.seg.held;
    if (!fh.rec.ok) {
        log_printf("FreeHDS gateware: stopped with no segment complete");
        return;
    }
    fh.rec.l = fh.cap;
    fh.rec.real = true;
    seg_show(fh.seg.shown);
    fh.kept_at = board_millis();
}

static void meas_poll(struct scope_hw_status *st);
static void curve_poll(uint32_t now);
static void fh_run(bool run);

static void att_poll(uint32_t now) {
    if (!fh.att_wait) return;
    if (now - fh.att_since >= ATT_LIMIT_MS) {
        log_printf("FreeHDS gateware: the attenuator lines did not move in %u ms (FE_ATT %04X): captures go on",
                   ATT_LIMIT_MS, fpga_read(R_FE_ATT));
        fh.att_wait = false;
    } else if (fpga_read(R_FE_ATT) & ATT_BUSY) {
        fh.att_moved = false;
    } else if (!fh.att_moved) {
        fh.att_moved = true;
        fh.att_at = now;
    } else if (now - fh.att_at >= RELAY_SETTLE_MS) {
        fh.att_wait = false;
    }
}

// The ADC takes some 2 W (the ADC08D1500's figure, which it copies): off five minutes after the scope's last
// use, as stock switches it off, and awake for the next one (0.85 s)
#define ADC_REST_MS 300000U
SLOW static void adc_rest(void) {
    if (!fh.away || fh.run) {
        fh.used_at = board_millis();
        if (adc_ls_state() == ADC_LS_OFF) adc_ls_start();
    } else if (board_millis() - fh.used_at >= ADC_REST_MS) {
        adc_ls_sleep();
    }
}
SLOW static void fh_away(bool on) {
    fh.away = on;
    if (!on && fh.ls && !fh.off && adc_ls_state() == ADC_LS_FAILED) adc_ls_start();
}
SLOW static enum scope_adc_fault fh_adc_fault(unsigned *stops) {
    *stops = adc_ls_stops();  // under any image: a count that fell would be told as a stop
    if (!fh.ls || fh.off || adc_ls_state() != ADC_LS_FAILED) return SCOPE_ADC_OK;
    return adc_ls_fault() == ADC_LS_BAD_DATA ? SCOPE_ADC_BAD_DATA : SCOPE_ADC_NO_CLOCK;
}

static void fh_poll(struct scope_hw_status *st) {
    if (fh.off) {
        *st = (struct scope_hw_status){.r3e = !fh.down, .stopped = !fh.down};  // down: the run state is kept
        return;
    }
    if (fh.ls && fh.started && !adc_ready()) break_off();  // its clock stopped, or a gain was changed
    uint16_t s = fpga_read(R_ACQ_STATUS);
    uint32_t now = board_millis();
    // A Stop waits for a capture: none under way (refused, an attenuator change, a setup that rolls) stops now
    if (fh.stop_pending && (fh.cap.roll || (!fh.started && !held_up()))) fh_run(false);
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
    } else if (fh.started && live()) {
        if (take_live() && fh.stop_pending) fh_run(false);  // the Stop's record
        else if (fh.cap.seg && sc.trig.sweep == SCOPE_SWEEP_SINGLE && (fpga_read(R_SEG_DONE) & 0xFFU) >= fh.cap.seg &&
                 !seg_held())
            fh_run(false);  // a Single's are in
    } else if (fh.started && fh.cap.avg && !(s & ST_READY)) {
        if (take_average(s) && fh.stop_pending) fh_run(false);
    } else if (fh.started && (s & ST_READY)) {
        take_record(s, true);  // an average: a Single's N are in
    } else if (fh.started && (s & ST_STATE) == ST_AFTER && !fh.trig_seen) {
        fh.trig_seen = true;
        fh.trig_at = now;
    }
    // signed: take_record above may set draw_at after `now` was read (review of 3b7d0776)
    if (fh.drawing && (drawn() || (int32_t)(now - fh.draw_at) >= (int32_t)DRAW_WAIT_MS))
        fh.drawing = false;
    att_poll(now);
    start();
    if (fh.p_again && now - fh.p_at >= PERSIST_SETTLE_MS) {
        fh.p_again = false;
        if (fh.run && fh.p_on) {
            picture_again();
            put(R_TRACE_PERSIST, 3);
        }
    }
    // Normal: no longer triggered once armed longer than Auto would wait, until the next record. Added up over the
    // captures: a read for the decoder restarts them twice a second, at 50 ms/div each before its wait was over
    bool armed = fh.started && (s & ST_STATE) == ST_ARMED;
    if (armed && fh.armed_seen) fh.waits += now - fh.armed_at;
    fh.armed_seen = armed;
    fh.armed_at = now;
    if (fh.waits > fh.wait_ms) fh.waited = true;
    curve_poll(board_millis());
    *st = (struct scope_hw_status){.r3e = !fh.run, .r3c = s, .stopped = !fh.run, .triggered = fh.rec.real && !fh.waited};
    meas_poll(st);
}

// A capture under way that wrote over the shown record and isn't complete (its ACQ_STATUS in *s): stopping it now
// would leave no record
static bool busy(uint16_t *s) {
    if (fh.off || !fh.run || !fh.started || !fh.over || fh.cap.roll || fh.cap.seg) return false;  // those stop at once
    if ((fh.live || fh.cap.avg) && fpga_read(R_ACQ_RECORDS) != fh.records) return false;  // complete, the next begun
    *s = fpga_read(R_ACQ_STATUS);
    return !(*s & (ST_READY | ST_REFUSED));
}

// Its time left: after the trigger, the post-trigger words' (review of 5bedc87a: a late trigger read as past its
// time); else fresh_ms's from its start. Armed past that, not known (Normal or Single waiting for a trigger).
static uint32_t fh_busy_ms(void) {
    uint16_t s;
    if (held_up()) return fh_fresh_ms();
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
    if (!held_up() && !busy(&s)) return false;
    fh.stop_pending = true;
    return true;
}

static bool fh_has_record(void) { return fh.rec.ok; }

static void fh_run(bool run) {
    fh.stop_pending = false;
    fh.seg.all = false;
    if (run) {  // scope.c's full setup follows and starts it
        fh.run = true;
        fh.kept = false;
        return;
    }
    put(R_ACQ_CMD, CMD_STOP);  // the last complete record stays, shown and read
    take_done(false);
    if (fh.started && fh.over && !fh.rec.ok && !fh.cap.seg)
        log_printf("FreeHDS gateware: stopped mid-capture: no record");
    if (fh.run && fh.cap.roll) fh.rec.count = roll_count();
    bool keep = live() && fh.joined && !fh.cap.seg;
    bool segs = segs_run();
    fh.run = false;
    fh.started = false;
    fh.drawing = false;
    if (keep) {  // LIVE stays on: the next frame has the last records too, and no other comes
        look_of(&fh.look);
        fh.kept = true;
        fh.kept_at = board_millis();
    }
    if (segs) seg_stopped();
    view_write();
}

static void fh_force(void) {
    if (fh.started) put(R_ACQ_CMD, CMD_FORCE);
}

static void fh_peak(bool on) { fh.peak = on; }
static void fh_hires(bool on) { fh.hres = on; }
static bool fh_can_average(void) { return fh.can_average; }
static void fh_average(bool on, unsigned log2n) {
    fh.avg = on;
    fh.avg_log2 = (uint8_t)log2n;
}
static bool fh_reads_on(void) {
    if (!segs_run()) return averaging() && fh.started && fh.rec.ok;
    fh.seg.used = false;
    seg_pick();  // none yet: the pause finds no record, and the scope runs on
    return true;
}

SLOW static bool fh_can_trgout(void) { return fh.can_trgout && !fh.off; }
SLOW static bool fh_can_serial(void) { return fh.can_serial && !fh.off; }
SLOW static bool fh_can_i2c(void) { return fh.can_i2c && !fh.off; }
SLOW static void fh_trgout(uint16_t mode, uint16_t width) {
    put(R_TRIG_OUT_WIDTH, width);
    put(R_TRIG_OUT, mode);
}
static const struct scope_hw_trgout trgout = {fh_can_trgout, fh_trgout};

static bool fh_can_segment(void) { return fh.can_segment; }
static void fh_seg_set(unsigned n) { fh.segs = (uint8_t)(n > SEG_MAX ? 0U : n); }
static const struct scope_hw_seg segments = {fh_can_segment, fh_seg_set, fh_seg_state, fh_seg_show, fh_seg_time};
static void fh_set_depth(uint32_t values) { fh.depth = values; }

static bool fh_can_persist(void) { return fh.can_persist; }
static void fh_persist(bool on) {
    fh.persist = on;
    persist_check();
}

static bool fh_can_sinc(void) { return fh.can_sinc || fh.mcu; }
SLOW static void sinc_again(void) {
    struct look o;
    look_of(&o);
    if (!o.curve != !fh.look.curve) view_write();  // else nothing the FPGA draws changes
}
SLOW static void fh_sinc(bool on) {
    fh.lines = !on;
    sinc_again();
}

static bool fh_can_thin(void) { return fh.can_thin; }
SLOW static void fh_thin(bool on) {
    fh.thin = on;
    if (fh.look.thin != on) view_write();
}

// Persistence takes the picture on screen alone; a picture kept after a Stop gives way to the last capture; an average
// starts again
static void fh_clear(void) {
    if (fh.kept) {
        fh.kept = false;
        view_write();
    }
    if (averaging()) restart();
    if (fh.p_on) put(R_TRACE_PERSIST, 3);
}

static void fh_layers(void) { put(R_LAYERS, sc.layers); }

static void fh_view(void) {
    put(R_LAYERS, sc.layers);
    if (!averaging() && !segs_run()) view_write();  // paused for a read: nothing moved
}

// ---- the front end's calls ----

// The other channel's change starts the frame's picture, and an average, again too, as the trigger source's does in
// fh_levels
static void moved(int ch) {
    fh_levels(ch);
    if (ch != sc.trig.source && !i2c_on() && (live() || averaging())) restart();
}

static void fh_channel(int ch) {
    if (fh.ls) break_off();
    fe_vertical();
    fe_att();
    fe_lines();
    fe_pos(ch);
    moved(ch);
}

static void fh_position(int ch) {
    fe_pos(ch);
    fe_vertical();
    moved(ch);
}

static void fh_lines(void) {
    fe_lines();
    if (averaging()) restart();
    else if (fh.run) picture_again();
}

static void fh_ch2(bool on) {
    (void)on;
    fe_vertical();
    fe_lines();
    fe_pos(2);
    write_trigger();
    view_write();  // CH2's trace shown or not
}

// Stock's D0 moves the interleaved halves apart; ours has one fixed phase (FH_ADC_PHASE): scope_set_ilv refuses a d0.
// The capture under way starts again, so the next record is all at the new trims (selfcal.c waits fresh_ms for it)
SLOW static void fh_trims(bool d0, bool zero1, bool zero2) {
    (void)d0;
    fe_vertical();
    if (zero1) fe_pos(1);
    if (zero2) fe_pos(2);
    fh.trims++;
    restart();
}

// No relay pulse in ours. Before a hand-over the lock shuts every group, as docs/gateware-plan.md "Safety" asks.
// The HDS2202S's converter, on every screen (modes_poll): its start, its watch and its rest. A read that waits without
// fh_poll calls it too: a gain goes out and the next capture starts all the same.
SLOW static void ls_poll(void) {
    adc_rest();
    adc_ls_poll();
    if (!held_up()) return;
    att_poll(board_millis());
    start();
}
static void fh_relay_poll(void) {
    if (fh.ls && !fh.off) ls_poll();
}
static void fh_relay_release(void) { put(R_UNLOCK, 0); }

// ---- readings ----

struct reader {
    struct layout l;
    bool b, none;    // channel 2's byte; a channel the record doesn't hold (zeros)
    int32_t unit;    // the unit held
    int8_t v[2];
    int16_t sum;     // a sum or an average as it stands (wide)
    int64_t from, to;  // the values it holds: the record's, or the ring's up to the newest
    bool raw;        // a segment while they run, by its address; its slot's mask
    uint32_t mask;
};

static void rd_begin(struct reader *r, const struct layout *l, int ch) {
    r->l = *l;
    r->b = ch == 2;
    r->none = ch == 2 && l->one;
    r->unit = -2;
    r->from = 0, r->to = l->len;
    r->raw = segs_run();
    r->mask = (128U << l->slot) - 1U;
    if (!l->roll) return;
    r->to = newest256() / 256;
    if (fh.rec.count >= RING_WORDS) r->from = r->to - full_len(l);
}

// Value k of the record (rolling: of the ring, wrapping); 0 outside it. A unit after the last is read on, others seek.
static int8_t rd_value(struct reader *r, int64_t at) {
    const struct layout *l = &r->l;
    if (r->none) return 0;
    if (!l->roll && (at < 0 || at >= l->len)) return 0;
    uint32_t k = (uint32_t)at & (full_len(l) - 1U);  // a power of two: no division a value (a record has 65536)
    int32_t u = (int32_t)(k >> (l->uv == 2));
    if (u != r->unit) {
        uint32_t at_w = (uint32_t)u * l->uw;
        if (r->raw) {
            at_w = (fh.seg.first + at_w) & r->mask;
            if (u != r->unit + 1 || !at_w) put(R_RD_POS, (uint16_t)(RD_RAW | fh.seg.base | at_w));
        } else if (u != r->unit + 1) {
            put(R_RD_POS, (uint16_t)(at_w & (RING_WORDS - 1)));
        }
        uint16_t w0 = fpga_read(R_RD_DATA), w1 = l->uw == 2 ? fpga_read(R_RD_DATA) : 0;
        int8_t lo0 = (int8_t)(uint8_t)w0, hi0 = (int8_t)(uint8_t)(w0 >> 8);
        if (wide(l)) {  // a sum or an average a word: two channels A's, then B's
            r->sum = (int16_t)(r->b && l->uw == 2 ? w1 : w0);
            r->v[0] = hres_count((uint16_t)r->sum, l);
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
    return r->v[l->uv == 2 ? k & 1U : 0U];
}

// While captures follow each other, one may complete before or during a readout: the gateware then shows and reads
// the new record (ACQ_STATUS bit 3). Take it first, as fh_poll would; true if one completed since the last call.
static bool overtaken(void) {
    if (!fh.started || fh.cap.seg) return false;
    if (fh.live) return take_live();
    uint16_t s = fpga_read(R_ACQ_STATUS);
    if (fh.cap.avg && !(s & ST_READY)) return take_average(s);
    if (!(s & ST_READY)) return false;
    take_record(s, true);
    return true;
}

// The places in the points read for a curve: sinc_columns takes them
struct places {
    int32_t at, from, to;  // the first, and the record's
};
static void screen_once(int ch, int8_t *dst, unsigned n);
static void screen_curve(const struct view *v, const struct places *p, int ch, int8_t *dst, unsigned n);
static bool curve_read(struct view *v, int ch, struct places *p);
static void next_waits(bool segs, bool *waiting);
static void captures_go(void);

// The 600 screen points as the shown pass drew them (POINTS_DATA's top bytes, before gain and position), read between
// two equal MEAS_SEQ: 300 reads, against a record readout's up to thousands. False if no pass of the record shows.
static bool screen_points(int ch, int8_t *dst) {
    if ((fh.kept || fh.seg.all) && board_millis() - fh.kept_at < KEPT_DRAW_MS) return false;  // still of the frame before's record
    // A record just completed: its pass ends within a frame or two, where reading the record takes up to 50 ms
    while (!drawn())
        if (!fh.drawing || board_millis() - fh.draw_at >= DRAW_WAIT_MS) return false;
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

// 300 columns of the view as (max, min), all from one record: the MCU's curve, the screen's points, else (no pass shown yet,
// sums not counting 256 a sample) the record read as the gateware's columns span it
static int fh_screen(int ch, int8_t *dst, unsigned n) {
    overtaken();
    if (!fh.rec.ok) return -1;
    struct view v;
    struct places p;
    view_of(&v);
    bool curve = fh.mcu && curved(&v), segs = segs_run(), waiting = false, ok = false;
    if (curve) {  // checked once its points are read: working it out takes the time of many captures
        ok = curve_read(&v, ch, &p);
        if (ok) screen_curve(&v, &p, ch, dst, n);
    } else if (n == 2 * COLS && !v.l.roll && (!v.l.hres || meas_unit(&v.l) == 256.0f)) {
        ok = screen_points(ch, dst);
    }
    bool last = !ok && !segs;  // read as it is then, if captures go on through every try
    for (int k = 0; k < READ_TRIES && !ok; k++) {
        if (segs && !seg_held() && !seg_pick()) break;
        screen_once(ch, dst, n);
        ok = segs ? seg_whole() : !overtaken();
        if (!ok) next_waits(segs, &waiting);
    }
    if (waiting) captures_go();
    if (!ok && !last) return -1;
    sc.info.readouts++;
    return (int)n;
}

// Trace point k (peak: a pair) as its high and low, 1/256 count; false outside the record
static bool point_at(struct reader *r, int64_t k, int32_t v[2]) {
    int vpp = r->l.peak ? 2 : 1;
    if (r->none || k * vpp < r->from || k * vpp >= r->to) return false;
    v[0] = rd_value(r, k * vpp) * 256;
    v[1] = vpp == 2 ? rd_value(r, k * 2 + 1) * 256 : v[0];
    return true;
}

// ---- the curve worked out here (docs/hds2202s-curve.md) ----

// A picture's points, each channel's from SINC_BEFORE before column 0's left edge on
static int16_t pts[2][CURVE_POINTS];

// The record's words one after another: 8 bits a sample, both channels of one or two samples of the only one
static void points_fast(const struct layout *l, int32_t a, int32_t b, int16_t *pa, int16_t *pb) {
    int32_t n = b - a + 1;
    if (l->uv == 1) {
        put(R_RD_POS, (uint16_t)a);
        for (; n > 0; n--) {
            uint32_t w = fpga_read(R_RD_DATA);
            *pa++ = (int16_t)(uint16_t)(w << 8);
            *pb++ = (int16_t)(uint16_t)(w & 0xFF00U);
        }
        return;
    }
    put(R_RD_POS, (uint16_t)(a >> 1));
    if (a & 1) *pa++ = (int16_t)(uint16_t)(fpga_read(R_RD_DATA) & 0xFF00U), n--;
    for (; n > 0; n -= 2) {
        uint32_t w = fpga_read(R_RD_DATA);
        *pa++ = (int16_t)(uint16_t)(w << 8);
        if (n > 1) *pa++ = (int16_t)(uint16_t)(w & 0xFF00U);
    }
}

// The points of channel ch, or of both (0); the record's first and last stand for those past its ends. No place (from and
// to 0) where the view lies outside the record, or the record hasn't the channel
static void points_read(const struct view *v, int ch, struct places *p) {
    const struct layout *l = &v->l;
    *p = (struct places){0};
    int64_t t0 = floor_div(v->start256, 256), last = (int64_t)l->len - 1;
    int64_t far = t0 - SINC_BEFORE + ((l->step * COLS) >> 16) + 1 + SINC_POINTS;  // the last read
    if (t0 > last || far < 0 || (ch == 2 && l->one)) return;
    int32_t first = (int32_t)t0 - SINC_BEFORE, end = (int32_t)far;
    int32_t a = first < 0 ? 0 : first, b = far > last ? (int32_t)last : end;
    p->at = (int32_t)(v->start256 - t0 * 256) * 1024 + (1 << 11);  // half a step on
    p->from = t0 < 0 ? (int32_t)-t0 * SINC_ONE : 0;
    p->to = (last - t0 > 1000 ? 1000 : (int32_t)(last - t0)) * SINC_ONE + (1 << 12);  // to the last point itself
    if (l->uw == 1 && !wide(l) && !segs_run()) {
        points_fast(l, a, b, pts[0] + (a - first), pts[1] + (a - first));
    } else {
        for (int k = 0; k < (l->one ? 1 : 2); k++) {
            struct reader r;
            if (ch && ch != k + 1) continue;
            rd_begin(&r, l, k + 1);
            for (int32_t i = a; i <= b; i++) {
                int8_t c = rd_value(&r, i);
                pts[k][i - first] = wide(l) ? r.sum : (int16_t)(c * 256);  // an average: its 16 bits
            }
        }
    }
    for (int k = 0; k < 2; k++) {
        for (int32_t i = first; i < a; i++) pts[k][i - first] = pts[k][a - first];
        for (int32_t i = b + 1; i <= end; i++) pts[k][i - first] = pts[k][b - first];
    }
}

#define CURVE_PART 25U  // columns worked out at a time: one more value each

// The 300 columns as (max, min) of the curve trace_sinc.v draws, 1,201 values, from the points read; 0 without one
SLOW static void screen_curve(const struct view *v, const struct places *p, int ch, int8_t *dst, unsigned n) {
    n = n > 2U * COLS ? 2U * COLS : n;  // the screen's columns are all there is
    struct sinc_span s[CURVE_PART];
    for (unsigned c = 0; c < n / 2U; c += CURVE_PART) {
        unsigned some = n / 2U - c < CURVE_PART ? n / 2U - c : CURVE_PART;
        sinc_columns(pts[ch == 2], p->at + (int32_t)(c * SINC_VALUES * v->l.step), v->l.step, p->from, p->to, s, some);
        for (unsigned i = 0; i < some; i++, dst += 2) {
            bool none = s[i].hi < s[i].lo;
            dst[0] = none ? 0 : (int8_t)floor_div(s[i].hi, 256);
            dst[1] = none ? 0 : (int8_t)floor_div(s[i].lo, 256);
        }
    }
}

// Captures that follow by themselves come faster than one is read: the next one waits, and the trigger runs on. An image
// without that has to stop them, which starts holdoff and the AC mean anew; begin() is their way on
static void captures_wait(void) {
    if (fh.can_mcu) {
        put(R_ACQ_CMD, CMD_PAUSE);
        return;
    }
    cv.stops++;
    put(R_ACQ_CMD, CMD_STOP);
    take_done(false);
}
static void captures_go(void) {
    if (fh.can_mcu) put(R_ACQ_CMD, 0);
    else begin();
}

// A record was written over within its read: the next capture waits until captures_go, once a read. A ring of few segments
// is too, but it waits only for the MCU's curve on an image that can: a stop would empty it
static void next_waits(bool segs, bool *waiting) {
    if (*waiting || !(segs ? fh.mcu && fh.can_mcu : live())) return;
    captures_wait();
    *waiting = true;
}

// The points of channel ch, or of both (0), all of one record: the newest, or with segments the newest of those
static bool curve_read(struct view *v, int ch, struct places *p) {
    bool segs = segs_run(), waiting = false, ok = false;
    for (int k = 0; k < READ_TRIES; k++) {
        if (segs ? seg_held() || seg_pick() : fh.rec.ok) {
            view_of(v);
            if (!curved(v)) break;
            points_read(v, ch, p);
            if (!segs) (void)fpga_read(R_ACQ_STATUS);  // a new record is read some 20 clocks before ACQ_RECORDS counts it
            ok = segs ? seg_whole() : !overtaken();
            if (ok) break;
        } else if (!segs || waiting) {
            break;  // there is none yet
        }
        cv.again++;
        next_waits(segs, &waiting);
    }
    if (waiting) captures_go();
    return ok;
}

// Channel k's rows into slot k: worked out first, so that the panel sees them change at once
static void curve_slot(unsigned k, const struct view *v, const struct places *p) {
    uint16_t rows[COLS];
    struct sinc_span s[CURVE_PART];
    struct sinc_pen pen = {.gain = fh.look.gain[k], .pos = (int16_t)fh.look.pos[k], .thin = fh.look.thin};
    sinc_pen_up(&pen);
    for (unsigned c = 0; c < COLS; c += CURVE_PART) {
        sinc_columns(pts[k], p->at + (int32_t)(c * SINC_VALUES * v->l.step), v->l.step, p->from, p->to, s, CURVE_PART);
        sinc_rows(&pen, s, CURVE_PART, rows + c);
    }
    put(R_REF_IDX, (uint16_t)(k << 9));
    for (unsigned c = 0; c < COLS; c++) put(R_REF_DATA, rows[c]);
    fh.ref_idx = (uint16_t)((k ^ 1U) << 9);
}

static bool curve_draw(void) {
    struct view v;
    struct places p;
    uint32_t t0 = ticks();
    if (!curve_read(&v, 0, &p)) return false;
    cv.used = true;
    cv.have = CTRL_CH1 | (v.l.one ? 0U : fh.ctrl & CTRL_CH2);
    for (unsigned k = 0; k < REF_SLOTS; k++)
        if (cv.have >> k & 1U) curve_slot(k, &v, &p);
    cv.pictures++;
    cv.ticks = ticks() - t0;
    cv.ticks_max = cv.ticks > cv.ticks_max ? cv.ticks : cv.ticks_max;
    return true;
}

// REF_SHOW, and the channels' own rows shown or not, as the curve is
static void curve_show(void) {
    uint8_t show = cv.want && cv.have ? (uint8_t)(REF_CURVE | (cv.have & fh.ctrl)) : 0U;
    if (show != cv.show) put(R_REF_SHOW, fh.can_mcu ? show : show & 3U);
    cv.show = show;
    if (!((ctrl_now() ^ fh.ctrl_put) & (CTRL_CH1 | CTRL_CH2))) return;
    set_note();
    ctrl_put(ctrl_now());
}

static bool curve_wanted(void) {
    struct view v;
    if (!fh.mcu || fh.lines || (fh.seg.all && !fh.run)) return false;
    view_of(&v);
    return curved(&v);
}

// Each poll: the slots taken as the view needs them, once the references are out of them (refs_app.c has the MCU draw all
// four), and a picture of the newest record: 20 a second while running, one for each change while stopped
static void curve_poll(uint32_t now) {
    if (!fh.mcu && !cv.want) return;
    bool want = curve_wanted();
    if (want != cv.want) cv.have = 0, cv.stale = true, cv.at = now - CURVE_MS;
    cv.want = want;
    if (fh.cap.avg && fh.run) cv.stale = true;  // it goes on changing
    bool due = want && cv.stale && !cv.refs && !sc.paused && (!live() || fh.joined) && (!fh.run || now - cv.at >= CURVE_MS);
    if (due && (segs_run() || fh.rec.ok) && !(fpga_read(R_SHOT_ON) & 1U)) {
        cv.stale = false;  // a record may come meanwhile
        cv.at = now;
        if (!curve_draw()) cv.stale = true, cv.have = 0;  // lines until one succeeds, not a picture of before
    }
    curve_show();
}

SLOW static void curve_setup(void) {
    fh.can_mcu = false;
    if (!fh.can_sinc || cv.forced) {  // the images of the other models have it only for a trial
        put(R_REF_SHOW, REF_CURVE);
        fh.can_mcu = (fpga_read(R_REF_SHOW) & REF_CURVE) != 0;
        put(R_REF_SHOW, 0);
    }
    fh.mcu = cv.forced || (!fh.can_sinc && fh.can_mcu);
    cv.have = cv.show = 0;
}

// The references go back into the slots with the next frame's fill
SLOW static void fh_curve_force(bool on) {
    if (on == cv.forced) return;
    cv.forced = on;
    cv.again = cv.stops = cv.pictures = cv.ticks_max = 0;
    if (fh.off) return;
    cv.used = true;  // REF_SHOW is written: the references' side has to again
    put(R_REF_SHOW, 0);
    curve_setup();
    cv.want = false;
    curve_show();
    sinc_again();
}

SLOW static void fh_curve(struct scope_curve *c) {
    *c = (struct scope_curve){.forced = cv.forced, .mcu = fh.mcu, .colours = fh.can_mcu, .on = cv.show != 0, .pictures = cv.pictures,
                              .again = cv.again, .stops = cv.stops, .ticks = cv.ticks, .ticks_max = cv.ticks_max};
}

// Each column spans its points and the trace's value at both edges, between two points in proportion, as trace_cols.v:
// without the edges a view of under a sample a column was a staircase, every edge up to a sample late (2026-12-19).
static void screen_once(int ch, int8_t *dst, unsigned n) {
    struct view v;
    view_of(&v);
    if (curved(&v)) {
        struct places p;
        points_read(&v, ch, &p);
        screen_curve(&v, &p, ch, dst, n);
        return;
    }
    struct reader r;
    rd_begin(&r, &v.l, ch);
    if (v.l.roll && !stopped()) {  // no edges (the newest value has no next one), 20 samples a column or more
        for (unsigned c = 0; c < n / 2; c++) {
            int64_t lo = v.start256 * 256 + (int64_t)c * v.l.step, hi = lo + v.l.step;
            int8_t mx = -128, mn = 127;
            for (int64_t k = floor_div(lo + ONE_POINT - 1, ONE_POINT); k * ONE_POINT < hi; k++) {
                int8_t x = rd_value(&r, k);
                mx = x > mx ? x : mx;
                mn = x < mn ? x : mn;
            }
            dst[2 * c] = mx;
            dst[2 * c + 1] = mn;
        }
        return;
    }
    int vpp = v.l.peak ? 2 : 1;
    int64_t e = floor_div(v.start256, vpp) * 256, k = floor_div(e, ONE_POINT);
    uint32_t step = v.l.step / (uint32_t)vpp;
    int32_t p[2], q[2], edge[2] = {0, 0};  // points k and k + 1, the value at the last edge
    bool has_p = point_at(&r, k, p), has_q = point_at(&r, k + 1, q), has_edge = false;
    for (unsigned c = 0; c <= n / 2; c++, e += step) {  // pass 0 only finds column 0's left edge
        int32_t mx = has_edge ? edge[0] : INT32_MIN, mn = has_edge ? edge[1] : INT32_MAX;
        for (int64_t to = floor_div(e, ONE_POINT); k < to;) {
            k++;
            memcpy(p, q, sizeof p);
            has_p = has_q;
            has_q = point_at(&r, k + 1, q);
            if (!has_p) continue;
            mx = p[0] > mx ? p[0] : mx;
            mn = p[1] < mn ? p[1] : mn;
        }
        int32_t f = (int32_t)((uint64_t)e >> 8 & 0xFFU);
        has_edge = has_p && (f == 0 || has_q);
        for (int i = 0; has_edge && i < 2; i++) edge[i] = p[i] + (f ? (int32_t)floor_div((q[i] - p[i]) * f, 256) : 0);
        if (has_edge) {
            mx = edge[0] > mx ? edge[0] : mx;
            mn = edge[1] < mn ? edge[1] : mn;
        }
        if (c == 0) continue;
        dst[2 * c - 2] = mx < mn ? 0 : (int8_t)floor_div(mx, 256);
        dst[2 * c - 1] = mx < mn ? 0 : (int8_t)floor_div(mn, 256);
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
        if (segs_run()) {  // one begun stays the one read: its other pieces and channel come from it
            if (seg_whole()) {
                fh.seg.used = true;
                return true;
            }
            if (fh.seg.used || !seg_pick()) return false;
        } else if (!overtaken()) {
            break;
        }
    }
    return !segs_run();
}

// A record's values a second, which a Stop before a new setup's first record keeps: its own divider's (a fine
// timebase's isn't nominal), or with a set length the listed timebase's nominal
static double value_rate(const struct layout *l) {
    if (l->full || (l->num && timebase_is_fine(l->tb))) return 125e6 * (1U << l->lg) / clocks_per_value(l);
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
        .step = v.l.full || v.tb != v.l.tb ? (v.l.step < ONE_POINT ? 1U : (v.l.step + ONE_POINT / 2U) / ONE_POINT) : a.step,
        .col16 = v.l.step,
        .start16 = (v.start256 - (v.l.roll ? v.trig256 - len * 256 : 0)) * 256,
        .columns = 300,
        .rate_hz = value_rate(&v.l),
        .len = v.l.len,
        .roll = v.l.roll,
        .peak = v.l.peak,
        .trig = (double)v.trig256 / 256.0,  // exact: a delay puts it past float's 2^24
        .pre = (uint32_t)t,
        .post = (uint32_t)(len - t),
    };
    if (v.l.roll || !v.l.num) return;
    w->col_s = (double)timebase_ns(v.tb) / 25e9;
    w->trig_col = (double)(v.trig256 - v.start256) * (double)v.l.den / (double)v.l.num - 0.5;
}

// The marks where the view draws the trace: the trigger's x from its value, the map from the view's columns; rolling,
// stock's (no trigger: x of h, no map). A cursor's column is a 25th of the timebase shown.
static void fh_display(struct scope_display *d) {
    struct view v;
    view_of(&v);
    *d = (struct scope_display){.trig_x = -v.h, .s_per_col = (float)timebase_ns(v.tb) / 25e9f,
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

// n words from idx between two equal SEQ reads (MEAS_SEQ, or a counter's own SEQ at idx, which follows as w[n]): one set's
static bool meas_read(uint8_t idx, uint16_t *w, unsigned n, bool counter) {
    if (fh.off) return false;
    for (int k = 0; k < READ_TRIES; k++) {
        put(R_MEAS_IDX, idx);
        uint16_t seq = counter ? fpga_read(R_MEAS_DATA) : fpga_read(R_MEAS_SEQ);
        for (unsigned i = 0; i < n; i++) w[i] = fpga_read(R_MEAS_DATA);
        if (counter) w[n] = seq, put(R_MEAS_IDX, idx);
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

// How often each count occurs on screen: in the 600 points of the pass the other readings are of, whatever TRACE_CTRL says of
// a newer view; sums not counting 256 a sample have too few bits there, their 8000 values are read from the record
static bool counts_seen(int ch, const struct view *v, uint16_t h[256]) {
    if (v->l.hres && meas_unit(&v->l) != 256.0f) {
        if (segs_run() && !seg_held() && !seg_pick()) return false;
        memset(h, 0, 256 * sizeof h[0]);
        struct reader r;
        rd_begin(&r, &v->l, ch);
        int64_t k = floor_div(v->start256, 256), end = k + (int64_t)(((uint64_t)COLS * v->l.step) >> 16) + 1;
        for (k = k < r.from ? r.from : k; k < end && k < r.to; k++) h[rd_value(&r, k) + 128]++;
        return !r.raw || seg_whole();
    }
    for (int t = 0; t < READ_TRIES; t++) {
        memset(h, 0, 256 * sizeof h[0]);
        uint16_t seq = fpga_read(R_MEAS_SEQ);
        put(R_POINTS_IDX, ch == 2 ? 0x200U : 0U);
        for (unsigned c = 0; c < COLS; c++) {
            uint16_t w = fpga_read(R_POINTS_DATA);
            if (w != POINTS_NONE) h[(w >> 8) ^ 0x80U]++, h[(w & 0xFFU) ^ 0x80U]++;
        }
        if (fpga_read(R_MEAS_SEQ) == seq) return true;
    }
    return false;
}

// Top minus base (topbase.c), counts; a part of the trace without a clear level gives its extreme, the maximum or minimum read
static int amplitude(int ch, const struct scope_meas *m, const struct view *v) {
    int swing = m->max - m->min;
    uint16_t h[256];
    struct topbase t;
    if (swing < TOPBASE_MIN_SWING || !counts_seen(ch, v, h)) return swing;
    topbase(h, &t);
    int a = (int)((t.clear_top ? t.top : (float)m->max) - (t.clear_base ? t.base : (float)m->min) + 0.5f);
    return a < 0 ? 0 : a > swing ? swing : a;
}

// Max and min over the captures on screen, mean and RMS over the last one's points, as stock's: counts as sampled (they
// hold the record's position, which m->pos takes off), the RMS about the position; periods, widths and edges in points (in
// 2^j of them where a count passes 16 bits) at the matching rate; the frequency from the counter, held while stopped
static void fh_measure(int ch, struct scope_meas *m) {
    const struct chan *c = scope_chan(ch);
    struct view v;
    view_of(&v);
    int k = ch == 2 ? 1 : 0, pos = scope_priv_rec_pos(c);
    *m = (struct scope_meas){.on = c->on, .pos = (int16_t)pos, .values = SCOPE_SCREEN_POINTS, .max = (int16_t)pos, .min = (int16_t)pos};
    m->mv = scope_priv_range_mv(scope_priv_rec_range(c)) * c->probe;
    if (!v.l.num) return;  // no format: nothing measured
    if (segs_stored()) seg_wait();
    uint16_t ctr[6];
    if (sc.running && !sc.paused && meas_read((uint8_t)(MEAS_CTR + 8 * k), ctr, 5, true)) {
        if (ctr[5] != fh.held_seq[k]) {  // another gate than the last one read
            fh.before_edges[k] = fh.held_edges[k];
            fh.before_clocks[k] = fh.held_clocks[k];
            fh.held_seq[k] = ctr[5];
            fh.held_len[k] = gate_clocks(u32_of(ctr + 2));
        }
        fh.held_edges[k] = u32_of(ctr);
        fh.held_clocks[k] = u32_of(ctr + 2) | (ctr[4] ? 0x80000000U : 0U);  // past 32 bits: oscfmt gives none
    }
    m->gate_cycles = fh.held_edges[k];
    m->gate_ticks = fh.held_clocks[k];
    m->gate_len = fh.held_len[k];
    m->before_cycles = fh.before_edges[k];
    m->before_ticks = fh.before_clocks[k];
    m->fold_hz = fh.ls ? 62.5e6f : 0;  // the others' record is no faster than the counter, or twice (no such test)
    uint16_t w[MEAS_WORDS];
    uint32_t n = 0;
    bool noted;
    do {  // once more if the view set came on the screen meanwhile
        noted = set_note();
        n = meas_read((uint8_t)(32 * k), w, MEAS_WORDS, false) ? u32_of(w + 8) : 0;
    } while (!noted && set_note());
    float value_hz = (float)value_rate(&v.l) / (v.l.peak ? 2.0f : 1.0f);  // a peak point is a pair of values
    float point_hz = fh.set_curve ? CURVE_VALUES * 25e9f / (float)fh.set_curve : value_hz;
    m->rate_hz = (double)point_hz;  // float's 7 digits: the readings show 4 or 5
    m->avg_sum = 600 * pos;
    if (!n) return;  // no points in view (or CH2 in a one-channel record): 0 V, no edges
    float u = meas_unit(&v.l);
    m->max = counts_of((int16_t)w[0], u);
    m->min = counts_of((int16_t)w[1], u);
    int32_t span = m->max - m->min;
    m->swing = (uint16_t)(span < 0 ? 0 : span);
    int amp = amplitude(ch, m, &v);  // the last capture's too
    m->vamp = (uint16_t)(amp > 255 ? 255 : amp);
    if (fh.can_extremes) {  // as the screen: it shows every capture's rows joined, the rest is the last one's
        m->max = counts_of((int16_t)w[MEAS_FMAX], u);
        m->min = counts_of((int16_t)w[MEAS_FMAX + 1U], u);
    }
    float pts2 = 2.0f * (float)n;
    float mean = (float)s48_of(w + 2) / pts2 / u, p = (float)pos;
    float square = (float)u48_of(w + 5) / pts2 / (u * u) - p * (2.0f * mean - p);  // about the position
    m->avg_sum = (int32_t)(mean * 600.0f);
    m->rms_sum = square > 0 ? (int32_t)(square * 600.0f) : 0;
    unsigned j = 0;
    while ((n >> j) > 32767U) j++;
    float rate = point_hz / (float)(1U << j);
    m->rate_hz = (double)rate;
    m->points = n >> j;
    // Edges as screenfreq.c takes the screen's: a swing of SF_MIN_SWING, a period of 2 points at least (the halves'
    // mismatch can cross the level a few times at one crossing; of the curve, two samples'), on the screen 4.5 (pairs 8)
    // to 150 columns
    uint32_t periods = w[10] >= 2 ? w[10] - 1U : 0U, pspan = (uint32_t)(uint16_t)(w[12] - w[11]) >> j;
    if (periods && span >= SF_MIN_SWING && (float)pspan >= 2.0f * point_hz / value_hz * (float)periods) {
        m->periods = (int16_t)(periods > 32767U ? 32767U : periods);
        m->span = (int16_t)pspan;
        m->ctr_reads = m->ctr_group = 1;  // one set, consistent in itself
        float cols = (float)pspan / (float)periods * (float)(1U << j);
        cols = fh.set_curve ? cols / CURVE_VALUES : cols * 65536.0f * (v.l.peak ? 2.0f : 1.0f) / (float)v.l.step;
        if (periods >= 2 && cols >= (v.l.peak ? SF_MIN_COLS_PAIRS : SF_MIN_COLS) && cols <= SF_MAX_COLS)
            m->scr_hz = (double)(rate * (float)periods / (float)pspan);
    }
    if (span < SF_MIN_SWING) return;  // no edges in a flat trace: no widths or edge times either, as no period
    width_pair(w + 13, j, &m->pw_sum, &m->pw_n);
    width_pair(w + 16, j, &m->nw_sum, &m->nw_n);
    width_pair(w + 19, j, &m->rt_sum, &m->rt_n);
    width_pair(w + 22, j, &m->ft_sum, &m->ft_n);
}

// CH1's maximum and minimum of the picture on screen, screen counts as stock's 62 and 63; 0 without points
static void meas_poll(struct scope_hw_status *st) {
    uint16_t w[2];
    if (!meas_read(fh.can_extremes ? MEAS_FMAX : 0U, w, 2, false) || (int16_t)w[0] < (int16_t)w[1]) return;
    struct view v;
    view_of(&v);
    float u = meas_unit(&v.l);
    st->max = counts_of((int16_t)w[0], u);
    st->min = counts_of((int16_t)w[1], u);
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

static void fh_ref_show(unsigned mask) {
    put(R_REF_SHOW, (uint16_t)(mask & 3U));
    cv.refs = (uint8_t)(mask & 3U);
}
// None under another map's, nor while the MCU's curve has them and until fh_ref_left said that what they held is forgotten
static unsigned fh_ref_slots(void) { return fh.off || cv.want || cv.used ? 0U : REF_SLOTS; }
static void fh_ref_left(void) {
    if (cv.refs && !fh.off) put(R_REF_SHOW, 0);  // the curve's first picture may be long in coming
    cv.refs = 0;
    cv.used = false;
}

// ---- boot ----

// UNLOCK carries the map's version: a gateware of another stays locked, its hardware groups shut
SLOW static void fh_init(void) {
    bool peak = fh.peak, hres = fh.hres, avg = fh.avg, persist = fh.persist, lines = fh.lines, thin = fh.thin;
    uint8_t avg_log2 = fh.avg_log2, segs = fh.segs;
    uint32_t depth = fh.depth;
    bool down = fh.down, away = fh.away;
    memset(&fh, 0, sizeof fh);  // a reloaded gateware holds no record and runs nothing
    fh.away = away;
    fh.used_at = board_millis();
    fh.peak = peak;  // scope.c's settings stand
    fh.hres = hres;
    fh.avg = avg;
    fh.avg_log2 = avg_log2;
    fh.persist = persist;
    fh.lines = lines;
    fh.thin = thin;
    fh.depth = depth;
    fh.ref_idx = 0xFFFFU;  // a core-only reset may find REF_IDX anywhere
    uint16_t version = fpga_read(R_VERSION), have = fpga_read(SCOPE_HW_FEATURES);
    fh.ls = (have & SCOPE_HW_F_LS) != 0;
    bool kin = fh.ls == sc.ls && (!fh.ls || scope_hw_read_ours());  // the HDS2202S comes here under any image
    fh.off = version != MAP_VERSION || BENCH_LOCKED || !kin;
    cv.want = cv.used = false;  // the gateware shows no slot: refs_app.c loads them anew
    cv.refs = 0;
    if (fh.off) {
        adc_ls_forget();
        fh.down = down;  // the clock lost again meanwhile: not up yet, so gwfault.c goes on
        if (!kin) log_printf("the FPGA has no gateware of ours for this board: features %04X, HDS2202S's or HDS2102's board %u", have, sc.ls);
        log_printf("FreeHDS gateware map %u, this build drives %u: left locked, nothing written", version,
                   MAP_VERSION);
        return;
    }
    put(R_UNLOCK, (uint16_t)(0x5A00U | MAP_VERSION));
    put(R_OPEN, (uint16_t)(((fpga_read(R_OPEN) & OPEN_GEN) | OPEN_OURS) & GROUPS));
    put(R_ADC_DATA, 0);  // two's complement (docs/gateware-tracing.md)
    if (fh.ls) {
        adc_ls_start();
    } else {
        put(R_ADC_CLOCK, 0);  // half B's lateness (bit 1) is taken only with the clocks off: a core reset may leave them on
        put(R_ADC_PHASE, FH_ADC_PHASE);
        fh.clock = 0;
        adc_clock(false);
    }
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
    fh.gate = fh.gate_was = fpga_read(R_FREQ_GATE);  // 100 ms of its own, or the last one written where the MCU alone started
    fh.can_repeat = (have & SCOPE_HW_F_REPEAT) != 0;
    fh.can_extremes = (have & SCOPE_HW_F_EXTREMES) != 0;
    fh.can_persist = (have & SCOPE_HW_F_PERSIST) != 0;
    fh.can_sinc = (have & SCOPE_HW_F_INTERP) != 0;
    curve_setup();
    fh.can_thin = (have & SCOPE_HW_F_THIN) != 0;  // the HDS2202S's image has it without the curve
    fh.can_trgout = (have & SCOPE_HW_F_TRGOUT) != 0;
    sc.trig.gen = sc.trig.gen && fh.can_trgout;
    fh.can_serial = (have & SCOPE_HW_F_SERIAL) != 0;
    fh.can_i2c = (have & SCOPE_HW_F_I2C) != 0;
    if ((sc.trig.kind == SCOPE_TK_SERIAL && !fh.can_serial) || (sc.trig.kind == SCOPE_TK_I2C && !fh.can_i2c)) sc.trig.kind = SCOPE_TK_EDGE;
    fh.can_cic2 = (have & SCOPE_HW_F_CIC2) != 0;
    fh.hres = fh.hres && (!fh.ls || fh.can_cic2);  // on the HDS2202S they come together
    fh.can_average = (have & SCOPE_HW_F_AVERAGE) != 0;
    fh.avg = fh.avg && fh.can_average;
    fh.can_segment = (have & SCOPE_HW_F_SEGMENTS) != 0;
    fh.segs = fh.can_segment ? segs : 0U;
    if (fh.can_persist) put(R_TRACE_PERSIST, 0);  // a core-only reset may find it on
    fh.records = fpga_read(R_ACQ_RECORDS);
    fh.run = true;
    scope_priv_setup(3);
    log_printf("FreeHDS gateware: version %u, build %04X%04X, unlocked %u, open %02X", version, fpga_read(0x07),
               fpga_read(0x06), fpga_read(R_UNLOCK), fpga_read(R_OPEN));
    uint16_t used = fh.ls ? SCOPE_HW_FEATURES_LS : SCOPE_HW_FEATURES_USED;
    if ((have & used) != used)
        log_printf("FreeHDS gateware: an older image than this build expects, features %04X", have);
    if (fh.ls && !fh.can_mcu) log_printf("FreeHDS gateware: this image can't show the MCU's sin(x)/x curve: straight lines");
}

// The stored settings are in: FE_ATT once, naming only a channel whose line differs from the lines found at boot
static void fh_settled(void) {
    if (fh.off) return;
    fh.att_hold = false;
    fe_att();
}

// The registers are ours while the IDs answer and STATUS reads locked and unlocked, nothing else: two different values
// that a bus nobody drives, keeping its last one, can't give. A lost lock or a reset leaves the gateware locked.
static enum scope_fpga_state fh_fpga(void) {
    if (fh.off && !fh.down) return SCOPE_FPGA_OK;  // another map's, or the rescue build: nothing of ours in it
    if (fpga_read(SCOPE_HW_ID0) == SCOPE_HW_ID0_IS && fpga_read(R_STATUS) == 3U) return SCOPE_FPGA_OK;
    if (scope_hw_read_ours()) return SCOPE_FPGA_RESET;
    return fpga_read(FPGA_READY) == 1U && fpga_read(SCOPE_HW_ID0) != SCOPE_HW_ID0_IS ? SCOPE_FPGA_OTHER : SCOPE_FPGA_WAIT;
}

static void fh_down(void) {
    fh.off = fh.down = true;
    adc_ls_forget();
    fh.rec.ok = false;
    fh.started = fh.drawing = fh.stop_pending = fh.att_wait = false;
}

// Both steps go through every range, so need the ADC's, the front end's and the attenuators' groups; the image step
// the generator's too (selfcal_hw.c). The HDS2202S's ADC sending its test pattern would pass for a quiet input, and wires
// read wrong under the bench's delays, which nothing has looked at, for an offset
SLOW static bool fh_selfcal(void) {
    return !fh.off && (GROUPS & 0x0EU) == 0x0EU && !(fh.ls && (adc_ls_pattern_on() || adc_ls_delays_on()));
}
static bool fh_can_hires(void) { return !fh.ls || fh.can_cic2; }

// A record begun after a setup is in by: its time (the delay's too) and an eighth, Auto's own trigger's wait, 5 ms
static uint32_t fh_fresh_ms(void) {
    const struct layout *l = &fh.cap;
    if (l->roll || !l->num) return 0;
    float values = (float)l->len + (float)fh.delay * (float)l->uv / (float)l->uw;
    uint32_t wait = sc.trig.sweep == SCOPE_SWEEP_AUTO ? fh.wait_ms : 0U;
    uint32_t adc = !fh.ls ? 0U : adc_ls_state() == ADC_LS_ON ? 10U : 1000U;  // for a gain's words; for its start
    return (uint32_t)(values_ms(l, values) * 1.125f) + wait + 5U + adc;
}

static uint32_t fh_whole_depth(bool running) {
    struct layout l;
    layout_of(sc.tb, &l);
    return whole_len(&l, running);
}

// Stopped, the stored record's length; else the next capture's
static uint32_t fh_depth(void) {
    if (!fh.run && fh.rec.ok) return fh.rec.l.len;
    struct layout l;
    layout_of(sc.tb, &l);
    return l.len;
}

static int32_t h_sat(int64_t h) { return (int32_t)(h > H_MAX ? H_MAX : h < -H_MAX ? -H_MAX : h); }

// Panning, at the timebase shown: the screen's centre stays on the stored record; a roll's screen ends at its newest
// value, as past it the ring's oldest follow, and starts no further back than the ring
static void pan_limits(int32_t *lo, int32_t *hi) {
    struct view v;
    view_of(&v);
    int64_t num = (int64_t)v.l.num, den = v.l.den, end = (int64_t)v.l.len * 256;
    if (!v.l.roll) {
        *lo = h_sat(-floor_div(v.trig256 * den, num));
        *hi = h_sat(floor_div((end - v.trig256) * den, num));
        return;
    }
    int64_t back = roll_back(&fh.rec.l), ring = (int64_t)full_len(&v.l) * 256;
    int64_t h = floor_div(2 * back * den - 303 * num, 2 * num);
    *hi = h_sat(h);
    if (fh.rec.count >= RING_WORDS) h = -floor_div(2 * (ring - back) * den - 297 * num, 2 * num);
    else h = -floor_div((v.trig256 - back) * den, num);
    *lo = h_sat(h) < *hi ? h_sat(h) : *hi;
}

// The position's limits in columns. Running: half a record right of the centre to stock's 5 M samples of delay at the
// timebase's own rate, or ACQ_DELAY's 24 bits
static void fh_hlimits(bool pan, int32_t h_cap, int32_t *lo, int32_t *hi) {
    (void)h_cap;
    if (pan && fh.rec.ok && fh.rec.l.num) {
        pan_limits(lo, hi);
        return;
    }
    struct layout l;
    layout_of(sc.tb, &l);
    float col = (float)l.num / (float)l.den / 256.0f, half = (float)(l.len / 2U);  // values a column
    int32_t any;
    timebase_hlimits(l.tb, l.one, TIMEBASE_DEPTH, &any, hi);
    int32_t reach = (int32_t)(((float)(DELAY_MAX - 1U) * (float)l.uv / (float)l.uw + half) / col);
    *lo = -(int32_t)(half / col);
    *hi = *hi < reach ? *hi : reach;
}

static bool fh_zooms(unsigned tb) {
    struct view v;
    view_of(&v);
    return fh.rec.ok && v.l.num && (tb == fh.rec.l.tb || draws(&fh.rec.l, v.trig256, tb));
}

static double fh_rate_hz(unsigned tb) {
    struct layout l;
    layout_of(tb, &l);
    return value_rate(&l);
}

static uint32_t fh_trig_step_ns(void) {
    struct layout l;
    layout_of(sc.tb, &l);
    return l.ilv ? 4U : 8U;  // the trigger compares every sample: 125 MS/s a lane, 250 interleaved
}

static void fh_shown(unsigned *tb, bool *one) {
    if (!fh.rec.ok || fh.rec.l.roll || !fh.rec.l.num) return;
    *tb = fh.rec.l.tb;
    *one = fh.rec.l.one;
}

const struct scope_hw scope_hw_fh = {
    .depth = fh_depth,
    .whole_depth = fh_whole_depth,
    .hlimits = fh_hlimits,
    .rate_hz = fh_rate_hz,
    .trig_step_ns = fh_trig_step_ns,
    .zooms = fh_zooms,
    .depth_max = DEPTH_MAX,
    .fine = true,
    .autoset = true,   // measure() reads the gateware's set since step 5 (docs/gateware-firmware.md)
    .selfcal = fh_selfcal,
    .own_trims = true,
    .trig_kinds = true,
    .init = fh_init,
    .poll = fh_poll,
    .relay_poll = fh_relay_poll,
    .relay_release = fh_relay_release,
    .channel = fh_channel,
    .rescale = fh_rescale,
    .position = fh_position,
    .ch2 = fh_ch2,
    .input = fh_lines,
    .bwl = fh_lines,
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
    .can_hires = fh_can_hires,
    .can_average = fh_can_average,
    .trgout = &trgout,
    .can_serial = fh_can_serial,
    .can_i2c = fh_can_i2c,
    .average = fh_average,
    .reads_on = fh_reads_on,
    .seg = &segments,
    .can_persist = fh_can_persist,
    .persist = fh_persist,
    .can_sinc = fh_can_sinc,
    .sinc = fh_sinc,
    .can_thin = fh_can_thin,
    .thin = fh_thin,
    .clear = fh_clear,
    .set_depth = fh_set_depth,
    .capture = fh_capture,
    .layers = fh_layers,
    .view = fh_view,
    .window = fh_window,
    .display = fh_display,
    .shown = fh_shown,
    .gen_group = fh_gen_group,
    .settled = fh_settled,
    .fpga = fh_fpga,
    .down = fh_down,
    .away = fh_away,
    .adc_fault = fh_adc_fault,
    .fresh_ms = fh_fresh_ms,
    .measure = fh_measure,
    .screen = fh_screen,
    .ref_slots = fh_ref_slots,
    .ref_column = fh_ref_column,
    .ref_show = fh_ref_show,
    .ref_left = fh_ref_left,
    .curve_force = fh_curve_force,
    .curve = fh_curve,
    .record = fh_record,
    .wait_stop = fh_wait_stop,
    .trace = fh_trace,
};
