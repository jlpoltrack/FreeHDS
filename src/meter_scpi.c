// Stock registers DMM, CONFigure, VOLTage, CURRent, REL, RANGe, AUTo, MEAS, HOLD at 0801DE18-0801DE84.
// Differences from stock are deliberate and listed in README.md (Image 2: SCPI).
#include "meter_scpi.h"

#include <stddef.h>

#include "meter.h"
#include "scpi.h"

static const char *const conf_names[] = {"RESistance", "DIODe", "CONTinuity", "CAPacitance", NULL};  // 080474C8
static const enum meter_func conf_funcs[] = {METER_OHM, METER_DIODE, METER_CONT, METER_CAP};

static bool target_is(enum meter_func a, enum meter_func b) {
    enum meter_func t = meter_target();
    return t == a || t == b;
}

static int choose(enum meter_func f, bool allow_current) {
    if (meter_target() == f) return SCPI_OK;
    return meter_select(f, allow_current) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int s_conf(const scpi_req_t *req) {
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    int c = scpi_param_choice(req->params, conf_names);
    return c < 0 ? SCPI_ERR_ILLEGAL_VALUE : choose(conf_funcs[c], false);
}

// Function queries answer for the function asked for (stock: the one in the frames, which lags a switch)
static int q_conf(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    for (int i = 0; conf_names[i]; i++) {
        if (meter_target() == conf_funcs[i]) {
            scpi_out_str(out, conf_names[i]);
            return SCPI_OK;
        }
    }
    return SCPI_ERR_EXEC;  // "error" in volts and current, as stock (08035B90)
}

static const char *const acdc[] = {"DC", "AC", NULL};  // 08047504

static int s_volt(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, acdc);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    bool mv = target_is(METER_DCMV, METER_ACMV);
    return choose(c ? (mv ? METER_ACMV : METER_ACV) : (mv ? METER_DCMV : METER_DCV), false);
}

static int q_volt(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (!meterfmt_is_volts(meter_target())) return SCPI_ERR_EXEC;
    scpi_out_str(out, meterfmt_is_ac(meter_target()) ? "AC" : "DC");
    return SCPI_OK;
}

// A SCPI command is an explicit request, so it may enter current (owner, 2026-11-29); from another
// function it picks the 10 A range, as the safer jack, and keeps A/mA once in current.
static int s_curr(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, acdc);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    bool ma = target_is(METER_DCMA, METER_ACMA);
    return choose(c ? (ma ? METER_ACMA : METER_ACA) : (ma ? METER_DCMA : METER_DCA), true);
}

static int q_curr(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (!meterfmt_is_current(meter_target())) return SCPI_ERR_EXEC;
    scpi_out_str(out, meterfmt_is_ac(meter_target()) ? "AC" : "DC");
    return SCPI_OK;
}

// --- range -------------------------------------------------------------------------------------------------

static int volts_range(int idx) {
    bool ac = target_is(METER_ACV, METER_ACMV);
    if (idx == 0) return choose(ac ? METER_ACMV : METER_DCMV, false);
    int r = choose(ac ? METER_ACV : METER_DCV, false);
    if (r) return r;
    return meter_seek_range((uint8_t)idx) ? SCPI_OK : SCPI_ERR_EXEC;
}

// ON, MV, V, MA, A (0804751C) and labels (08035F74-080361C0), plus our ohm labels; labels are checked
// against the frames while stepping, where stock counts 0x03s from autorange.
static int s_range(const scpi_req_t *req) {
    static const char *const words[] = {"ON", "MV", "V", "MA", "A", NULL};
    const char *p = req->params;
    enum meter_func t = meter_target();
    bool current = meterfmt_is_current(t), volts = meterfmt_is_volts(t), ac = meterfmt_is_ac(t);
    if (!p[0]) return SCPI_ERR_MISSING_PARAM;
    switch (scpi_param_choice(p, words)) {
        case 0: return meter_range_step() ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
        case 1: return volts ? choose(ac ? METER_ACMV : METER_DCMV, false) : SCPI_ERR_ILLEGAL_VALUE;
        case 2: return volts ? choose(ac ? METER_ACV : METER_DCV, false) : SCPI_ERR_ILLEGAL_VALUE;
        case 3: return choose(current && ac ? METER_ACMA : METER_DCMA, true);  // from any function, as stock
        case 4: return choose(current && ac ? METER_ACA : METER_DCA, true);
        default: break;
    }
    int idx = meterfmt_range_find(METER_DCA, p);  // 200mA / 10A enter current from any function, as stock
    if (idx == 0) return choose(current && ac ? METER_ACMA : METER_DCMA, true);
    if (idx == 2) return choose(current && ac ? METER_ACA : METER_DCA, true);
    idx = meterfmt_range_find(t == METER_ACV || t == METER_ACMV ? METER_ACV : METER_DCV, p);
    if (idx >= 0) return volts_range(idx);
    idx = meterfmt_range_find(METER_OHM, p);
    if (idx >= 0) {
        int r = choose(METER_OHM, false);
        return r ? r : meter_seek_range((uint8_t)idx) ? SCPI_OK : SCPI_ERR_EXEC;
    }
    return SCPI_ERR_ILLEGAL_VALUE;
}

