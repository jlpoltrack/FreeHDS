// OpenOSC's idle settings over SCPI, on powermgr's own choices: SYST:POW:TIM in minutes (0 off, 10, 30, 60), SYST:DISP:TIM in
// seconds before the screen dims (0 off, 30, 60, 300; keys only restart it), SYST:DISP:DIM the dimmed level in percent
// of full duty (fixed here: only its value is accepted). A value that is not a choice: -222, as OpenOSC.
#include "power_scpi.h"

#include "powermgr.h"
#include "scpi.h"
#include "wake.h"

#define ERR_RANGE -222
#define DIM_PCT ((long)(PM_DIM_DUTY / 10U))  // the dimmed duty of 1000, in percent

static const long off_min[PM_OFF_CHOICES] = {0, 10, 30, 60};
static const long dim_s[PM_DIM_CHOICES] = {0, 30, 60, 300};

static int index_of(const long *list, int n, long v) {
    for (int i = 0; i < n; i++) {
        if (list[i] == v) return i;
    }
    return -1;
}

static int s_idle(const scpi_req_t *req) {
    long v;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
    if (req->ctx == (void *)0) {
        int i = index_of(off_min, PM_OFF_CHOICES, v);
        if (i < 0) return ERR_RANGE;
        powermgr_set_autooff(i);
    } else if (req->ctx == (void *)1) {
        int i = index_of(dim_s, PM_DIM_CHOICES, v);
        if (i < 0) return ERR_RANGE;
        powermgr_set_dim(i);
    } else if (v != DIM_PCT) {
        return ERR_RANGE;
    }
    return SCPI_OK;
}

static int q_idle(const scpi_req_t *req, scpi_out_t *out) {
    long v = req->ctx == (void *)0 ? off_min[powermgr_autooff()] : req->ctx == (void *)1 ? dim_s[powermgr_dim()]
                                                                                         : DIM_PCT;
    scpi_out_int(out, v);
    return SCPI_OK;
}

// Ours (OpenOSC has the setting, #169, but no command): what restarts the timers besides keys; its file keys as words
static const char *const wake_words[] = {"OFF", "DMM", "SCOPe", "BOTH", NULL};

static int s_wake(const scpi_req_t *req) {
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    int c = scpi_param_choice(req->params, wake_words);
    if (c < 0) return SCPI_ERR_ILLEGAL_VALUE;
    powermgr_set_wake(c);
    return SCPI_OK;
}

static int q_wake(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    static const char *const replies[] = {"OFF", "DMM", "SCOP", "BOTH"};
    scpi_out_str(out, replies[powermgr_wake() % WAKE_CHOICES]);
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":SYSTem:POWer:TIMeout", s_idle, q_idle, (void *)0},
    {":SYSTem:DISPlay:TIMeout", s_idle, q_idle, (void *)1},
    {":SYSTem:DISPlay:DIM", s_idle, q_idle, (void *)2},
    {":SYSTem:POWer:WAKE", s_wake, q_wake, NULL},
};

void power_scpi_register(void) { SCPI_REGISTER(cmds); }
