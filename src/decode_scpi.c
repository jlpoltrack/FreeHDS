// Deep-memory data and serial decode over SCPI: our own command names (docs/scpi.md "Serial decode and deep memory")
#include "decode_scpi.h"

#include "deepread.h"
#include "scope.h"
#include "scpi.h"
#include "usb.h"

static struct {
    enum decode_proto proto;
    uint32_t baud;  // 0: detect
    struct uart_fmt fmt;
    bool invert;
    uint8_t uart_src, sda, clk;  // channels; SCL and SPI data are on the other one
    struct spi_cfg spi;
} cfg = {DECODE_OFF, 0, {8, UART_PARITY_NONE, 1}, false, 1, 1, 1, {0, false, 8}};

static uint8_t bits0[(DEEP_LEN + 7) / 8];  // the first channel; the second is thresholded in place in the record
static struct dec_item items[DECODE_MAX];
static struct dec_result res = {items, DECODE_MAX, 0, false};
static struct decode_status st;
static bool (*gate)(void);  // false while deep_buffer() is lent to another screen (main.c: the meter's trend)

void decode_scpi_gate(bool (*allowed)(void)) { gate = allowed; }
static bool closed(void) { return gate && !gate(); }
bool decode_scpi_ready(void) { return !closed(); }

const struct dec_result *decode_last(void) { return &res; }
void decode_status(struct decode_status *s) { *s = st; }

enum decode_proto decode_proto(void) { return cfg.proto; }
void decode_set_proto(enum decode_proto p) { cfg.proto = p; }
uint32_t decode_baud(void) { return cfg.baud; }
void decode_set_baud(uint32_t baud) { cfg.baud = baud; }

int decode_source(void) {
    return cfg.proto == DECODE_I2C ? cfg.sda : cfg.proto == DECODE_SPI ? cfg.clk : cfg.uart_src;
}

void decode_set_source(int ch) {
    if (ch != 1 && ch != 2) return;
    if (cfg.proto == DECODE_I2C) cfg.sda = (uint8_t)ch;
    else if (cfg.proto == DECODE_SPI) cfg.clk = (uint8_t)ch;
    else cfg.uart_src = (uint8_t)ch;
}

// One channel of the record, thresholded into bits0 (slot 0) or in place over the record (slot 1, read last)
static enum decode_state grab(int ch, int slot, bool invert, struct dig *d) {
    int8_t *raw = deep_buffer();
    int n = deep_read(ch, raw, DEEP_LEN);
    if (n < 0) return DECODE_TIMEOUT;
    uint8_t *b = slot ? (uint8_t *)raw : bits0;
    d->bits = b;
    d->n = (uint32_t)n;
    if (!dig_levels(raw, (uint32_t)n, &st.lv[slot])) return DECODE_NOSIGNAL;
    dig_threshold(raw, (uint32_t)n, &st.lv[slot], invert, b);
    return DECODE_OK;
}

static enum decode_state run_uart(void) {
    struct dig d;
    enum decode_state s = grab(cfg.uart_src, 0, cfg.invert, &d);
    if (s != DECODE_OK) return s;
    float spb;
    if (cfg.baud) {
        spb = (float)st.rate_hz / (float)cfg.baud;
        st.baud = cfg.baud;
    } else {
        spb = uart_bit_samples(&d);
        if (spb <= 0) return DECODE_NOSIGNAL;
        st.baud = uart_snap_baud((float)st.rate_hz / spb);
        spb = (float)st.rate_hz / (float)st.baud;
    }
    if (spb < UART_MIN_SPB) return DECODE_SLOW;
    uart_decode(&d, spb, &cfg.fmt, &res);
    return DECODE_OK;
}

// Both channels from one record: a running acquisition is stopped for the two reads
static enum decode_state run_pair(void) {
    struct dig a, b;
    int first = cfg.proto == DECODE_I2C ? cfg.sda : cfg.clk;
    bool held = deep_hold();
    enum decode_state s = grab(first, 0, false, &a);
    if (s == DECODE_OK) s = grab(3 - first, 1, false, &b);
    deep_resume(held);
    if (s != DECODE_OK) return s;
    if (cfg.proto == DECODE_I2C) i2c_decode(&a, &b, &res);
    else spi_decode(&a, &b, &cfg.spi, &res);
    return DECODE_OK;
}

int decode_capture(void) {
    if (usb_tx_busy() || closed()) {  // the reply may still be going out of deep_buffer(), or it is lent
        st.state = DECODE_BUSY;
        return -1;
    }
    struct scope_window w;
    scope_window(&w);
    dec_reset(&res);
    st.proto = cfg.proto;
    st.rate_hz = w.rate_hz;
    st.baud = 0;
    st.captures++;
    st.state = cfg.proto == DECODE_OFF ? DECODE_NONE : cfg.proto == DECODE_UART ? run_uart() : run_pair();
    return st.state == DECODE_OK ? res.n : -1;
}

unsigned decode_labels(struct dec_label *out, unsigned max) {
    struct scope_window w;
    scope_window(&w);
    return dec_visible(&res, w.start, w.step, w.columns, out, max);
}

