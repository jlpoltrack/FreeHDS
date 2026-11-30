// Names and reply formats from stock (Tools-Bench hds25s/docs/protocol.md, firmware-analysis.md "SCPI command
// tree", emulated replies). Settings image 3 can't change reply their fixed value and accept only that value.
#include "osc_scpi.h"

#include <stdint.h>

#include "decode_scpi.h"
#include "deepread.h"
#include "gen.h"
#include "oscfmt.h"
#include "scope.h"
#include "scpi.h"
#include "timebase.h"

// Header and screen data are built in the record buffer and sent from there (deepread.h): any screen
#define HEAD_CAP 720U
_Static_assert(HEAD_CAP <= DEEP_REPLY_CAP && SCOPE_SCREEN_POINTS <= DEEP_REPLY_CAP, "below the meter's trend");
static char idn[24] = "OpenScopemeter_v";

static int channel(const scpi_req_t *req) {
    int ch = req->nsuffix ? req->suffix[0] : 1;
    return ch == 1 || ch == 2 ? ch : 0;
}

static const char *run_status(void) {
    struct scope_info si;
    scope_info(&si);
    if (!si.running || si.state == SCOPE_STOP) return "STOP";
    return si.state == SCOPE_TRIG ? "TRIG" : si.state == SCOPE_READY ? "READy" : "AUTo";
}

// Accepts the one value image 3 has: a choice among names
static int fixed_choice(const scpi_req_t *req, const char *name) {
    const char *const choices[] = {name, NULL};
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    return scpi_param_choice(req->params, choices) == 0 ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int q_text(const scpi_req_t *req, scpi_out_t *out) {
    scpi_out_str(out, (const char *)req->ctx);
    return SCPI_OK;
}

static int s_text(const scpi_req_t *req) { return fixed_choice(req, (const char *)req->ctx); }

// --- horizontal --------------------------------------------------------------------------------------------

static int q_hscale(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_info si;
    scope_info(&si);
    scpi_out_sci(out, timebase_seconds(si.timebase), 0);  // stock: "2e-05", "5e-09", "1e+03"
    return SCPI_OK;
}

// Stock's names ("5.0ns", "1.0ms", "1000s") and plain numbers ("2e-05", "0.001"), any step of the list
static int s_hscale(const scpi_req_t *req) {
    double v;
    if (!oscfmt_parse(req->params, "s", &v)) return SCPI_ERR_DATA_TYPE;
    int i = timebase_find(v);
    if (i < 0) return SCPI_ERR_ILLEGAL_VALUE;
    return scope_set_timebase((unsigned)i) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int q_hoffset(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    oscfmt_fixed2(out, scope_hoff() * 4L);  // divisions: 25 columns = 1.00
    return SCPI_OK;
}

// Whole columns, 0.04 div each: the value x 25 cut toward zero, as stock (0.05 sets 0.04). Past a limit the
// limit is kept and the command fails, as stock's error 4.
static int s_hoffset(const scpi_req_t *req) {
    double v;
    if (!scpi_param_number(req->params, &v, NULL)) return SCPI_ERR_DATA_TYPE;
    v *= 25;
    int32_t n = v > 2e9 ? 2000000000 : v < -2e9 ? -2000000000 : (int32_t)v;
    return scope_set_hoff(n) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

// --- channels ----------------------------------------------------------------------------------------------

static int q_chscale(const scpi_req_t *req, scpi_out_t *out) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_channel c;
    scope_channel(ch, &c);
    scpi_out_sci(out, scope_range_mv(c.range) * c.probe * 1e-3, 0);  // stock: "2e-01"; "5e+00" at 500 mV, 10X
    return SCPI_OK;
}

// At the probe tip, as the query (stock's set side with a probe isn't recorded)
static int s_chscale(const scpi_req_t *req) {
    double v;
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    if (!oscfmt_parse(req->params, "V", &v)) return SCPI_ERR_DATA_TYPE;
    struct scope_channel c;
    scope_channel(ch, &c);
    long mv = oscfmt_round(v * 1e3 / c.probe);
    for (unsigned r = 0; r < scope_range_count(); r++) {
        if ((long)scope_range_mv((int)r) == mv) {
            return scope_range_settable((int)r) && scope_set_range_ch(ch, (int)r) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
        }
    }
    return SCPI_ERR_ILLEGAL_VALUE;
}

static int q_choffset(const scpi_req_t *req, scpi_out_t *out) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_channel c;
    scope_channel(ch, &c);
    oscfmt_fixed2(out, c.pos * 4L);  // divisions: 25 counts = 1.00
    return SCPI_OK;
}

static int s_choffset(const scpi_req_t *req) {
    int ch = channel(req);
    double v;
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    if (!scpi_param_number(req->params, &v, NULL)) return SCPI_ERR_DATA_TYPE;
    long n = oscfmt_round(v * 25);  // divisions, as stock
    if (n < -100 || n > 100) return SCPI_ERR_ILLEGAL_VALUE;
    return scope_set_pos(ch, (int)n) ? SCPI_OK : SCPI_ERR_EXEC;  // refused while stopped
}

static const char *const probe_names[] = {"1X", "10X", "100X", "1000X", NULL};

static int q_chprobe(const scpi_req_t *req, scpi_out_t *out) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_channel c;
    scope_channel(ch, &c);
    scpi_out_str(out, c.probe == 1000 ? "1000X" : c.probe == 100 ? "100X" : c.probe == 10 ? "10X" : "1X");
    return SCPI_OK;
}

