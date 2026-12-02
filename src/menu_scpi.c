// Scope menu settings that OpenOSC has no command for, each through its menu row (scope_ui_setting), so a command and
// the menu can't disagree. Names follow Rigol's where one exists; docs/scpi.md "Menu settings".
#include "menu_scpi.h"

#include <stddef.h>
#include <string.h>

#include "scope_ui.h"
#include "scpi.h"
#include "ui/menu_scope.h"

#define ERR_RANGE -222

// words: the row's choices in value order (replies give the upper-case short form); NULL: a number lo..hi, and
// lo = 0, hi = 1 is ON|OFF|1|0 with 0 or 1 in the reply
struct row {
    uint16_t id;
    const char *const *words;
    int32_t lo, hi;
};

static const char *const acq_types[] = {"NORMal", "PEAK", NULL};
static const char *const sources[] = {"CHANnel1", "CHANnel2", "BOTH", NULL};
static const char *const spans[] = {"SCReen", "RECord", NULL};
// MEAS:SHOW's names, in id order from UI_MEAS_COUNTER (Rigol's item names)
static const char *const items[] = {"COUNter", "FREQuency", "PERiod", "VPP", "VMAX", "VMIN",
                                    "VAVG",    "VRMS",      "RTIMe",  "FTIMe", "PDUTy", NULL};
_Static_assert(sizeof items / sizeof items[0] == UI_MEAS_DUTY - UI_MEAS_COUNTER + 2, "one name per Measure item");

static const struct row acq_type = {UI_ACQ_MODE, acq_types, 0, 1};
static const struct row meas_source = {UI_MEAS_SOURCE, sources, 0, 2};
static const struct row meas_span = {UI_MEAS_SPAN, spans, 0, 1};
static const struct row meas_display = {UI_DISP_READOUTS, NULL, 0, 1};
static const struct row cursors = {UI_DISP_CURSORS, NULL, 0, 1};
static const struct row grid = {UI_DISP_GRID, NULL, 0, 1};
static const struct row beeper = {UI_SYS_BEEP, NULL, 0, 1};
static const struct row brightness = {UI_SYS_BRIGHTNESS, NULL, 1, 10};

static void out_short(scpi_out_t *out, const char *word) {
    char s[16];
    size_t n = 0;
    while (word[n] && n + 1 < sizeof s && !(word[n] >= 'a' && word[n] <= 'z')) {
        s[n] = word[n];
        n++;
    }
    const char *d = word + strlen(word);  // a numeric suffix stays: CHANnel2 -> CHAN2
    while (d > word && d[-1] >= '0' && d[-1] <= '9') d--;
    while (*d && n + 1 < sizeof s) s[n++] = *d++;
    s[n] = '\0';
    scpi_out_str(out, s);
}

static int s_row(const scpi_req_t *req) {
    const struct row *r = req->ctx;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    long v;
    if (r->words) {
        v = scpi_param_choice(req->params, r->words);
        if (v < 0) return SCPI_ERR_ILLEGAL_VALUE;
    } else if (r->lo == 0 && r->hi == 1) {
        bool on;
        if (!scpi_param_bool(req->params, &on)) return SCPI_ERR_ILLEGAL_VALUE;
        v = on;
    } else {
        if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
        if (v < r->lo || v > r->hi) return ERR_RANGE;
    }
    scope_ui_set_setting(r->id, (int32_t)v);
    return SCPI_OK;
}

static int q_row(const scpi_req_t *req, scpi_out_t *out) {
    const struct row *r = req->ctx;
    int32_t v = scope_ui_setting(r->id);
    if (r->words) out_short(out, r->words[v]);
    else scpi_out_int(out, v);
    return SCPI_OK;
}

// MEAS:SHOW <item>[,<item>...] | NONE: exactly these items in the panel
static int s_show(const scpi_req_t *req) {
    const char *p = req->params;
    char tok[16];
    uint16_t want = 0;
    if (!p[0]) return SCPI_ERR_MISSING_PARAM;
    while (scpi_param_next(&p, tok, sizeof tok)) {
        static const char *const none[] = {"NONE", NULL};
        int i = scpi_param_choice(tok, items);
        if (i >= 0) want |= (uint16_t)(1U << i);
        else if (scpi_param_choice(tok, none) < 0) return SCPI_ERR_ILLEGAL_VALUE;
    }
    for (int i = 0; items[i]; i++) scope_ui_set_setting((uint16_t)(UI_MEAS_COUNTER + i), (want >> i) & 1U);
    return SCPI_OK;
}

static int q_show(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    bool any = false;
    for (int i = 0; items[i]; i++) {
        if (!scope_ui_setting((uint16_t)(UI_MEAS_COUNTER + i))) continue;
        if (any) scpi_out_str(out, ",");
        out_short(out, items[i]);
        any = true;
    }
    if (!any) scpi_out_str(out, "NONE");
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":ACQuire:TYPE", s_row, q_row, (void *)&acq_type},
    {":MEASure:SOURce", s_row, q_row, (void *)&meas_source},
    {":MEASure:SPAN", s_row, q_row, (void *)&meas_span},
    {":MEASure:DISPlay", s_row, q_row, (void *)&meas_display},
    {":MEASure:SHOW", s_show, q_show, NULL},
    {":CURSor:DISPlay", s_row, q_row, (void *)&cursors},
    {":DISPlay:GRID", s_row, q_row, (void *)&grid},
    {":SYSTem:BEEPer", s_row, q_row, (void *)&beeper},
    {":SYSTem:DISPlay:BRIGhtness", s_row, q_row, (void *)&brightness},
};

void menu_scpi_register(void) { SCPI_REGISTER(cmds); }
