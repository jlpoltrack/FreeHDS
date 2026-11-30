#include "autoset.h"

#include "log.h"
#include "oscfmt.h"
#include "scope.h"
#include "scope_keys.h"
#include "ui/menu_scope.h"
#include "ui/widgets.h"

#define MIN_PP_COUNTS 3     // less swing than this (0.12 div) is no signal
#define SETTLE_MIN_MS 300U  // after a change: at least this, or the window's time twice over, at most 2.5 s
#define SETTLE_MAX_MS 2500U
#define SETTLE_WINDOWS 2.2
#define KEEP_SCORE 1.15     // the current timebase stays if it is within 15 % of the best one's fit

// Timebases to try, in this order, while no frequency can be measured: 1 ms, 100 us, 10 ms, 10 us, 100 ms, 1 us
static const uint8_t ladder[] = {16, 13, 19, 10, 22, 7};

struct sig {
    bool on, valid, clipped, has_hz;
    double pp, maxabs, hi, lo, hz;
    int probe;
};

static struct {
    bool active;
    uint8_t round, ladder;
    uint32_t round_start, ready_at, start;
    int progress;
    struct {
        uint8_t tb, range[2];
        enum scope_sweep sweep;
        bool running;
    } was;
} st;

static double dabs(double v) { return v < 0 ? -v : v; }

int autoset_pick_range(double pp_v, double maxabs_v, int probe) {
    double need = pp_v / AUTOSET_FILL_DIV, ext = maxabs_v / AUTOSET_EXTREME_DIV;
    if (ext > need) need = ext;
    int top = 0;
    for (int r = 0; r < (int)scope_range_count(); r++) {
        if (!scope_range_settable(r)) continue;
        top = r;
        if (scope_range_mv(r) * (double)probe / 1000.0 >= need) return r;
    }
    return top;
}

static double fit(unsigned i, double ideal_s) {  // 1 for a perfect timebase, larger the further off (a ratio)
    double r = (double)scope_timebase_ns(i) * 1e-9 / ideal_s;
    return r > 1 ? r : 1 / r;
}

unsigned autoset_pick_timebase(double hz, unsigned cur) {
    double ideal = AUTOSET_PERIODS / (12.0 * hz);
    unsigned best = 0;
    for (unsigned i = 1; i < scope_timebase_count(); i++) {
        if (fit(i, ideal) < fit(best, ideal)) best = i;
    }
    return cur < scope_timebase_count() && fit(cur, ideal) <= fit(best, ideal) * KEEP_SCORE ? cur : best;
}

static uint32_t settle_ms(void) {
    double ms = 12.0 * (double)scope_timebase_ns(scope_timebase_applied()) * 1e-6 * SETTLE_WINDOWS;
    return ms < SETTLE_MIN_MS ? SETTLE_MIN_MS : ms > SETTLE_MAX_MS ? SETTLE_MAX_MS : (uint32_t)ms;
}

static void read_sig(int ch, struct sig *s) {
    struct scope_meas m;
    struct scope_channel c;
    double hi, lo, hz;
    char f1, f2, f3;
    scope_measure(ch, &m);
    scope_channel(ch, &c);
    *s = (struct sig){.on = m.on, .probe = c.probe};
    if (!m.on || !oscfmt_measure_value(OSCFMT_MAX, &m, &hi, &f1) || !oscfmt_measure_value(OSCFMT_MIN, &m, &lo, &f2)) return;
    s->hi = hi;
    s->lo = lo;
    s->pp = hi - lo;
    s->maxabs = dabs(hi) > dabs(lo) ? dabs(hi) : dabs(lo);
    s->clipped = f1 || f2;
    s->valid = m.max - m.min >= MIN_PP_COUNTS;
    s->has_hz = s->valid && oscfmt_measure_value(OSCFMT_FREQ, &m, &hz, &f3);
    if (s->has_hz) s->hz = hz;
}

static void restore(void) {
    struct scope_info si;
    scope_info(&si);
    if (si.timebase != st.was.tb) scope_set_timebase(st.was.tb);
    for (int ch = 1; ch <= 2; ch++) {
        struct scope_channel c;
        scope_channel(ch, &c);
        if (c.on && c.range != st.was.range[ch - 1]) scope_set_range_ch(ch, st.was.range[ch - 1]);
    }
    scope_set_sweep(st.was.sweep);
    if (!st.was.running) scope_run(false);
}

void autoset_start(uint32_t now) {
    struct scope_info si;
    struct scope_trigger t;
    scope_info(&si);
    scope_trigger(&t);
    st.was.tb = si.timebase;
    st.was.running = si.running;
    st.was.sweep = t.sweep;
    for (int ch = 1; ch <= 2; ch++) {
        struct scope_channel c;
        scope_channel(ch, &c);
        st.was.range[ch - 1] = c.range;
    }
    scope_set_sweep(SCOPE_SWEEP_AUTO);  // also runs: a Normal or Single sweep without a trigger measures nothing
    st.active = true;
    st.round = st.ladder = 0;
    st.start = st.round_start = now;
    st.ready_at = now + settle_ms();
    st.progress = 0;
    log_printf("auto setup: start, timebase %u", st.was.tb);
}