// Stock's labels (08036380) from the newest frame, where stock's lag by seconds; " " in diode and continuity
static int q_range(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct meter_reading r;
    if (!meter_latest(&r) || !r.d.range_label[0]) return SCPI_ERR_EXEC;
    scpi_out_str(out, r.d.range_label);
    return SCPI_OK;
}

// ON as stock (0x06); OFF leaves autorange at the present range, where stock answers an error (08035AB8)
static int s_auto(const scpi_req_t *req) {
    bool on;
    if (!scpi_param_bool(req->params, &on)) return req->params[0] ? SCPI_ERR_DATA_TYPE : SCPI_ERR_MISSING_PARAM;
    return (on ? meter_autorange() : meter_manual()) ? SCPI_OK : SCPI_ERR_EXEC;
}

// --- readings ----------------------------------------------------------------------------------------------

// "%.04e" in base units as stock (08035F20); mV and mA in V and A; hold freezes it, relative offsets it
static int q_meas(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct meter_session s;
    meter_session(&s);
    if (!s.have) return SCPI_ERR_EXEC;
    scpi_out_sci(out, meterfmt_session_meas(&s), 4);
    return SCPI_OK;
}

static int s_onoff(const scpi_req_t *req) {
    bool on;
    if (!scpi_param_bool(req->params, &on)) return req->params[0] ? SCPI_ERR_DATA_TYPE : SCPI_ERR_MISSING_PARAM;
    if (req->ctx) return meter_rel(on) ? SCPI_OK : SCPI_ERR_EXEC;
    meter_hold(on);
    return SCPI_OK;
}

static int q_onoff(const scpi_req_t *req, scpi_out_t *out) {
    struct meter_session s;
    meter_session(&s);
    scpi_out_str(out, (req->ctx ? s.rel : s.hold) ? "ON" : "OFF");
    return SCPI_OK;
}

// Ours, not stock's: "<min>,<max>,<average>,<count>" since the function, relative or the last clear
static int q_stats(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct meter_session s;
    meter_session(&s);
    double nan = __builtin_nan("");
    scpi_out_sci(out, s.n ? s.min : nan, 4);
    scpi_out_str(out, ",");
    scpi_out_sci(out, s.n ? s.max : nan, 4);
    scpi_out_str(out, ",");
    scpi_out_sci(out, meterfmt_session_avg(&s), 4);
    scpi_out_str(out, ",");
    scpi_out_int(out, (long)s.n);
    return SCPI_OK;
}

static int s_stats_clear(const scpi_req_t *req) {
    (void)req;
    meter_clear_stats();
    return SCPI_OK;
}

void meter_scpi_register(void) {
    scpi_register(":DMM", s_conf, q_conf, NULL);  // stock: the same handlers as CONFigure (0801DE18)
    scpi_register(":DMM:CONFigure", s_conf, q_conf, NULL);
    scpi_register(":DMM:CONFigure:VOLTage", s_volt, q_volt, NULL);
    scpi_register(":DMM:CONFigure:CURRent", s_curr, q_curr, NULL);
    scpi_register(":DMM:RANGe", s_range, q_range, NULL);
    scpi_register(":DMM:AUTo", s_auto, q_range, NULL);  // stock: AUTo? is RANGe? (08035AC8)
    scpi_register(":DMM:MEAS", NULL, q_meas, NULL);
    scpi_register(":DMM:REL", s_onoff, q_onoff, (void *)1);
    scpi_register(":DMM:HOLD", s_onoff, q_onoff, NULL);
    scpi_register(":DMM:STATistics", NULL, q_stats, NULL);
    scpi_register(":DMM:STATistics:CLEar", s_stats_clear, NULL, NULL);
}