// --- replies -------------------------------------------------------------------------------------------

// Long text is built in the record buffer (no longer needed once thresholded) and sent from there
static void send_text(scpi_out_t *out, const scpi_out_t *t) {
    if (t->len <= out->cap - out->len) {
        scpi_out_bytes(out, t->buf, t->len);
    } else {
        out->ext = (const uint8_t *)t->buf;
        out->ext_len = t->len;
    }
}

static void hex2(scpi_out_t *o, unsigned v) {
    static const char h[] = "0123456789ABCDEF";
    char b[2] = {h[v >> 4 & 15], h[v & 15]};
    scpi_out_bytes(o, b, 2);
}

// UART/SPI: "48 69 0A"; '!' after a framing error or cut-short word, '?' after a parity error.
// I2C: "S50W+ 12+ 34-P": S start, address and R/W, + ACK / - NACK, P stop.
static void format_items(scpi_out_t *o, enum decode_proto p) {
    for (unsigned i = 0; i < res.n; i++) {
        const struct dec_item *it = &res.item[i];
        if (i) scpi_out_bytes(o, " ", 1);
        if (p == DECODE_I2C) {
            if (it->flags & DEC_F_START) scpi_out_bytes(o, "S", 1);
            hex2(o, it->flags & DEC_F_ADDR ? it->value >> 1 : it->value);
            if (it->flags & DEC_F_ADDR) scpi_out_bytes(o, it->flags & DEC_F_READ ? "R" : "W", 1);
            if (!(it->flags & DEC_F_FRAMING)) scpi_out_bytes(o, it->flags & DEC_F_ACK ? "+" : "-", 1);
            else scpi_out_bytes(o, "!", 1);
            if (it->flags & DEC_F_STOP) scpi_out_bytes(o, "P", 1);
        } else {
            hex2(o, it->value);
            if (it->flags & DEC_F_FRAMING) scpi_out_bytes(o, "!", 1);
            if (it->flags & DEC_F_PARITY) scpi_out_bytes(o, "?", 1);
        }
    }
    if (res.overflow) scpi_out_str(o, " ...");
}

static int q_decode(const scpi_req_t *req, scpi_out_t *out) {
    cfg.proto = (enum decode_proto)(intptr_t)req->ctx;
    if (decode_capture() < 0) {
        if (st.state == DECODE_TIMEOUT || st.state == DECODE_BUSY) return SCPI_ERR_EXEC;
        scpi_out_str(out, "NONE");  // no signal or too slow: :DECode:STATus? says which
        return SCPI_OK;
    }
    if (res.n == 0) {
        scpi_out_str(out, "NONE");
        return SCPI_OK;
    }
    scpi_out_t t = {.buf = (char *)deep_buffer(), .cap = DEEP_LEN};
    format_items(&t, cfg.proto);
    send_text(out, &t);
    return SCPI_OK;
}

static int q_list(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (closed()) return SCPI_ERR_EXEC;
    scpi_out_t t = {.buf = (char *)deep_buffer(), .cap = DEEP_LEN};
    for (unsigned i = 0; i < res.n; i++) {
        if (i) scpi_out_bytes(&t, ";", 1);
        scpi_out_int(&t, res.item[i].start);
        scpi_out_bytes(&t, ",", 1);
        scpi_out_int(&t, res.item[i].end);
        scpi_out_bytes(&t, ",", 1);
        hex2(&t, res.item[i].value);
        scpi_out_bytes(&t, ",", 1);
        scpi_out_int(&t, res.item[i].flags);
    }
    if (res.n == 0) scpi_out_str(&t, "NONE");
    send_text(out, &t);
    return SCPI_OK;
}

static const char *const proto_names[] = {"OFF", "UART", "I2C", "SPI", NULL};
static const char *const state_names[] = {"NONE", "OK", "NOSIGNAL", "TIMEOUT", "SLOW", "BUSY"};

static int q_status(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, proto_names[st.proto]);
    long v[] = {res.n, (long)(st.rate_hz + 0.5), (long)st.baud, st.lv[0].low, st.lv[0].high, st.lv[1].low, st.lv[1].high};
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        scpi_out_bytes(out, ",", 1);
        scpi_out_int(out, v[i]);
    }
    scpi_out_bytes(out, ",", 1);
    scpi_out_str(out, res.overflow && st.state == DECODE_OK ? "OVERFLOW" : state_names[st.state]);
    return SCPI_OK;
}

static int s_proto(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, proto_names);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    cfg.proto = (enum decode_proto)c;
    return SCPI_OK;
}

static int q_proto(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, proto_names[cfg.proto]);
    return SCPI_OK;
}

// --- UART settings -------------------------------------------------------------------------------------

static int s_baud(const scpi_req_t *req) {
    static const char *const autos[] = {"AUTO", NULL};
    long v;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (scpi_param_choice(req->params, autos) == 0) {
        cfg.baud = 0;
        return SCPI_OK;
    }
    if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
    if (v < 50 || v > 10000000) return SCPI_ERR_ILLEGAL_VALUE;
    cfg.baud = (uint32_t)v;
    return SCPI_OK;
}

