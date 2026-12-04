// Serial decode over SCPI (docs/scpi.md "Serial decode"); the record itself is read with WAV:DATA? (zoyi_scpi.c)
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
static bool fresh;          // res and st come from a decode with the present settings (DEC:DATA? replies them)

static void stale(void) {  // a setting changed: the last result no longer answers for it
    fresh = false;
    st.state = DECODE_NONE;
}

void decode_scpi_gate(bool (*allowed)(void)) { gate = allowed; }
static bool closed(void) { return gate && !gate(); }
bool decode_scpi_ready(void) { return !closed(); }

void decode_status(struct decode_status *s) { *s = st; }

enum decode_proto decode_proto(void) { return cfg.proto; }
void decode_set_proto(enum decode_proto p) {
    cfg.proto = p;
    stale();
}
uint32_t decode_baud(void) { return cfg.baud; }
void decode_set_baud(uint32_t baud) {
    cfg.baud = baud;
    stale();
}

int decode_source(void) {
    return cfg.proto == DECODE_I2C ? cfg.sda : cfg.proto == DECODE_SPI ? cfg.clk : cfg.uart_src;
}

void decode_set_source(int ch) {
    if (ch != 1 && ch != 2) return;
    stale();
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
    st.trig_known = !w.roll;
    st.trig = st.trig_known ? (int32_t)(w.trig < 0 ? w.trig - 0.5 : w.trig + 0.5) : 0;
    st.baud = 0;
    st.captures++;
    st.state = cfg.proto == DECODE_OFF ? DECODE_NONE : cfg.proto == DECODE_UART ? run_uart() : run_pair();
    fresh = cfg.proto != DECODE_OFF && st.state != DECODE_TIMEOUT;
    return st.state == DECODE_OK ? res.n : -1;
}

unsigned decode_items(const struct dec_item **items) {
    *items = res.item;
    return st.state == DECODE_OK && st.proto == cfg.proto ? res.n : 0;
}

unsigned decode_labels(struct dec_label *out, unsigned max) {
    struct scope_window w;
    scope_window(&w);
    return dec_visible(&res, w.start, w.step, w.columns, out, max);
}

// --- replies -------------------------------------------------------------------------------------------

#define ERR_STATE -221
#define ERR_RANGE -222
#define ERR_HARDWARE -241

static void hex2(scpi_out_t *o, unsigned v) {
    static const char h[] = "0123456789ABCDEF";
    char b[2] = {h[v >> 4 & 15], h[v & 15]};
    scpi_out_bytes(o, b, 2);
}

