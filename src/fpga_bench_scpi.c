// The bench commands on fpga_bench.c (docs/scpi.md "Debug commands"). Each refuses (-200) unless our gateware runs.
#include "fpga_bench_scpi.h"

#include "adc_ls.h"
#include "board.h"
#include "cal.h"
#include "fpga.h"
#include "fpga_bench.h"
#include "hot.h"
#include "scope.h"
#include "scope_hw.h"

#define R_ADC_CLOCK 0x50U
#define R_ADC_PHASE 0x53U
#define R_FE_POS1 0x62U

SLOW static int code(enum fpga_bench_r r) {
    return r == FB_OK ? SCPI_OK : r == FB_NOT_OURS ? SCPI_ERR_EXEC : SCPI_ERR_ILLEGAL_VALUE;
}

// Up to n whole numbers, comma separated; how many were there, -1 if one wasn't a number or more followed
SLOW static int numbers(const char *p, long *v, int n) {
    char tok[16];
    int got = 0;
    while (scpi_param_next(&p, tok, sizeof tok)) {
        if (got == n || !scpi_param_long(tok, &v[got])) return -1;
        got++;
    }
    return got;
}

SLOW static void out_list(scpi_out_t *out, const long *v, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        if (i) scpi_out_str(out, ",");
        scpi_out_int(out, v[i]);
    }
}

// :DEBug:FPGA:BUS? <accesses>[,<seed>]: <accesses>,<errors>,<ms>,<first failing or -1>,<register>,<expected>,<read>
// (only the loop, fpga_bench_bus, is hot)
SLOW int fpga_bench_q_bus(const scpi_req_t *req, scpi_out_t *out) {
    long v[2] = {0, 0};
    int n = numbers(req->params, v, 2);
    if (n < 1) return n < 0 ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    if (v[0] < 1 || v[1] < 0) return SCPI_ERR_ILLEGAL_VALUE;
    struct fpga_bus_result r;
    int c = code(fpga_bench_bus((uint32_t)v[0], (uint32_t)v[1], &r));
    if (c != SCPI_OK) return c;
    const long o[] = {(long)r.accesses, (long)r.errors, (long)r.ms, (long)r.first, r.reg, r.want, r.got};
    out_list(out, o, sizeof o / sizeof o[0]);
    return SCPI_OK;
}

// :DEBug:ADC:PHASe <0-63>; ? gives <phase>,<moving>,<held>
SLOW int fpga_bench_s_phase(const scpi_req_t *req) {
    long v;
    if (numbers(req->params, &v, 1) != 1) return SCPI_ERR_MISSING_PARAM;
    return v < 0 ? SCPI_ERR_ILLEGAL_VALUE : code(fpga_bench_phase((unsigned)v));
}

SLOW int fpga_bench_q_phase(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (!fpga_bench_ours()) return SCPI_ERR_EXEC;
    fpga_bench_touch();
    uint16_t r = fpga_read(R_ADC_PHASE);
    const long o[] = {r & 0x3FL, r >> 15, (fpga_bench_held() & FB_HELD_PHASE) != 0};
    out_list(out, o, 3);
    return SCPI_OK;
}

// :DEBug:ADC:EDGE <A>,<B>, each 0 rising or 1 falling; ? gives <A>,<B>,<held>
SLOW int fpga_bench_s_edge(const scpi_req_t *req) {
    long v[2];
    if (numbers(req->params, v, 2) != 2) return SCPI_ERR_MISSING_PARAM;
    return v[0] < 0 || v[1] < 0 ? SCPI_ERR_ILLEGAL_VALUE : code(fpga_bench_edges((unsigned)v[0], (unsigned)v[1]));
}

SLOW int fpga_bench_q_edge(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (!fpga_bench_ours()) return SCPI_ERR_EXEC;
    fpga_bench_touch();
    uint16_t r = fpga_read(R_ADC_CLOCK);
    const long o[] = {r >> 2 & 1L, r >> 3 & 1L, (fpga_bench_held() & FB_HELD_EDGES) != 0};
    out_list(out, o, 3);
    return SCPI_OK;
}

// :DEBug:ADC:POSition <ch>,<0-30000>; ? <ch> gives <now>,<the scope's>,<held>
SLOW int fpga_bench_s_pos(const scpi_req_t *req) {
    long v[2];
    if (numbers(req->params, v, 2) != 2) return SCPI_ERR_MISSING_PARAM;
    return v[1] < 0 ? SCPI_ERR_ILLEGAL_VALUE : code(fpga_bench_pos((int)v[0], (unsigned)v[1]));
}

SLOW int fpga_bench_q_pos(const scpi_req_t *req, scpi_out_t *out) {
    long ch;
    if (numbers(req->params, &ch, 1) != 1) return SCPI_ERR_MISSING_PARAM;
    if (ch != 1 && ch != 2) return SCPI_ERR_ILLEGAL_VALUE;
    if (!fpga_bench_ours()) return SCPI_ERR_EXEC;
    fpga_bench_touch();
    const long o[] = {fpga_read((uint8_t)(R_FE_POS1 + ch - 1)), (long)fpga_bench_scope_pos((int)ch),
                      (fpga_bench_held() & (ch == 1 ? FB_HELD_POS1 : FB_HELD_POS2)) != 0};
    out_list(out, o, 3);
    return SCPI_OK;
}