static int s_chprobe(const scpi_req_t *req) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    int c = scpi_param_choice(req->params, probe_names);
    if (c < 0) return SCPI_ERR_ILLEGAL_VALUE;
    return scope_set_probe(ch, c == 3 ? 1000 : c == 2 ? 100 : c == 1 ? 10 : 1) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int q_chdisp(const scpi_req_t *req, scpi_out_t *out) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_channel c;
    scope_channel(ch, &c);
    scpi_out_str(out, c.on ? "ON" : "OFF");
    return SCPI_OK;
}

static int s_chdisp(const scpi_req_t *req) {
    int ch = channel(req);
    bool on;
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    if (!scpi_param_bool(req->params, &on)) return SCPI_ERR_DATA_TYPE;
    return scope_set_display(ch, on) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;  // CH1 stays on
}

static int q_chfixed(const scpi_req_t *req, scpi_out_t *out) {
    if (!channel(req)) return SCPI_ERR_ILLEGAL_VALUE;
    return q_text(req, out);
}

static int s_chfixed(const scpi_req_t *req) {
    if (!channel(req)) return SCPI_ERR_ILLEGAL_VALUE;
    return s_text(req);
}

// --- trigger: stock's strings (08075DC8: "FALL", "RISe", "SINGle", "NORMal", "AUTo", "READy") ---------------

static const char *const sweep_names[] = {"AUTo", "NORMal", "SINGle", NULL};

static int q_trig_status(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, run_status());
    return SCPI_OK;
}

static int q_trig_edge(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_trigger t;
    scope_trigger(&t);
    scpi_out_str(out, t.falling ? "FALL" : "RISe");
    return SCPI_OK;
}

static int s_trig_edge(const scpi_req_t *req) {
    static const char *const choices[] = {"RISe", "FALL", NULL};
    int c = scpi_param_choice(req->params, choices);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    scope_set_edge(c == 1);
    return SCPI_OK;
}

static int q_trig_level(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_trigger t;
    scope_trigger(&t);
    oscfmt_level(out, t.level_uv);
    return SCPI_OK;
}

static int s_trig_level(const scpi_req_t *req) {
    double v;
    if (!oscfmt_parse(req->params, "V", &v)) return SCPI_ERR_DATA_TYPE;
    double uv = v * 1e6;
    if (!(uv >= -5e10 && uv <= 5e10)) return SCPI_ERR_ILLEGAL_VALUE;  // 50 kV at the probe tip (4 div at 10 kV, 1000X); NaN too
    scope_set_trigger_uv((int64_t)(uv < 0 ? uv - 0.5 : uv + 0.5));
    return SCPI_OK;
}

static int q_trig_source(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_trigger t;
    scope_trigger(&t);
    scpi_out_str(out, t.source == 2 ? "CH2" : "CH1");
    return SCPI_OK;
}

static int s_trig_source(const scpi_req_t *req) {
    static const char *const choices[] = {"CH1", "CH2", NULL};
    int c = scpi_param_choice(req->params, choices);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    return scope_set_source(c + 1) ? SCPI_OK : SCPI_ERR_EXEC;  // CH2 needs CH2 on
}

static int q_trig_sweep(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_trigger t;
    scope_trigger(&t);
    scpi_out_str(out, sweep_names[t.sweep]);
    return SCPI_OK;
}

static int s_trig_sweep(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, sweep_names);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    scope_set_sweep((enum scope_sweep)c);
    return SCPI_OK;
}

// Stock's :TRIGger:COUPling (0801C530): tokens DC, AC (080464D4), then levels and 0x2F as the menu
static const char *const coupling_names[] = {"DC", "AC", NULL};

static int q_trig_coupling(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_trigger t;
    scope_trigger(&t);
    scpi_out_str(out, coupling_names[t.ac]);
    return SCPI_OK;
}

