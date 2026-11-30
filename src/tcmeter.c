#include "tcmeter.h"

#include <string.h>

#include "battery.h"

static struct tcmeter_cfg cfg;  // zero: K, MCU junction, 25.0 fixed, no offset, normal view
static double mcu_counts = -1;
static bool run, cj_latched, changed;
static double y_mv, cj_latch;  // the filtered voltage; the junction temperature a high-resolution run started with
static uint32_t last_ms;
// Normal view: the last two conversions (frames that differ from the one before), and when a value was last given
static double conv_a, conv_b;
static int conv_n, last_count = -1;
static bool last_neg, have_out;
static uint32_t out_ms, change_ms;
// The sensor's smoothed counts
static double mcu_y;
static bool mcu_run;
static uint32_t mcu_ms;
static enum tc_status status;

static int round_i(double x) { return (int)(x + (x < 0 ? -0.5 : 0.5)); }
static double absd(double x) { return x < 0 ? -x : x; }

const struct tcmeter_cfg *tcmeter_cfg(void) { return &cfg; }

bool tcmeter_cfg_valid(const struct tcmeter_cfg *c) {
    return c->type < TC_TYPES && c->cj_source <= TC_CJ_FIXED && c->hires <= 1 && c->unit <= 1 &&
           c->mcu_offset_c100 >= -5000 && c->mcu_offset_c100 <= 5000 && c->cj_fixed_d10 >= -750 &&
           c->cj_fixed_d10 <= 750;
}

void tcmeter_restart(void) {
    run = cj_latched = have_out = false;
    conv_n = 0;
    last_count = -1;
    status = TC_OK;
}

static void touched(void) {
    tcmeter_restart();
    changed = true;
}

void tcmeter_set_cfg(const struct tcmeter_cfg *c) {
    if (memcmp(c, &cfg, sizeof cfg) == 0) return;
    cfg = *c;
    touched();
}

bool tcmeter_take_changed(void) {
    bool c = changed;
    changed = false;
    return c;
}

bool tcmeter_set_type(int type) {
    if (type < 0 || type >= TC_TYPES) return false;
    if (cfg.type != type) {
        cfg.type = (uint8_t)type;
        touched();
    }
    return true;
}

bool tcmeter_set_cj_source(int source) {
    if (source < 0 || source > TC_CJ_FIXED) return false;
    if (cfg.cj_source != source) {
        cfg.cj_source = (uint8_t)source;
        touched();
    }
    return true;
}

bool tcmeter_set_cj_fixed(double c) {
    if (!(c >= TCMETER_CJ_MIN_C && c <= TCMETER_CJ_MAX_C)) return false;  // NaN fails too
    int16_t d = (int16_t)round_i((c - TCMETER_FIXED_BASE_C) * 10);
    if (cfg.cj_fixed_d10 != d) {
        cfg.cj_fixed_d10 = d;
        touched();
    }
    return true;
}

bool tcmeter_set_unit(int fahrenheit) {
    if (fahrenheit < 0 || fahrenheit > 1) return false;
    if (cfg.unit != fahrenheit) {
        cfg.unit = (uint8_t)fahrenheit;
        touched();
    }
    return true;
}

double tcmeter_to_unit(double c) { return cfg.unit ? c * 1.8 + 32.0 : c; }
double tcmeter_from_unit(double v) { return cfg.unit ? (v - 32.0) / 1.8 : v; }
double tcmeter_delta_to_unit(double dc) { return cfg.unit ? dc * 1.8 : dc; }

bool tcmeter_set_hires(bool on) {
    if (cfg.hires != on) {
        cfg.hires = on;
        touched();
    }
    return true;
}

bool tcmeter_set_mcu_offset(double c) {
    if (!(c >= -TCMETER_OFFSET_MAX_C && c <= TCMETER_OFFSET_MAX_C)) return false;
    int16_t o = (int16_t)round_i(c * 100);
    if (cfg.mcu_offset_c100 != o) {
        cfg.mcu_offset_c100 = o;
        touched();
    }
    return true;
}

double tcmeter_cj_fixed(void) { return TCMETER_FIXED_BASE_C + cfg.cj_fixed_d10 / 10.0; }
double tcmeter_mcu_offset(void) { return cfg.mcu_offset_c100 / 100.0; }

// Called every pass (a millisecond): the filter steps 10 times a second, the average itself changes every 0.3 s
void tcmeter_set_mcu(double counts, uint32_t now_ms) {
    mcu_counts = counts;
    if (!battery_temp_plausible(counts)) {
        mcu_run = false;
        return;
    }
    uint32_t dt = now_ms - mcu_ms;
    if (mcu_run && dt < 100U) return;
    if (!mcu_run || dt > 5U * TCMETER_CJ_TAU_MS) mcu_y = counts;
    else mcu_y += (1.0 - tc_exp(-(double)dt / TCMETER_CJ_TAU_MS)) * (counts - mcu_y);
    mcu_run = true;
    mcu_ms = now_ms;
}

