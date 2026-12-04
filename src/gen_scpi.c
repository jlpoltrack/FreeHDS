// The generator over SCPI in OpenOSC's names (SOURce:FUNCtion|FREQuency|VOLTage|PULSe:DCYCle, OUTPut), on gen.c; our
// additions (offset, ramp symmetry, the UART test source, the pulse shape) under SOURce where OpenOSC has none.
#include "gen_scpi.h"

#include <stdint.h>

#include "gen.h"
#include "genwave.h"
#include "oscfmt.h"
#include "scpi.h"

#define ERR_RANGE -222
#define ERR_HARDWARE -241

// OpenOSC's shape words where we have the shape; PULSe is ours (its duty: SOURce:PULSe:DCYCle). ARBitrary plays the
// library shape SOURce:ARBitrary:WAVE picks (OpenOSC's own data, SOURce:ARBitrary:DATA, is not built)
static const char *const shape_names[] = {"SINusoid", "SQUare", "RAMP", "PULSe", "TRIangle", "HALF", "POSitive", "ARBitrary", NULL};
enum { SHAPE_ARB_WORD = 7 };
static const char *const shape_replies[] = {"SIN", "SQU", "RAMP", "PULS", "ARB"};
_Static_assert(sizeof shape_replies / sizeof shape_replies[0] == GEN_ARB + 1, "a reply per shape");

// The library's words: genwave_names in capitals (genwave.h's order)
static const char *const wave_words[] = {"STAIRUP", "STAIRDN", "STAIRUD", "EXPRISE", "EXPFALL", "LOG", "SINC", "GAUSS",
                                         "LORENTZ", "HSINE", "AMPALT", "ATTALT", "BESSELJ", "BESSELY", NULL};
_Static_assert(sizeof wave_words / sizeof wave_words[0] == GENWAVE_COUNT + 1, "a word per library shape");

// A shape leaves the output as it is (OpenOSC; stock's :FUNCtion turned it on)
static int s_shape(const scpi_req_t *req) {
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    int c = scpi_param_choice(req->params, shape_names);
    if (c < 0) return SCPI_ERR_ILLEGAL_VALUE;
    if (c == SHAPE_ARB_WORD) c = GEN_ARB;
    else if (c > GEN_PULSE) return ERR_HARDWARE;  // OpenOSC's shapes we have not built
    return gen_select_shape((enum gen_shape)c) ? SCPI_OK : ERR_RANGE;
}

static int q_shape(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    enum gen_shape s = gen_shape_now();
    scpi_out_str(out, shape_replies[s <= GEN_ARB ? s : 0]);
    return SCPI_OK;
}

static int s_wave(const scpi_req_t *req) {
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    int c = scpi_param_choice(req->params, wave_words);
    if (c < 0) return SCPI_ERR_ILLEGAL_VALUE;
    return gen_set_arb(c) ? SCPI_OK : ERR_RANGE;
}

static int q_wave(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    int w = gen_arb();
    scpi_out_str(out, wave_words[w >= 0 && w < GENWAVE_COUNT ? w : 0]);
    return SCPI_OK;
}

enum { G_FREQ, G_AMP, G_OFFSET };

static int s_value(const scpi_req_t *req) {
    double v;
    int what = (int)(intptr_t)req->ctx;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!oscfmt_parse(req->params, what == G_FREQ ? "Hz" : "V", &v)) return SCPI_ERR_DATA_TYPE;
    bool ok = what == G_FREQ ? gen_set_freq(v)
              : what == G_AMP ? gen_set_amplitude(oscfmt_round(v * 1e3))
                              : gen_set_offset(oscfmt_round(v * 1e3));
    return ok ? SCPI_OK : ERR_RANGE;
}

// Hz; Vpp and volts at the load (OUTP:LOAD)
static int q_value(const scpi_req_t *req, scpi_out_t *out) {
    int what = (int)(intptr_t)req->ctx;
    scpi_out_sci(out, what == G_FREQ ? gen_freq() : (what == G_AMP ? gen_amplitude_mv() : gen_offset_mv()) * 1e-3, 6);
    return SCPI_OK;
}

static int percent(const scpi_req_t *req, long *v) {
    double d;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!oscfmt_parse(req->params, "%", &d)) return SCPI_ERR_DATA_TYPE;
    *v = oscfmt_round(d);
    return SCPI_OK;
}

static int s_duty(const scpi_req_t *req) {  // the pulse's high time, 1-99 %
    long v;
    int e = percent(req, &v);
    return e ? e : gen_set_duty((int)v) ? SCPI_OK : ERR_RANGE;
}