static int s_trig_coupling(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, coupling_names);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    scope_set_coupling(c == 1);
    return SCPI_OK;
}

// --- waveform data -----------------------------------------------------------------------------------------

static int q_head(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_channel c1, c2;
    struct scope_trigger t;
    scope_channel(1, &c1);
    scope_channel(2, &c2);
    scope_trigger(&t);
    unsigned tb = scope_timebase_applied();  // the timebase the data was taken at
    struct oscfmt_head h = {
        .timebase = scope_timebase_name_of(tb),
        .rate_hz = scope_timebase_rate_hz(tb),
        .hoffset = scope_hoff_rolling() ? scope_hoff() : scope_hoff_shown(),  // that of the data, not a pending one
        .run = run_status(),
        .ch = {{c1.on, scope_range_name(c1.range), c1.pos, c1.probe},
               {c2.on, scope_range_name(c2.range), c2.pos, c2.probe}},
        .trig_uv = t.level_uv,
        .trig_source = t.source,
        .trig_falling = t.falling,
        .trig_ac = t.ac,
        .sweep = sweep_names[t.sweep],
        .idn = idn,
        .model = "HDS2-25-2S_1",
    };
    scpi_out_t j = {.buf = (char *)deep_buffer(), .cap = HEAD_CAP};
    oscfmt_head(&j, &h);
    if (j.overflow) return SCPI_ERR_TOO_MUCH_DATA;
    scpi_out_block_le32(out, j.buf, j.len);
    return SCPI_OK;
}

static int q_wave(const scpi_req_t *req, scpi_out_t *out) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    int8_t *wave = deep_buffer();
    int n = scope_read_screen(ch, wave, SCOPE_SCREEN_POINTS);
    if (n < 0) return SCPI_ERR_EXEC;
    scpi_out_block_le32(out, wave, (size_t)n);
    return SCPI_OK;
}

// --- measurements: the FPGA's registers, scaled in oscfmt.c ------------------------------------------------

static int q_meas(const scpi_req_t *req, scpi_out_t *out) {
    int ch = channel(req);
    if (!ch) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_meas m;
    scope_measure(ch, &m);
    oscfmt_measure(out, (enum oscfmt_item)(intptr_t)req->ctx, &m);
    return SCPI_OK;
}

// --- generator: sine, square, ramp, pulse; replies as stock ("%e": 1.234500e+03, volts at the load) --------

static const char *const shape_names[] = {"SINe", "SQUare", "RAMP", "PULSe", NULL};  // stock's (protocol.md)

static int q_func(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, shape_names[gen_shape_now()]);
    return SCPI_OK;
}

static int s_func(const scpi_req_t *req) {
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    int c = scpi_param_choice(req->params, shape_names);
    if (c < 0) return SCPI_ERR_ILLEGAL_VALUE;  // the arbitrary shapes: not yet
    return gen_shape((enum gen_shape)c) ? SCPI_OK : SCPI_ERR_EXEC;  // as stock, a shape turns the output on
}

static int s_sym(const scpi_req_t *req) {
    long v;
    if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
    return gen_set_symmetry((int)v) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int q_sym(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, gen_symmetry());
    return SCPI_OK;
}