// The HDS2202S's converter (adc_ls.c); -200 unless it is on. :DEBug:ADC:PATTern ON|OFF: its own pattern instead of samples
SLOW int fpga_bench_s_pattern(const scpi_req_t *req) {
    static const char *const names[] = {"OFF", "ON", NULL};
    int k = scpi_param_choice(req->params, names);
    if (k < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    return adc_ls_pattern(k != 0) ? SCPI_OK : SCPI_ERR_EXEC;
}

SLOW int fpga_bench_q_pattern(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, adc_ls_pattern_on());
    return SCPI_OK;
}

// :DEBug:ADC:DELays <CH1>,<CH2>, each 0-63: bits 6:1 of the converter's register 29, two delays of three bits. STOCk:
// both channels' whole register as stock sets it from this unit's record. ? gives <CH1>,<CH2>,<their registers, hex>
SLOW int fpga_bench_s_delays(const scpi_req_t *req) {
    static const char *const names[] = {"STOCk", NULL};
    if (scpi_param_choice(req->params, names) == 0) {
        uint16_t w1, w2;
        adc_ls_stock_words(CAL_REC, &w1, &w2);
        return adc_ls_words(w1, w2) ? SCPI_OK : SCPI_ERR_EXEC;
    }
    long v[2];
    if (numbers(req->params, v, 2) != 2) return SCPI_ERR_MISSING_PARAM;
    if (v[0] < 0 || v[0] > 63 || v[1] < 0 || v[1] > 63) return SCPI_ERR_ILLEGAL_VALUE;
    return adc_ls_delays((unsigned)v[0], (unsigned)v[1]) ? SCPI_OK : SCPI_ERR_EXEC;
}

SLOW int fpga_bench_q_delays(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    const long o[] = {(long)adc_ls_delay(1), (long)adc_ls_delay(2)};
    out_list(out, o, 2);
    for (int ch = 1; ch <= 2; ch++) {
        char hex[6] = ",";
        for (unsigned k = 0; k < 4; k++) hex[k + 1U] = "0123456789ABCDEF"[adc_ls_word(ch) >> (12U - 4U * k) & 15U];
        scpi_out_str(out, hex);
    }
    return SCPI_OK;
}

// :DEBug:ADC:LANes? <ch>, of the stopped record of the pattern, at the ADC's own rate or refused (of a slower one half would count
// as wrong): <its values>,<bit 0 wrong>,...,<bit 7 wrong> (adc_ls_lanes)
SLOW int fpga_bench_q_lanes(const scpi_req_t *req, scpi_out_t *out) {
    long ch, o[9] = {0};
    uint32_t wrong[8] = {0};
    int8_t v[128];
    if (numbers(req->params, &ch, 1) != 1) return SCPI_ERR_MISSING_PARAM;
    if (ch != 1 && ch != 2) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_info i;
    struct scope_window w;
    scope_info(&i);
    if (!adc_ls_pattern_on() || i.running || !scope_has_record()) return SCPI_ERR_EXEC;
    scope_window(&w);
    if (w.rate_hz < 0.99 * scope_rate_most()) return SCPI_ERR_EXEC;
    struct deep_info d = {0};
    for (uint32_t at = 0; at < w.len; at += sizeof v) {
        unsigned n = w.len - at < sizeof v ? (unsigned)(w.len - at) : (unsigned)sizeof v;
        if (!scope_hw->record((int)ch, v, at, n, w.len, &d)) return SCPI_ERR_EXEC;
        adc_ls_lanes(v, n, at, wrong);
        board_watchdog_feed();
    }
    o[0] = (long)w.len;
    for (unsigned b = 0; b < 8; b++) o[b + 1U] = (long)wrong[b];
    out_list(out, o, 9);
    return SCPI_OK;
}

// :DEBug:ADC:STATe?: <0 off, 1 starting, 2 on, 3 given up>,<words still to go: 0 or 1>,<LS_CLOCK>,<given up for: 1 no
// clock, 2 a wrong test pattern>,<the wires it was wrong on: CH2's x 256 + CH1's>,<times the clock stopped>
SLOW int fpga_bench_q_adc(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    enum adc_ls_state s = adc_ls_state();
    const long o[] = {(long)s, adc_ls_busy(), s == ADC_LS_OFF ? 0L : (long)fpga_read(R_ADC_CLOCK), (long)adc_ls_fault(),
                      adc_ls_wires(), (long)adc_ls_stops()};
    out_list(out, o, sizeof o / sizeof o[0]);
    return SCPI_OK;
}

// :DEBug:ADC:END: every hold back to the scope's value (also when nothing is held, and under any gateware)
SLOW int fpga_bench_s_end(const scpi_req_t *req) {
    (void)req;
    fpga_bench_end();
    adc_ls_bench_end();
    return SCPI_OK;
}