void autoset_cancel(void) {
    if (!st.active) return;
    st.active = false;
    restore();
    log_printf("auto setup: cancelled");
}

bool autoset_active(void) { return st.active; }
int autoset_progress(void) { return st.progress; }

static void cat(char *t, size_t n, const char *a, const char *b, const char *c) {
    size_t o = 0;
    const char *p[3] = {a, b, c};
    for (int i = 0; i < 3; i++) {
        for (const char *s = p[i]; s && *s && o + 1 < n; s++) t[o++] = *s;
    }
    t[o] = 0;
}

// The measured signal decides: the larger channel is the trigger source, its middle the level (AC: 0)
static void finish(const struct sig sg[2], int lead, char *toast, size_t n) {
    struct scope_trigger tr;
    struct scope_channel c;
    scope_trigger(&tr);
    scope_set_source(lead);
    double mid = tr.ac ? 0 : (sg[lead - 1].hi + sg[lead - 1].lo) / 2 * 1000;
    scope_set_trigger_mv((int)(mid < 0 ? mid - 0.5 : mid + 0.5));
    scope_set_hoff(0);
    st.active = false;
    scope_channel(lead, &c);
    struct scope_info si;
    scope_info(&si);
    char ch[5] = {'C', 'H', (char)('0' + lead), ' ', 0}, f[16] = "";
    char head[24];
    cat(head, sizeof head, "Auto ", ch, sk_vdiv_name(&c));
    if (sg[lead - 1].has_hz) {
        f[0] = ' ';
        ui_fmt_si_short(f + 1, sg[lead - 1].hz, "Hz");
    }
    char mid2[12];
    cat(mid2, sizeof mid2, " ", ui_timebase_names[si.timebase], 0);
    char tail[28];
    cat(tail, sizeof tail, mid2, f, 0);
    cat(toast, n, head, tail, 0);
    log_printf("auto setup: done after %u rounds, CH%d, timebase %u", st.round + 1U, lead, si.timebase);
}

static int step_ranges(const struct sig sg[2]) {  // returns the number of V/div changes
    int changed = 0;
    for (int ch = 1; ch <= 2; ch++) {
        const struct sig *s = &sg[ch - 1];
        struct scope_channel c;
        scope_channel(ch, &c);
        if (!s->on || !s->valid) continue;
        int want = autoset_pick_range(s->pp, s->maxabs, s->probe);
        if (s->clipped && want <= c.range) want = c.range + 1;  // the extremes are only lower bounds
        if (want > c.range && !scope_range_settable(want)) continue;
        if (want != c.range && scope_range_settable(want)) {
            scope_set_range_ch(ch, want);
            changed++;
        }
    }
    return changed;
}

// Timebase: from the lead channel's frequency; none measurable: the next one of the ladder
static bool step_timebase(const struct sig *lead) {
    struct scope_info si;
    scope_info(&si);
    if (lead->has_hz) {
        unsigned want = autoset_pick_timebase(lead->hz, si.timebase);
        if (want != si.timebase) {
            scope_set_timebase(want);
            return true;
        }
        return false;
    }
    while (st.ladder < sizeof ladder) {
        unsigned tb = ladder[st.ladder++];
        if (tb != si.timebase) {
            scope_set_timebase(tb);
            return true;
        }
    }
    if (si.timebase != st.was.tb) {  // nothing found: back to where it was
        scope_set_timebase(st.was.tb);
        return true;
    }
    return false;
}

bool autoset_poll(uint32_t now, char *toast, size_t n) {
    toast[0] = 0;
    if (!st.active) return false;
    if ((int32_t)(now - st.ready_at) < 0) {
        uint32_t span = st.ready_at - st.round_start;
        int frac = span ? (int)((now - st.round_start) * 1000U / span) : 1000;
        int p = ((int)st.round * 1000 + frac) / 4;  // about three rounds are the usual
        st.progress = p > 950 ? 950 : p;
        return false;
    }
    struct sig sg[2];
    read_sig(1, &sg[0]);
    read_sig(2, &sg[1]);
    int lead = 0;
    for (int i = 0; i < 2; i++) {
        if (sg[i].valid && (!lead || sg[i].pp > sg[lead - 1].pp)) lead = i + 1;
    }
    if (!lead) {
        st.active = false;
        restore();
        cat(toast, n, "Auto Setup: no signal", 0, 0);
        log_printf("auto setup: no signal");
        return true;
    }
    bool changed = step_ranges(sg) > 0;
    changed |= step_timebase(&sg[lead - 1]);
    bool last = st.round + 1U >= AUTOSET_ROUNDS || now - st.start >= AUTOSET_TIMEOUT_MS;
    if (changed && !last) {
        st.round++;
        st.round_start = now;
        st.ready_at = now + settle_ms();
        return false;
    }
    finish(sg, lead, toast, n);
    return true;
}
