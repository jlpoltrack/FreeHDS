#include "debug_scpi.h"

#include <stdbool.h>
#include <string.h>

#include "board.h"
#include "deepread.h"
#include "dflash_etest.h"
#include "fpga.h"
#include "gen.h"
#include "ilv.h"
#include "keyev.h"
#include "lcd.h"
#include "log.h"
#include "meterfmt.h"
#include "scope.h"
#include "scpi.h"
#include "settings.h"

// Replies are built in the start of the record buffer; the meter's trend may occupy its end (modes.c).
#define BUF_CAP DEEP_REPLY_CAP
_Static_assert(sizeof(struct meter_trend) + 8U + BUF_CAP <= DEEP_LEN, "debug replies would overwrite the trend");

static const volatile void *status_p;
static size_t status_len;
static volatile uint32_t *inject;

// Decimal or 0x hex, whole token
static bool parse_u32(const char *tok, uint32_t *v) {
    unsigned base = 10;
    if (tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) {
        base = 16;
        tok += 2;
    }
    if (!*tok) return false;
    uint32_t r = 0;
    for (; *tok; tok++) {
        unsigned d = *tok >= '0' && *tok <= '9'   ? (unsigned)(*tok - '0')
                     : *tok >= 'a' && *tok <= 'f' ? (unsigned)(*tok - 'a' + 10)
                     : *tok >= 'A' && *tok <= 'F' ? (unsigned)(*tok - 'A' + 10)
                                                  : 99U;
        if (d >= base || r > (0xFFFFFFFFU - d) / base) return false;
        r = r * base + d;
    }
    *v = r;
    return true;
}

// --- :KEY <n>[,<ms>] and :SYSTem:KEY <name>[,<ms>]: a press of a key (1-18, keys.h, or its name: keyev.h) held ms
// (default 100, 30-10000) through the real key path, so holds (1 s) and auto-repeat (arrows, 0.4 s) can be tested.
// The value is main.c's inject word: key in the low byte, ms above it (0 = default), as the SWD write to it.

static int s_key(const scpi_req_t *req) {
    char tok[12];
    const char *p = req->params;
    uint32_t k, ms = 0;
    if (!scpi_param_next(&p, tok, sizeof tok)) return SCPI_ERR_MISSING_PARAM;
    k = (uint32_t)keyev_by_name(tok);
    if (!k && !parse_u32(tok, &k)) return SCPI_ERR_ILLEGAL_VALUE;
    if (k < 1U || k > KEYEV_KEYS) return SCPI_ERR_ILLEGAL_VALUE;
    if (scpi_param_next(&p, tok, sizeof tok) && (!parse_u32(tok, &ms) || ms < KEYEV_INJECT_MIN_MS || ms > KEYEV_INJECT_MAX_MS)) {
        return SCPI_ERR_ILLEGAL_VALUE;
    }
    if (*inject) return SCPI_ERR_EXEC;  // the previous press hasn't been taken yet
    *inject = k | ms << 8;
    return SCPI_OK;
}

// --- :DEBug:STATus?: main.c's status block as an IEEE block (Tools-Bench hds25s/tools/oscm.py decodes it) ---

static int q_status(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    char head[8];
    size_t n = 0, len = status_len;
    head[n++] = '#';
    head[n++] = '3';
    head[n++] = (char)('0' + len / 100U % 10U);
    head[n++] = (char)('0' + len / 10U % 10U);
    head[n++] = (char)('0' + len % 10U);
    scpi_out_bytes(out, head, n);
    scpi_out_bytes(out, (const void *)status_p, len);  // a snapshot: the block keeps changing
    return SCPI_OK;
}

// --- :DEBug:LOG?: the log lines waiting, then "LOG END <bytes> <dropped lines>" as over the UART ---------------

static int q_log(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    char *b = (char *)deep_buffer();
    uint32_t lost;
    size_t n = log_take(b, BUF_CAP - 40U, &lost);
    scpi_out_t t = {.buf = b + n, .cap = 40U};
    scpi_out_str(&t, "LOG END ");
    scpi_out_int(&t, (long)n);
    scpi_out_str(&t, " ");
    scpi_out_int(&t, (long)lost);
    out->ext = (const uint8_t *)b;
    out->ext_len = n + t.len;
    return SCPI_OK;
}

// --- :DEBug:SCReen?: the composed screen, 320x240 RGB565 little-endian, rows top first -------------------------
// FPGA read-back as stock's screenshot (fpga-registers.md): A5 = 1, then per block of 6 rows the pixel address
// into A1/A2, A0 = 1, wait for A4, 1920 reads of A3. One block per USB refill, read in main context.

#define SHOT_PIXELS (320U * 240U)
#define SHOT_BLOCK 1920U
#define SHOT_BLOCKS (SHOT_PIXELS / SHOT_BLOCK)
_Static_assert(SHOT_BLOCK * 2U + 64U <= BUF_CAP, "a block plus a packet's rest must fit");

static unsigned shot_next = SHOT_BLOCKS;  // next block to read; SHOT_BLOCKS once all are read
static uint32_t shot_timeouts, shot_nodrop;