// UART/SPI: "48"; '!' after a framing error or cut-short word, '?' after a parity error.
// I2C: "S50W+", "12+", "34-P": S start, address and R/W, + ACK / - NACK, P stop.
static void format_item(scpi_out_t *o, const struct dec_item *it, enum decode_proto p) {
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

void decode_item_text(char *out, size_t cap, const struct dec_item *it, enum decode_proto p) {
    scpi_out_t o = {.buf = out, .cap = cap - 1};
    format_item(&o, it, p);
    out[o.overflow ? 0 : o.len] = 0;
}

static const char *const proto_names[] = {"OFF", "UART", "I2C", "SPI", NULL};
static const char *const state_names[] = {"NONE", "OK", "NOSIGNAL", "TIMEOUT", "SLOW", "BUSY"};
static enum decode_proto last_on = DECODE_UART;  // what DEC:STAT ON turns back on

// DEC:DATA?: the last decode (the scope screen decodes every DECODE_MS while a protocol is on) as a CSV block, one line
// an item: "start,end,value,flags,text" (record samples, hex, decode.h's DEC_F_*, the item as the screen shows it).
// Protocol OFF: -221; none since the last settings change (or it timed out): NAN and -230; no signal or too slow: an
// empty block (DEC:RES? says why).
static int q_data(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (cfg.proto == DECODE_OFF) return ERR_STATE;
    if (!fresh || closed()) {
        scpi_out_str(out, "NAN");
        scpi_error_push(-230);
        return SCPI_OK;
    }
    scpi_out_t t = {.buf = (char *)deep_buffer(), .cap = DEEP_LEN};
    for (unsigned i = 0; i < res.n && st.state == DECODE_OK; i++) {
        const struct dec_item *it = &res.item[i];
        scpi_out_int(&t, it->start);
        scpi_out_bytes(&t, ",", 1);
        scpi_out_int(&t, it->end);
        scpi_out_bytes(&t, ",", 1);
        hex2(&t, it->value);
        scpi_out_bytes(&t, ",", 1);
        scpi_out_int(&t, it->flags);
        scpi_out_bytes(&t, ",", 1);
        format_item(&t, it, cfg.proto);
        scpi_out_bytes(&t, "\n", 1);
    }
    if (t.overflow) return SCPI_ERR_TOO_MUCH_DATA;
    scpi_out_block(out, t.buf, t.len);  // copies the header; the data streams from the record buffer
    return SCPI_OK;
}

// DEC:RES? -> status,protocol,events (OpenOSC's first three) then ours: rate Hz, baud, low, high, low2, high2 (levels in
// counts), overflow (1: more items than DECODE_MAX). Status: OK, NONE (nothing captured yet), NOSIGNAL, SLOW (under 4
// samples a bit), TIMEOUT, BUSY.
static int q_result(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, state_names[st.state]);
    scpi_out_bytes(out, ",", 1);
    scpi_out_str(out, proto_names[st.proto]);
    long v[] = {res.n, (long)(st.rate_hz + 0.5), (long)st.baud, st.lv[0].low, st.lv[0].high, st.lv[1].low, st.lv[1].high,
                res.overflow};
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        scpi_out_bytes(out, ",", 1);
        scpi_out_int(out, v[i]);
    }
    return SCPI_OK;
}

static int s_proto(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, proto_names);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    cfg.proto = (enum decode_proto)c;
    if (c) last_on = cfg.proto;
    return SCPI_OK;
}

static int q_proto(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, proto_names[cfg.proto]);
    return SCPI_OK;
}

static int s_state(const scpi_req_t *req) {
    bool on;
    if (!scpi_param_bool(req->params, &on)) return req->params[0] ? SCPI_ERR_DATA_TYPE : SCPI_ERR_MISSING_PARAM;
    if (on && cfg.proto == DECODE_OFF) cfg.proto = last_on;
    if (!on && cfg.proto != DECODE_OFF) {
        last_on = cfg.proto;
        cfg.proto = DECODE_OFF;
    }
    return SCPI_OK;
}

static int q_state(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, cfg.proto != DECODE_OFF);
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
    if (v < 50 || v > 10000000) return ERR_RANGE;
    cfg.baud = (uint32_t)v;
    return SCPI_OK;
}

static int q_baud(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    if (cfg.baud) scpi_out_int(out, (long)cfg.baud);
    else scpi_out_str(out, "AUTO");
    return SCPI_OK;
}

// UART:BITS 5-8 (OpenOSC's 9 -222), UART:STOP 1|2 (1.5 -241)
static int s_frame_num(const scpi_req_t *req) {
    double v;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!scpi_param_number(req->params, &v, NULL)) return SCPI_ERR_DATA_TYPE;
    if (req->ctx) {
        if (v == 1.5) return ERR_HARDWARE;
        if (v != 1 && v != 2) return ERR_RANGE;
        cfg.fmt.stop = (uint8_t)v;
    } else {
        if (v < 5 || v > 8 || v != (double)(int)v) return ERR_RANGE;
        cfg.fmt.bits = (uint8_t)v;
    }
    return SCPI_OK;
}

static int q_frame_num(const scpi_req_t *req, scpi_out_t *out) {
    scpi_out_int(out, req->ctx ? cfg.fmt.stop : cfg.fmt.bits);
    return SCPI_OK;
}

