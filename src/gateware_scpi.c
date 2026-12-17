#include "gateware_scpi.h"

#include <string.h>

#include "crc32.h"
#include "deepread.h"
#include "fpgaflash.h"
#include "scpi.h"

#define READ_MAX 2048U  // a READ? block, built in the record buffer

static const struct gw_hw *gw;
static int reload = -1;

static void out_hex(scpi_out_t *out, uint32_t v, int digits) {
    char t[9];
    for (int i = 0; i < digits; i++) t[i] = "0123456789ABCDEF"[v >> 4 * (digits - 1 - i) & 15U];
    t[digits] = '\0';
    scpi_out_str(out, t);
}

static bool number(const char **p, uint32_t *v) {
    char tok[16];
    long n;
    if (!scpi_param_next(p, tok, sizeof tok) || !scpi_param_long(tok, &n) || n < 0) return false;
    *v = (uint32_t)n;
    return true;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool hex32(const char **p, uint32_t *v) {  // 8 digits, as zlib.crc32's %08X
    char tok[12];
    if (!scpi_param_next(p, tok, sizeof tok) || strlen(tok) != 8) return false;
    *v = 0;
    for (int i = 0; i < 8; i++) {
        int d = hexval(tok[i]);
        if (d < 0) return false;
        *v = *v << 4 | (uint32_t)d;
    }
    return true;
}

static bool at_end(const char *p) { return *p == '\0'; }

// INFO?: "<jedec>,<running>,<primary>,<golden>,<slot length>,<bytes a PUT? takes>"
static int q_info(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    static const char *const names[] = {"none", "stock", "freehds"};
    out_hex(out, ff_jedec(), 6);
    scpi_out_str(out, ",");
    scpi_out_str(out, names[gw->running()]);
    static const uint32_t v[] = {FF_PRIMARY, FF_GOLDEN, FF_SLOT, FF_PUT_MAX};
    for (unsigned i = 0; i < 4U; i++) {
        scpi_out_str(out, ",");
        scpi_out_int(out, (long)v[i]);
    }
    return SCPI_OK;
}

// STATe?: "<state>,<job>,<done>,<total>,<crc>,<next offset>,<why it failed, or ->"
static int q_state(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    static const char *const states[] = {"idle", "busy", "receiving", "done", "failed"};
    static const char *const jobs[] = {"none", "crc", "keep", "restore", "write"};
    struct ff_status st;
    ff_status(&st);
    scpi_out_str(out, states[st.state]);
    scpi_out_str(out, ",");
    scpi_out_str(out, jobs[st.job]);
    scpi_out_str(out, ",");
    scpi_out_int(out, (long)st.done);
    scpi_out_str(out, ",");
    scpi_out_int(out, (long)st.total);
    scpi_out_str(out, ",");
    out_hex(out, st.crc, 8);
    scpi_out_str(out, ",");
    scpi_out_int(out, (long)st.next);
    scpi_out_str(out, ",");
    scpi_out_str(out, st.why ? st.why : "-");
    return SCPI_OK;
}

static int s_crc(const scpi_req_t *req) {
    const char *p = req->params;
    uint32_t addr, len;
    if (!number(&p, &addr) || !number(&p, &len) || !at_end(p)) return SCPI_ERR_ILLEGAL_VALUE;
    return ff_crc(addr, len) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int q_read(const scpi_req_t *req, scpi_out_t *out) {
    const char *p = req->params;
    uint32_t addr, n;
    if (!number(&p, &addr) || !number(&p, &n) || !at_end(p) || n == 0 || n > READ_MAX) return SCPI_ERR_ILLEGAL_VALUE;
    uint8_t *b = (uint8_t *)deep_buffer();
    if (!ff_read(addr, b, n)) return SCPI_ERR_EXEC;
    scpi_out_block(out, b, n);
    return SCPI_OK;
}

static int s_keep(const scpi_req_t *req) {
    const char *p = req->params;
    uint32_t crc;
    if (!hex32(&p, &crc) || !at_end(p)) return SCPI_ERR_ILLEGAL_VALUE;
    return gw->power_ok() && ff_keep(crc) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int s_restore(const scpi_req_t *req) {
    const char *p = req->params;
    uint32_t crc;
    if (!hex32(&p, &crc) || !at_end(p)) return SCPI_ERR_ILLEGAL_VALUE;
    return gw->power_ok() && ff_restore(crc) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int s_begin(const scpi_req_t *req) {
    const char *p = req->params;
    uint32_t len, crc, golden;
    if (!number(&p, &len) || !hex32(&p, &crc) || !hex32(&p, &golden) || !at_end(p)) return SCPI_ERR_ILLEGAL_VALUE;
    return gw->power_ok() && ff_begin(len, crc, golden) ? SCPI_OK : SCPI_ERR_EXEC;
}

static int b64val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

// PUT? <offset>,<base64 without '='>,<crc32 of the bytes>: the reply is the offset wanted next, the same one again when the
// line was damaged or out of order; "error" once the job is over
static int q_put(const scpi_req_t *req, scpi_out_t *out) {
    const char *p = req->params;
    struct ff_status st;
    uint8_t d[FF_PUT_MAX];
    uint32_t off, want, acc = 0;
    size_t n = 0;
    unsigned bits = 0;
    ff_status(&st);
    if (st.state != FF_RECEIVING) return SCPI_ERR_EXEC;
    bool ok = number(&p, &off);
    for (; ok && *p && *p != ','; p++) {
        int v = b64val(*p);
        acc = acc << 6 | (uint32_t)v;
        bits += 6U;
        ok = v >= 0;
        if (bits >= 8U) {
            bits -= 8U;
            if (n == sizeof d) ok = false;
            else d[n++] = (uint8_t)(acc >> bits);
        }
    }
    ok = ok && *p++ == ',' && hex32(&p, &want) && at_end(p) && crc32(0, d, n) == want;
    if (ok) ff_put(off, d, n);
    ff_status(&st);
    if (st.state != FF_RECEIVING) return SCPI_ERR_EXEC;  // the flash didn't take it
    scpi_out_int(out, (long)st.next);
    return SCPI_OK;
}

static int s_end(const scpi_req_t *req) {
    (void)req;
    return ff_end() ? SCPI_OK : SCPI_ERR_EXEC;
}

static int q_map(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (ff_active() || gw->running() != GW_NONE) return SCPI_ERR_EXEC;  // to other gateware the codes are register writes
    uint8_t *b = (uint8_t *)deep_buffer();
    size_t n = gw->map(b, DEEP_REPLY_CAP);
    if (!n) return SCPI_ERR_EXEC;
    scpi_out_block(out, b, n);
    return SCPI_OK;
}

// The FPGA loads the image again and the firmware starts over. Stock's gateware can't be told to: power off and on
static int s_reload(const scpi_req_t *req) {
    static const char *const which[] = {"PRIMary", "GOLDen", NULL};
    int i = scpi_param_choice(req->params, which);
    if (i < 0) return SCPI_ERR_ILLEGAL_VALUE;
    if (ff_active() || gw->running() == GW_STOCK) return SCPI_ERR_EXEC;
    reload = (int)((i ? FF_GOLDEN : FF_PRIMARY) >> 16);
    return SCPI_OK;
}

int gateware_take_reload(void) {
    int r = reload;
    reload = -1;
    return r;
}

static const scpi_cmd_t cmds[] = {
    {":SYSTem:GATEware:INFO", NULL, q_info, NULL},
    {":SYSTem:GATEware:STATe", NULL, q_state, NULL},
    {":SYSTem:GATEware:CRC", s_crc, NULL, NULL},
    {":SYSTem:GATEware:READ", NULL, q_read, NULL},
    {":SYSTem:GATEware:KEEP", s_keep, NULL, NULL},
    {":SYSTem:GATEware:REStore", s_restore, NULL, NULL},
    {":SYSTem:GATEware:BEGin", s_begin, NULL, NULL},
    {":SYSTem:GATEware:PUT", NULL, q_put, NULL},
    {":SYSTem:GATEware:END", s_end, NULL, NULL},
    {":SYSTem:GATEware:MAP", NULL, q_map, NULL},
    {":SYSTem:GATEware:RELoad", s_reload, NULL, NULL},
};

void gateware_scpi_register(const struct gw_hw *hw) {
    gw = hw;
    SCPI_REGISTER(cmds);
}