static int q_duty(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, gen_duty());
    return SCPI_OK;
}

static int s_sym(const scpi_req_t *req) {  // the ramp's rising part, 0-100 %
    long v;
    int e = percent(req, &v);
    return e ? e : gen_set_symmetry((int)v) ? SCPI_OK : ERR_RANGE;
}

static int q_sym(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, gen_symmetry());
    return SCPI_OK;
}

// SOURce:UART <baud>,"<text>": 8N1 frames as a serial-decode test source
static int s_uart(const scpi_req_t *req) {
    const char *p = req->params;
    char tok[72];
    long baud;
    if (!scpi_param_next(&p, tok, sizeof tok) || !scpi_param_long(tok, &baud)) return SCPI_ERR_DATA_TYPE;
    if (!scpi_param_next(&p, tok, sizeof tok)) return SCPI_ERR_MISSING_PARAM;
    return gen_uart(tok, baud) ? SCPI_OK : ERR_RANGE;
}

static int s_output(const scpi_req_t *req) {
    bool on;
    if (!scpi_param_bool(req->params, &on)) return req->params[0] ? SCPI_ERR_DATA_TYPE : SCPI_ERR_MISSING_PARAM;
    gen_output(on);
    return SCPI_OK;
}

static int q_output(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, gen_is_on());
    return SCPI_OK;
}

// OUTPut:LOAD 50|INFinity (ours, the usual SCPI form; OpenOSC has none): the load amplitude and offset are at.
// Another number is -222; with a fallback record -241.
static int s_load(const scpi_req_t *req) {
    static const char *const words[] = {"INFinity", NULL};
    long ohm;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (scpi_param_choice(req->params, words) == 0) ohm = 0;
    else if (!scpi_param_long(req->params, &ohm)) return SCPI_ERR_DATA_TYPE;
    else if (ohm != 50) return ERR_RANGE;
    return gen_set_load((unsigned)ohm) ? SCPI_OK : ERR_HARDWARE;
}

static int q_load(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (gen_load_ohm()) scpi_out_int(out, (long)gen_load_ohm());
    else scpi_out_str(out, "INF");
    return SCPI_OK;
}

// The output is always off at power-up here: OFF is the one choice (RESTore -241)
static int s_startup(const scpi_req_t *req) {
    static const char *const words[] = {"OFF", "RESTore", NULL};
    int c = scpi_param_choice(req->params, words);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    return c ? ERR_HARDWARE : SCPI_OK;
}

static int q_startup(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, "OFF");
    return SCPI_OK;
}

// The ZT703S DAC's level profile, codes, path and square drive: not this model's, so -241 and, asked, NAN, as OpenOSC
// answers on its other model (src/scpi/generator.cpp); zoyi_gui probes them at connect
static int s_zt703s(const scpi_req_t *req) {
    (void)req;
    return ERR_HARDWARE;
}

static int q_zt703s(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, "NAN");
    scpi_error_push(ERR_HARDWARE);
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":SOURce:FUNCtion", s_shape, q_shape, NULL},
    {":SOURce:ARBitrary:WAVE", s_wave, q_wave, NULL},
    {":SOURce:FREQuency", s_value, q_value, (void *)(intptr_t)G_FREQ},
    {":SOURce:VOLTage", s_value, q_value, (void *)(intptr_t)G_AMP},
    {":SOURce:VOLTage:OFFSet", s_value, q_value, (void *)(intptr_t)G_OFFSET},
    {":SOURce:PULSe:DCYCle", s_duty, q_duty, NULL},
    {":SOURce:RAMP:SYMMetry", s_sym, q_sym, NULL},
    {":SOURce:UART", s_uart, NULL, NULL},
    {":OUTPut", s_output, q_output, NULL},
    {":OUTPut:STARtup", s_startup, q_startup, NULL},
    {":OUTPut:LOAD", s_load, q_load, NULL},
    {":SOURce:LEVel:PROFile", s_zt703s, q_zt703s, NULL},
    {":SOURce:LEVel:LOW", s_zt703s, q_zt703s, NULL},
    {":SOURce:LEVel:HIGH", s_zt703s, q_zt703s, NULL},
    {":SOURce:LEVel:PATH", s_zt703s, q_zt703s, NULL},
    {":SOURce:SQUare:DRIVe", s_zt703s, q_zt703s, NULL},
};

void gen_scpi_register(void) { SCPI_REGISTER(cmds); }