static const char *const parity_names[] = {"NONE", "ODD", "EVEN", "MARK", "SPACe", NULL};  // enum uart_parity, then OpenOSC's

static int s_parity(const scpi_req_t *req) {
    int c = scpi_param_choice(req->params, parity_names);
    if (c < 0) return req->params[0] ? SCPI_ERR_ILLEGAL_VALUE : SCPI_ERR_MISSING_PARAM;
    if (c > 2) return ERR_HARDWARE;
    cfg.fmt.parity = (enum uart_parity)c;
    return SCPI_OK;
}

static int q_parity(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_str(out, parity_names[cfg.fmt.parity]);
    return SCPI_OK;
}

// A choice stored in a uint8_t field (ctx), values 0.. or channels 1-2; replies the short form
struct choice {
    uint8_t *field;
    const char *const *names, *const *replies;
    uint8_t base;
};

static const char *const ch_names[] = {"CHANnel1", "CHANnel2", NULL}, *const ch_replies[] = {"CHAN1", "CHAN2"};
static const char *const pol_names[] = {"NORMal", "INVerted", NULL}, *const pol_replies[] = {"NORM", "INV"};
static const char *const order_names[] = {"MSBFirst", "LSBFirst", NULL}, *const order_replies[] = {"MSBF", "LSBF"};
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
    scpi_out_str(out, c->replies[*c->field - c->base]);
    return SCPI_OK;
}

static const struct choice ch_uart = {&cfg.uart_src, ch_names, ch_replies, 1},
                           ch_sda = {&cfg.sda, ch_names, ch_replies, 1}, ch_clk = {&cfg.clk, ch_names, ch_replies, 1},
                           pol = {&invert_u8, pol_names, pol_replies, 0}, order = {&lsb_u8, order_names, order_replies, 0};

static int s_spimode(const scpi_req_t *req) {
    long v;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!scpi_param_long(req->params, &v)) return SCPI_ERR_DATA_TYPE;
    if (v < 0 || v > 3) return ERR_RANGE;
    cfg.spi.mode = (uint8_t)v;
    return SCPI_OK;
}

static int q_spimode(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, cfg.spi.mode);
    return SCPI_OK;
}

// Every setting command marks the last result stale (DEC:DATA? waits for the next decode)
#define SET(fn)                                         \
    static int fn##_stale(const scpi_req_t *req) {      \
        int e = fn(req);                                \
        if (!e) stale();                                \
        return e;                                       \
    }
SET(s_state)
SET(s_proto)
SET(s_baud)
SET(s_frame_num)
SET(s_parity)
SET(s_choice)
SET(s_spimode)

static const scpi_cmd_t cmds[] = {
    {":DECode:STATe", s_state_stale, q_state, NULL},
    {":DECode:PROTocol", s_proto_stale, q_proto, NULL},
    {":DECode:RESult", NULL, q_result, NULL},
    {":DECode:DATA", NULL, q_data, NULL},
    {":DECode:UART:BAUD", s_baud_stale, q_baud, NULL},
    {":DECode:UART:BITS", s_frame_num_stale, q_frame_num, NULL},
    {":DECode:UART:PARity", s_parity_stale, q_parity, NULL},
    {":DECode:UART:STOP", s_frame_num_stale, q_frame_num, (void *)1},
    {":DECode:UART:POLarity", s_choice_stale, q_choice, (void *)&pol},
    {":DECode:UART:SOURce", s_choice_stale, q_choice, (void *)&ch_uart},
    {":DECode:I2C:SDA", s_choice_stale, q_choice, (void *)&ch_sda},
    {":DECode:SPI:SCLK", s_choice_stale, q_choice, (void *)&ch_clk},
    {":DECode:SPI:MODE", s_spimode_stale, q_spimode, NULL},
    {":DECode:SPI:BITOrder", s_choice_stale, q_choice, (void *)&order},
};

void decode_scpi_register(void) { SCPI_REGISTER(cmds); }
