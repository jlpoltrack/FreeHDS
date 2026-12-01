#include "shots_scpi.h"

#include <string.h>

#include "deepread.h"
#include "scpi.h"
#include "shots.h"
#include "uart_scpi.h"

// Replies are built in the record buffer like DISP:DATA?'s (the meter's trend sits at its end)
#define BLOCK 3840U
_Static_assert(BLOCK + UART_REFILL_AT <= DEEP_REPLY_CAP, "a block plus the unsent rest (USART0's is the larger, USB's is under 64) must fit");
static uint32_t pos, total;  // the next PNG offset to read, and the PNG's length

// :SAVe:SHOT:LIST? "<count>;<n>,<seq>,<uptime ms>,<screen>;..." oldest first, about 22 bytes an entry: built in the record
// buffer, as 20 entries pass the 512-byte reply once the numbers grow (review P5)
static int q_list(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_t t = {.buf = (char *)deep_buffer(), .cap = 1024};
    unsigned n = shots_count();
    scpi_out_int(&t, (long)n);
    for (unsigned k = 1; k <= n; k++) {
        struct shot_info i;
        if (!shots_info(k, &i)) continue;
        scpi_out_str(&t, ";");
        scpi_out_int(&t, (long)k);
        scpi_out_str(&t, ",");
        scpi_out_int(&t, (long)i.seq);
        scpi_out_str(&t, ",");
        scpi_out_int(&t, (long)i.ms);
        scpi_out_str(&t, ",");
        scpi_out_str(&t, i.screen);
    }
    if (t.overflow) return SCPI_ERR_TOO_MUCH_DATA;
    if (t.len <= out->cap - out->len) {
        scpi_out_bytes(out, t.buf, t.len);
    } else {
        out->ext = (const uint8_t *)t.buf;
        out->ext_len = t.len;
    }
    return SCPI_OK;
}

// 0 when the read fails (the shot reader timed out, review P4): the reply ends short, which the host sees
static size_t read_block(uint8_t *dst) {
    size_t n = total - pos < BLOCK ? total - pos : BLOCK;
    if (!shots_read(pos, dst, n)) {
        pos = total;
        return 0;
    }
    pos += (uint32_t)n;
    return n;
}

static size_t more(const uint8_t *rest, size_t rest_n, const uint8_t **next) {
    if (!next) {  // the reply was dropped
        shots_stream_end();
        return 0;
    }
    if (pos >= total) return rest_n;
    uint8_t *b = (uint8_t *)deep_buffer();
    if (rest_n) memmove(b, rest, rest_n);
    size_t n = read_block(b + rest_n);
    if (pos >= total) shots_stream_end();
    *next = b;
    return rest_n + n;
}

// :SAVe:SHOT:DATA? <n>: the shot's PNG file as it is, raw (no block header, no newline: it ends at its IEND chunk), after its
// CRC-32 is checked against the slot's header
static int q_data(const scpi_req_t *req, scpi_out_t *out) {
    long n;
    if (!req->params[0]) return SCPI_ERR_MISSING_PARAM;
    if (!scpi_param_long(req->params, &n)) return SCPI_ERR_DATA_TYPE;
    if (n < 1 || n > (long)shots_count()) return SCPI_ERR_ILLEGAL_VALUE;
    if (!shots_stream_begin((unsigned)n)) return SCPI_ERR_EXEC;
    pos = 0;
    total = shots_stream_len();
    uint8_t *b = (uint8_t *)deep_buffer();
    out->raw = true;
    out->ext = b;
    out->ext_len = read_block(b);
    if (pos < total) out->more = more;
    else shots_stream_end();
    return SCPI_OK;
}

static int s_clear(const scpi_req_t *req) {
    (void)req;
    return shots_clear() ? SCPI_OK : SCPI_ERR_EXEC;
}

static int q_status(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    char text[SHOTS_STATUS_MIN];
    shots_status(text, sizeof text);
    scpi_out_str(out, text);
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":SAVe:SHOT:LIST", NULL, q_list, NULL},
    {":SAVe:SHOT:DATA", NULL, q_data, NULL},
    {":SAVe:SHOT:CLEar", s_clear, NULL, NULL},
    {":SAVe:SHOT:STATus", NULL, q_status, NULL},
};

void shots_scpi_register(void) { SCPI_REGISTER(cmds); }