double tcmeter_mcu_counts(void) { return mcu_counts; }

bool tcmeter_mcu_c(double *c) {
    if (!mcu_run) return false;
    *c = battery_temp_counts_to_c(mcu_y) + tcmeter_mcu_offset();
    return true;
}

// A junction outside the range the fixed value may take gives no reading, as no value rather than a wrong one
static bool live_cj(double *c) {
    if (cfg.cj_source == TC_CJ_FIXED) {
        *c = tcmeter_cj_fixed();
        return true;
    }
    return tcmeter_mcu_c(c) && *c >= TCMETER_CJ_MIN_C && *c <= TCMETER_CJ_MAX_C;
}

bool tcmeter_cj_c(double *c) {
    if (cfg.hires && cj_latched) {
        *c = cj_latch;
        return true;
    }
    return live_cj(c);
}

// High resolution holds the junction at its value when the run began, so the sensor's own warming (the MCU heats
// by a degree or two after power-up) cannot show as a trend; the normal view follows it.
static bool frame_cj(double *c) {
    if (cfg.hires && !cj_latched) {
        if (!live_cj(&cj_latch)) return false;
        cj_latched = true;
    }
    return tcmeter_cj_c(c);
}

enum tc_status tcmeter_status(void) { return status; }

const char *tcmeter_status_text(enum tc_status s) {
    switch (s) {
        case TC_OL: return "OVER RANGE";
        case TC_CURVE: return "LIMIT";
        case TC_RANGE: return "NOT 200mV";
        case TC_NO_CJ: return "NO CJ";
        default: return "";
    }
}

static void overload(struct meter_decoded *out) {
    out->ol = true;
    out->value = 0;
    memcpy(out->text, "OL", 3);
}

bool tcmeter_convert(const struct meter_decoded *d, uint32_t now_ms, struct meter_decoded *out) {
    if (d->func != METER_DCMV) return false;  // another function's frame, as U15 switches
    *out = *d;
    out->func = METER_TEMP;
    out->unit = cfg.unit ? "F" : "C";
    out->scale = 1;
    out->range_label = "";
    out->autorange = false;
    out->negative = false;
    out->decimals = cfg.hires ? 2 : 1;
    if (d->chip_flag) {  // U15's own relative mode: a difference, not a reading
        out->valid = false;
        return true;
    }
    if (d->unit[0] != 'm' || d->decimals != 2) {  // 200 mV range: 20,000 counts of 0.01 mV
        status = TC_RANGE;
        out->valid = false;
        return true;
    }
    if (d->ol) {
        status = TC_OL;
        run = have_out = false;  // no filter state across an over-range: the next reading is shown at once
        conv_n = 0;
        last_count = -1;
        overload(out);
        return true;
    }
    double cj, mv = d->value * 1e3;
    if (!frame_cj(&cj)) {
        status = TC_NO_CJ;
        out->valid = false;
        return true;
    }
    if (!cfg.hires) {  // the mean of U15's last two conversions, once a second
        bool neg = d->negative;
        if (d->count != last_count || neg != last_neg || conv_n == 0) {
            conv_b = conv_a;
            conv_a = mv;
            if (conv_n < 2) conv_n++;
            last_count = d->count;
            last_neg = neg;
            change_ms = now_ms;
        }
        // U15 converts about every 520 ms: a value unchanged for 1.1 s was converted at least twice
        if (conv_n == 2 && now_ms - change_ms > TCMETER_SAME_MS) conv_b = conv_a;
        if (have_out && now_ms - out_ms < TCMETER_NORMAL_MS) return false;  // not due: the screen keeps its value
        have_out = true;
        out_ms = now_ms;
        mv = conv_n == 2 ? (conv_a + conv_b) / 2 : conv_a;
    }
    if (cfg.hires) {
        uint32_t dt = now_ms - last_ms;
        if (!run || dt > 2U * TCMETER_TAU_MS || absd(mv - y_mv) > TCMETER_JUMP_MV) {
            y_mv = mv;
            run = true;
        } else {
            y_mv += (1.0 - tc_exp(-(double)dt / TCMETER_TAU_MS)) * (mv - y_mv);
        }
        last_ms = now_ms;
        mv = y_mv;
    }
    double c;
    if (!tc_temp_c((enum tc_type)cfg.type, mv + tc_emf_mv((enum tc_type)cfg.type, cj), &c)) {
        status = TC_CURVE;
        overload(out);
        return true;
    }
    status = TC_OK;
    out->ol = false;
    out->value = tcmeter_to_unit(c);
    meterfmt_fixed(out->text, sizeof out->text, out->value, out->decimals);
    return true;
}
