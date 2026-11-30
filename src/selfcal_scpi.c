#include "selfcal_scpi.h"

#include "board.h"
#include "modes.h"
#include "scope.h"
#include "scope_ui.h"
#include "scpi.h"
#include "selfcal.h"

// :SYSTem:TRIM:RUN ZERO|IMAGE: a step, as the menu runs it but without the prompts: the caller has done what it asks.
// Only on the scope screen; the run goes on from the main loop, :STATe? and :MESSage? follow it.
static int s_run(const scpi_req_t *req) {
    static const char *const steps[] = {"ZERO", "IMAGe", NULL};
    int c = scpi_param_choice(req->params, steps);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    if (modes_current() != MODE_SCOPE) return SCPI_ERR_EXEC;
    return scope_ui_trim_start((enum selfcal_step)c, board_millis()) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int s_abort(const scpi_req_t *req) {
    (void)req;
    selfcal_cancel();
    return SCPI_OK;
}

// :SYSTem:TRIM:CLEar: the zero and 5A trims back to zero (stock's registers), not while a step runs
static int s_clear(const scpi_req_t *req) {
    (void)req;
    if (selfcal_active()) return SCPI_ERR_EXEC;
    selfcal_reset_trims();
    return SCPI_OK;
}

// <state>,<step>,<permille>: IDLE, RUNNING, DONE, FAILED or CANCELLED; the step last run
static int q_state(const scpi_req_t *req, scpi_out_t *out) {
    static const char *const names[] = {"IDLE", "RUNNING", "DONE", "FAILED", "CANCELLED"};
    (void)req;
    scpi_out_str(out, names[selfcal_state()]);
    scpi_out_str(out, selfcal_state() == SELFCAL_IDLE ? ",NONE," : selfcal_step_now() == SELFCAL_ZERO ? ",ZERO," : ",IMAGE,");
    scpi_out_int(out, selfcal_progress());
    return SCPI_OK;
}

// Why the last run stopped or what it did, on one line (its lines joined with "; ")
static int q_message(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    for (const char *p = selfcal_message(); *p; p++) {
        if (*p == '\n') scpi_out_str(out, "; ");
        else scpi_out_bytes(out, p, 1);
    }
    return SCPI_OK;
}

// One entry per range, 10 mV first, joined with ';':
// <zero CH1>,<zero CH2>,<5A>,<offset CH1 0.1 mV>,<offset CH2 0.1 mV>,<noise CH1>,<noise CH2>,<image before>,<image after>,<flags>
// The trims and the offsets they remove are the stored ones; the quiet inputs' noise (peak-peak counts), the image levels
// (tenths of dB below the tone, 32767: not measured since power-on) and flags (1 zero measured, 2 image measured, 4 5A
// copied, 8 at its limit) are from the last runs.
static int q_results(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    const struct ilv_cal *t = scope_ilv();
    const struct selfcal_report *rp = selfcal_report();
    for (int r = 0; r < ILV_RANGES; r++) {
        if (r) scpi_out_str(out, ";");
        scpi_out_int(out, t->r[r].zero[0]);
        scpi_out_str(out, ",");
        scpi_out_int(out, t->r[r].zero[1]);
        scpi_out_str(out, ",");
        scpi_out_int(out, t->r[r].d5a);
        for (int ch = 1; ch <= 2; ch++) {
            float dpc = scope_dac_per_count(ch, r);
            scpi_out_str(out, ",");
            scpi_out_int(out, dpc > 0 ? selfcal_offset_uv(t->r[r].zero[ch - 1], dpc, scope_range_mv(r)) / 100 : 0);
        }
        for (int ch = 0; ch < 2; ch++) {
            scpi_out_str(out, ",");
            scpi_out_int(out, rp->r[r].noise_pp[ch]);
        }
        scpi_out_str(out, ",");
        scpi_out_int(out, rp->r[r].db_before);
        scpi_out_str(out, ",");
        scpi_out_int(out, rp->r[r].db_after);
        scpi_out_str(out, ",");
        scpi_out_int(out, rp->r[r].flags);
    }
    return SCPI_OK;
}

// This unit's tag, six hex digits: the trims carry it and are refused on another unit (scope.c)
static int q_unit(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    uint32_t t = scope_unit_tag();
    for (int sh = 20; sh >= 0; sh -= 4) scpi_out_bytes(out, &"0123456789ABCDEF"[t >> sh & 15U], 1);
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":SYSTem:TRIM:RUN", s_run, NULL, NULL},
    {":SYSTem:TRIM:ABORt", s_abort, NULL, NULL},
    {":SYSTem:TRIM:CLEar", s_clear, NULL, NULL},
    {":SYSTem:TRIM:STATe", NULL, q_state, NULL},
    {":SYSTem:TRIM:MESSage", NULL, q_message, NULL},
    {":SYSTem:TRIM:RESults", NULL, q_results, NULL},
    {":SYSTem:TRIM:UNIT", NULL, q_unit, NULL},
};

void selfcal_scpi_register(void) { SCPI_REGISTER(cmds); }