// Ours, not stock: :FUNCtion:UART <baud>,"<text>" loads 8N1 frames as a serial-decode test source
static int s_uart(const scpi_req_t *req) {
    const char *p = req->params;
    char tok[72];
    long baud;
    if (!scpi_param_next(&p, tok, sizeof tok) || !scpi_param_long(tok, &baud)) return SCPI_ERR_DATA_TYPE;
    if (!scpi_param_next(&p, tok, sizeof tok)) return SCPI_ERR_MISSING_PARAM;
    return gen_uart(tok, baud) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int s_duty(const scpi_req_t *req) {
    long v;
    if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
    return gen_set_duty((int)v) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int q_duty(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, gen_duty());
    return SCPI_OK;
}

enum { G_FREQ, G_AMP, G_OFFSET, G_HIGH, G_LOW };

static int q_gen(const scpi_req_t *req, scpi_out_t *out) {
    double a = gen_amplitude_mv() * 1e-3, o = gen_offset_mv() * 1e-3;
    switch ((int)(intptr_t)req->ctx) {
    case G_FREQ: scpi_out_sci(out, gen_freq(), 6); break;
    case G_AMP: scpi_out_sci(out, a, 6); break;
    case G_OFFSET: scpi_out_sci(out, o, 6); break;
    case G_HIGH: scpi_out_sci(out, o + a / 2, 6); break;
    default: scpi_out_sci(out, o - a / 2, 6); break;
    }
    return SCPI_OK;
}

static int s_gen(const scpi_req_t *req) {
    double v;
    int what = (int)(intptr_t)req->ctx;
    if (!oscfmt_parse(req->params, what == G_FREQ ? "Hz" : "V", &v)) return SCPI_ERR_DATA_TYPE;
    bool ok = what == G_FREQ ? gen_set_freq(v)
              : what == G_AMP ? gen_set_amplitude(oscfmt_round(v * 1e3))
                              : gen_set_offset(oscfmt_round(v * 1e3));
    return ok ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

#define MEAS(name, item) {":MEASurement:CH#:" name, NULL, q_meas, (void *)(intptr_t)(item)}

static const scpi_cmd_t cmds[] = {
    {":HORizontal:SCALe", s_hscale, q_hscale, NULL},
    {":HORizontal:OFFSet", s_hoffset, q_hoffset, NULL},
    {":CH#:SCALe", s_chscale, q_chscale, NULL},
    {":CH#:OFFSet", s_choffset, q_choffset, NULL},
    {":CH#:DISPlay", s_chdisp, q_chdisp, NULL},
    {":CH#:COUPling", s_chfixed, q_chfixed, (void *)"DC"},
    {":CH#:PROBe", s_chprobe, q_chprobe, NULL},
    {":ACQuire:MODe", s_text, q_text, (void *)"SAMPle"},
    {":ACQuire:DEPMem", s_text, q_text, (void *)"8K"},

    // Stock's tree: the SINGle and plain forms share handlers; one source handler for all three names
    {":TRIGger:STATus", NULL, q_trig_status, NULL},
    {":TRIGger:SINGle:EDGe", s_trig_edge, q_trig_edge, NULL},
    {":TRIGger:EDGe", s_trig_edge, q_trig_edge, NULL},
    {":TRIGger:SINGle:EDGe:LEVel", s_trig_level, q_trig_level, NULL},
    {":TRIGger:EDGe:LEVel", s_trig_level, q_trig_level, NULL},
    {":TRIGger:SINGle:EDGe:SOURce", s_trig_source, q_trig_source, NULL},
    {":TRIGger:EDGe:SOURce", s_trig_source, q_trig_source, NULL},
    {":TRIGger:SOURce", s_trig_source, q_trig_source, NULL},
    {":TRIGger:SWEep", s_trig_sweep, q_trig_sweep, NULL},
    {":TRIGger:COUPling", s_trig_coupling, q_trig_coupling, NULL},

    {":DATa:WAVe:SCReen:HEAD", NULL, q_head, NULL},
    {":DATa:WAVe:SCReen:CH#", NULL, q_wave, NULL},
    {":DATa:WAVe:SCReen", NULL, q_wave, NULL},  // stock: the bare form is CH1

    MEAS("MAX", OSCFMT_MAX),         MEAS("MIN", OSCFMT_MIN),
    MEAS("PKPK", OSCFMT_PKPK),       MEAS("VAMP", OSCFMT_VAMP),
    MEAS("AVERage", OSCFMT_AVERAGE), MEAS("RMS", OSCFMT_RMS),
    MEAS("FREQuency", OSCFMT_FREQ),  MEAS("PERiod", OSCFMT_PERIOD),
    MEAS("PWIDth", OSCFMT_PWIDTH),   MEAS("NWIDth", OSCFMT_NWIDTH),
    MEAS("RTime", OSCFMT_RTIME),     MEAS("FTime", OSCFMT_FTIME),

    {":FUNCtion", s_func, q_func, NULL},
    {":FUNCtion:SYMMetry", s_sym, q_sym, NULL},
    {":FUNCtion:DTYCycle", s_duty, q_duty, NULL},
    {":FUNCtion:UART", s_uart, NULL, NULL},
    {":FUNCtion:FREQuency", s_gen, q_gen, (void *)(intptr_t)G_FREQ},
    {":FUNCtion:AMPLitude", s_gen, q_gen, (void *)(intptr_t)G_AMP},
    {":FUNCtion:OFFSet", s_gen, q_gen, (void *)(intptr_t)G_OFFSET},
    {":FUNCtion:HIGHt", NULL, q_gen, (void *)(intptr_t)G_HIGH},  // read only: hds25s.py awg_get
    {":FUNCtion:LOW", NULL, q_gen, (void *)(intptr_t)G_LOW},
    {":FUNCtion:LOAD", s_text, q_text, (void *)"INF"},
};

void osc_scpi_register(const char *version) {
    size_t n = 16;  // after "OpenScopemeter_v"
    for (const char *v = version; *v && n + 1 < sizeof idn; v++) idn[n++] = *v;
    idn[n] = 0;
    SCPI_REGISTER(cmds);
    decode_scpi_register();  // ours: deep memory and serial decode
}