static int q_baud(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (cfg.baud) scpi_out_int(out, (long)cfg.baud);
    else scpi_out_str(out, "AUTO");
    return SCPI_OK;
}

static int s_format(const scpi_req_t *req) {  // "8N1": data bits 5-8, parity N/E/O, stop bits 1 or 2
    const char *p = req->params;
    if (!p[0]) return SCPI_ERR_MISSING_PARAM;
    char par = (char)(p[1] & ~0x20);
    if (p[0] < '5' || p[0] > '8' || (par != 'N' && par != 'E' && par != 'O') || (p[2] != '1' && p[2] != '2') ||
        p[3]) {
        return SCPI_ERR_ILLEGAL_VALUE;
    }
    cfg.fmt.bits = (uint8_t)(p[0] - '0');
    cfg.fmt.parity = par == 'N' ? UART_PARITY_NONE : par == 'O' ? UART_PARITY_ODD : UART_PARITY_EVEN;
    cfg.fmt.stop = (uint8_t)(p[2] - '0');
    return SCPI_OK;
}

static int q_format(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    char b[3] = {(char)('0' + cfg.fmt.bits), "NOE"[cfg.fmt.parity], (char)('0' + cfg.fmt.stop)};
    scpi_out_bytes(out, b, 3);
    return SCPI_OK;
}

// A choice stored in a uint8_t field (ctx), values 0.. or channels 1-2
struct choice {
    uint8_t *field;
    const char *const *names;
    uint8_t base;
};

static const char *const ch_names[] = {"CH1", "CH2", NULL};
static const char *const pol_names[] = {"NORMal", "INVerted", NULL};
static const char *const order_names[] = {"MSB", "LSB", NULL};
static uint8_t invert_u8, lsb_u8;

static int s_choice(const scpi_req_t *req) {
    const struct choice *c = req->ctx;
    int i = scpi_param_choice(req->params, c->names);
    if (i < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    *c->field = (uint8_t)(i + c->base);
    cfg.invert = invert_u8;
    cfg.spi.lsb_first = lsb_u8;
    return SCPI_OK;
}

static int q_choice(const scpi_req_t *req, scpi_out_t *out) {
    const struct choice *c = req->ctx;
    scpi_out_str(out, c->names[*c->field - c->base]);
    return SCPI_OK;
}

static const struct choice ch_uart = {&cfg.uart_src, ch_names, 1}, ch_sda = {&cfg.sda, ch_names, 1},
                           ch_clk = {&cfg.clk, ch_names, 1}, pol = {&invert_u8, pol_names, 0},
                           order = {&lsb_u8, order_names, 0};

static int s_spimode(const scpi_req_t *req) {
    long v;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
    if (v < 0 || v > 3) return SCPI_ERR_ILLEGAL_VALUE;
    cfg.spi.mode = (uint8_t)v;
    return SCPI_OK;
}

static int q_spimode(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, cfg.spi.mode);
    return SCPI_OK;
}

// --- deep memory ---------------------------------------------------------------------------------------

static int q_deep(const scpi_req_t *req, scpi_out_t *out) {
    int ch = req->nsuffix ? req->suffix[0] : 1;
    if (ch != 1 && ch != 2) return SCPI_ERR_ILLEGAL_VALUE;
    if (usb_tx_busy() || closed()) return SCPI_ERR_EXEC;
    int n = deep_read(ch, deep_buffer(), DEEP_LEN);
    if (n < 0) return SCPI_ERR_EXEC;
    scpi_out_block_le32(out, deep_buffer(), (size_t)n);  // as the screen data: 4-byte LE length, int8 values
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":DATa:WAVe:DEPMem:CH#", NULL, q_deep, NULL},
    {":DATa:WAVe:DEPMem", NULL, q_deep, NULL},  // CH1, as the screen's bare form

    {":DECode:PROTocol", s_proto, q_proto, NULL},
    {":DECode:STATus", NULL, q_status, NULL},
    {":DECode:LIST", NULL, q_list, NULL},
    {":DECode:UART", NULL, q_decode, (void *)(intptr_t)DECODE_UART},
    {":DECode:UART:BAUD", s_baud, q_baud, NULL},
    {":DECode:UART:FORMat", s_format, q_format, NULL},
    {":DECode:UART:POLarity", s_choice, q_choice, (void *)&pol},
    {":DECode:UART:SOURce", s_choice, q_choice, (void *)&ch_uart},
    {":DECode:I2C", NULL, q_decode, (void *)(intptr_t)DECODE_I2C},
    {":DECode:I2C:SDA", s_choice, q_choice, (void *)&ch_sda},
    {":DECode:SPI", NULL, q_decode, (void *)(intptr_t)DECODE_SPI},
    {":DECode:SPI:CLK", s_choice, q_choice, (void *)&ch_clk},
    {":DECode:SPI:MODE", s_spimode, q_spimode, NULL},
    {":DECode:SPI:ORDer", s_choice, q_choice, (void *)&order},
};

void decode_scpi_register(void) { SCPI_REGISTER(cmds); }