bool debug_screen_busy(void) { return shot_next < SHOT_BLOCKS; }

static void shot_end(void) {
    fpga_write(0xA5, 0);
    shot_next = SHOT_BLOCKS;
}

static void shot_read(uint8_t *dst, unsigned block) {
    uint32_t addr = block * SHOT_BLOCK, t0 = board_millis();
    fpga_write(0xA1, (uint16_t)addr);
    fpga_write(0xA2, (uint16_t)(addr >> 16));
    fpga_write(0xA0, 1);
    // A4 still shows the previous block for a moment: polled at once, the old pixels came back (2026-11-30)
    unsigned i = 0;
    while (fpga_read(0xA4) != 0 && ++i < 5000U) {
    }
    if (i == 5000U) shot_nodrop++;
    while (fpga_read(0xA4) == 0) {
        if (board_millis() - t0 > 50U) {  // keep the length: the host counts on SHOT_PIXELS values
            shot_timeouts++;
            memset(dst, 0, SHOT_BLOCK * 2U);
            return;
        }
    }
    for (unsigned i = 0; i < SHOT_BLOCK; i++) {
        uint16_t p = fpga_read(0xA3);
        dst[2 * i] = (uint8_t)p;
        dst[2 * i + 1] = (uint8_t)(p >> 8);
    }
}

static size_t shot_more(const uint8_t *rest, size_t rest_n, const uint8_t **next) {
    if (!next) {  // the reply was dropped
        shot_end();
        return 0;
    }
    if (shot_next >= SHOT_BLOCKS) return rest_n;
    uint8_t *b = (uint8_t *)deep_buffer();
    if (rest_n) memmove(b, rest, rest_n);
    shot_read(b + rest_n, shot_next++);
    if (shot_next == SHOT_BLOCKS) {
        shot_end();
        log_printf("screenshot: %lu blocks timed out, %lu without A4 dropping", shot_timeouts, shot_nodrop);
    }
    *next = b;
    return rest_n + SHOT_BLOCK * 2U;
}

static int q_screen(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    shot_timeouts = shot_nodrop = 0;
    lcd_flush_wait();  // the last frame by DMA is in the FPGA before it is read back
    fpga_write(0xA5, 1);
    uint32_t t0 = board_millis();
    while (board_millis() - t0 < 100U) {
    }
    uint8_t *b = (uint8_t *)deep_buffer();
    shot_next = 0;
    shot_read(b, shot_next++);
    scpi_out_str(out, "#6153600");  // SHOT_PIXELS * 2
    out->ext = b;
    out->ext_len = SHOT_BLOCK * 2U;
    out->more = shot_more;
    return SCPI_OK;
}
_Static_assert(SHOT_PIXELS * 2U == 153600U, "the block header above");

// --- :DEBug:FPGA <reg>,<value> and :DEBug:FPGA? <reg> --------------------------------------------------------
// Reads any register. Writes refuse those that can hurt the unit or upset our own state:
// input relays/attenuator (2A, 7F, AE), U15's power (AA), generator output (90, B8), panel driver (FC),
// the screenshot's read-back (A0-A5); the backlight (AD) only up to stock's 1000.

static bool write_allowed(uint32_t reg, uint32_t v) {
    switch (reg) {
        case 0x2A: case 0x7F: case 0xAE: case 0xAA: case 0x90: case 0xB8: case 0xFC: return false;
        case 0xAD: return v <= 1000U;
        default: return reg < 0xA0U || reg > 0xA5U;
    }
}

static int s_fpga(const scpi_req_t *req) {
    const char *p = req->params;
    char tok[16];
    uint32_t reg, v;
    if (!scpi_param_next(&p, tok, sizeof tok) || !parse_u32(tok, &reg)) return SCPI_ERR_MISSING_PARAM;
    if (!scpi_param_next(&p, tok, sizeof tok) || !parse_u32(tok, &v)) return SCPI_ERR_MISSING_PARAM;
    if (reg > 0xFFU || v > 0xFFFFU || !write_allowed(reg, v)) return SCPI_ERR_ILLEGAL_VALUE;
    log_printf("fpga %02lX = %04lX over USB", reg, v);
    fpga_write((uint8_t)reg, (uint16_t)v);
    return SCPI_OK;
}

static int q_fpga(const scpi_req_t *req, scpi_out_t *out) {
    uint32_t reg;
    if (!parse_u32(req->params, &reg)) return SCPI_ERR_MISSING_PARAM;
    if (reg > 0xFFU) return SCPI_ERR_ILLEGAL_VALUE;
    scpi_out_int(out, fpga_read((uint8_t)reg));
    return SCPI_OK;
}

// The screen's window into the record as scope.c sets it (1C-23 are write-only): start,shift,step,columns,len,roll
static int q_window(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    struct scope_window w;
    scope_window(&w);
    const long v[] = {w.start, w.shift, (long)w.step, (long)w.columns, (long)w.len, w.roll};
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        if (i) scpi_out_str(out, ",");
        scpi_out_int(out, v[i]);
    }
    return SCPI_OK;
}

// The sine past the generator's 10 MHz limit, for finding where the DDS and the scope's input stop following it:
// not in the menus, not saved, gone at power-up; any normal frequency or shape change ends it
static int s_gen_freq(const scpi_req_t *req) {
    double hz;
    if (!scpi_param_number(req->params, &hz, NULL)) return SCPI_ERR_DATA_TYPE;
    log_printf("debug: generator sine %lu Hz", (unsigned long)hz);
    return gen_debug_freq(hz) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int q_gen_freq(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, (long)(gen_debug_freq_now() + 0.5));  // 0: no override
    return SCPI_OK;
}

// --- :DEBug:ILV <range>,<db3>,<d5a>: the interleave trims (ilv.h) of CH1 range 0-9 (10 mV-10 V),
// :DEBug:ILV:D0 <n>, :DEBug:ILV:CLEar. Applied at once, kept with the settings.

static int ilv_set(const struct ilv_cal *c) {
    log_printf("debug: interleave trims set over the link");
    return scope_set_ilv(c) ? SCPI_OK : SCPI_ERR_ILLEGAL_VALUE;
}

static int s_ilv(const scpi_req_t *req) {
    const char *p = req->params;
    char tok[16];
    long v[3];
    for (unsigned i = 0; i < 3; i++) {
        if (!scpi_param_next(&p, tok, sizeof tok) || !scpi_param_long(tok, &v[i])) return SCPI_ERR_MISSING_PARAM;
    }
    if (v[0] < 0 || v[0] >= ILV_RANGES || v[1] < -127 || v[1] > 127 || v[2] < -127 || v[2] > 127) {
        return SCPI_ERR_ILLEGAL_VALUE;
    }
    struct ilv_cal c = *scope_ilv();
    c.r[v[0]].db3 = (int8_t)v[1];
    c.r[v[0]].d5a = (int8_t)v[2];
    return ilv_set(&c);
}

static int q_ilv(const scpi_req_t *req, scpi_out_t *out) {
    long r;
    if (!scpi_param_long(req->params, &r)) return SCPI_ERR_MISSING_PARAM;
    if (r < 0 || r >= ILV_RANGES) return SCPI_ERR_ILLEGAL_VALUE;
    const struct ilv_trim *t = &scope_ilv()->r[r];
    scpi_out_int(out, t->db3);
    scpi_out_str(out, ",");
    scpi_out_int(out, t->d5a);
    return SCPI_OK;
}

static int s_ilv_d0(const scpi_req_t *req) {
    long d;
    if (!scpi_param_long(req->params, &d)) return SCPI_ERR_MISSING_PARAM;
    if (d < -127 || d > 127) return SCPI_ERR_ILLEGAL_VALUE;
    struct ilv_cal c = *scope_ilv();
    c.d0 = (int8_t)d;
    return ilv_set(&c);
}

static int q_ilv_d0(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    scpi_out_int(out, scope_ilv()->d0);
    return SCPI_OK;
}

static int s_ilv_clear(const scpi_req_t *req) {
    (void)req;
    struct ilv_cal c;
    memset(&c, 0, sizeof c);
    return ilv_set(&c);
}

// --- :DEBug:DFLASH?: the data flash and where the settings are (dflash_report.c) ---

static int q_dflash(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    char *text = (char *)deep_buffer();  // built there like :DEBug:LOG?, copied into the reply
    settings_dflash_report(text, 512);
    scpi_out_str(out, text);
    return SCPI_OK;
}

// :DEBug:DFLASH:ETEST starts the erase soak on the spare sector (dflash_etest.c); ETEST? is its result so far
static int s_etest(const scpi_req_t *req) {
    (void)req;
    return dflash_etest_start() ? SCPI_OK : SCPI_ERR_EXEC;
}

static int q_etest(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    char text[ETEST_REPORT_MIN];
    dflash_etest_report(text, sizeof text);
    scpi_out_str(out, text);
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":KEY", s_key, NULL, NULL},
    {":SYSTem:KEY", s_key, NULL, NULL},
    {":DEBug:STATus", NULL, q_status, NULL},
    {":DEBug:LOG", NULL, q_log, NULL},
    {":DEBug:SCReen", NULL, q_screen, NULL},
    {":DEBug:DFLASH:ETEST", s_etest, q_etest, NULL},
    {":DEBug:DFLASH", NULL, q_dflash, NULL},
    {":DEBug:FPGA", s_fpga, q_fpga, NULL},
    {":DEBug:WINDow", NULL, q_window, NULL},
    {":DEBug:GEN:FREQuency", s_gen_freq, q_gen_freq, NULL},
    {":DEBug:ILV:D0", s_ilv_d0, q_ilv_d0, NULL},
    {":DEBug:ILV:CLEar", s_ilv_clear, NULL, NULL},
    {":DEBug:ILV", s_ilv, q_ilv, NULL},
};

void debug_scpi_register(const volatile void *status, size_t len, volatile uint32_t *inject_key) {
    status_p = status;
    status_len = len;
    inject = inject_key;
    SCPI_REGISTER(cmds);
}
