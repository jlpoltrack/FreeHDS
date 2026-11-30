// Host test of src/decode_scpi.c with scpi.c and the decoders, on a fake deepread.c, scope.c and usb.c:
// command names, reply formats, settings and the screen labels.
#include <stdio.h>
#include <string.h>

#include "decode_scpi.h"
#include "deepread.h"
#include "scope.h"
#include "scpi.h"
#include "synth.h"
#include "usb.h"

static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

// --- fakes ---------------------------------------------------------------------------------------------

static int8_t rec[2][DEEP_LEN], buf[DEEP_LEN];
static bool fail_read, tx_busy, was_held;
static unsigned holds, resumes, reads;
static uint16_t block = DEEP_BLOCK;

int8_t *deep_buffer(void) { return buf; }
int deep_read(int ch, int8_t *dst, unsigned n) {
    reads++;
    if (fail_read) return -1;
    memcpy(dst, rec[ch - 1], n);
    return (int)n;
}
bool deep_hold(void) {
    holds++;
    return true;
}
void deep_resume(bool r) {
    resumes++;
    was_held = r;
}
bool deep_set_block(unsigned n) {
    if (n < 1 || n > DEEP_LEN) return false;
    block = (uint16_t)n;
    return true;
}
void deep_info(struct deep_info *i) {
    memset(i, 0, sizeof *i);
    i->block = block;
}
static uint32_t rate = 500000;
void scope_window(struct scope_window *w) { *w = (struct scope_window){852, 20, 300, rate, 8000, false}; }
bool usb_tx_busy(void) { return tx_busy; }

// --- helpers -------------------------------------------------------------------------------------------

static char reply[600];
static size_t reply_len;

static const char *q(const char *line) {
    static char tb[512];
    scpi_out_t out = {.buf = tb, .cap = sizeof tb};
    if (!scpi_execute(line, strlen(line), &out)) return "";
    reply_len = 0;
    memcpy(reply, tb, out.len);
    reply_len = out.len;
    if (out.ext && reply_len + out.ext_len < sizeof reply) {
        memcpy(reply + reply_len, out.ext, out.ext_len);
        reply_len += out.ext_len;
    }
    if (out.tail_nl) reply[reply_len++] = '\n';
    if (reply_len && reply[reply_len - 1] == '\n') reply_len--;
    reply[reply_len] = 0;
    return reply;
}

#define CHECK_Q(cmd, want)                                                                     \
    do {                                                                                       \
        const char *got_ = q(cmd);                                                             \
        checks++;                                                                              \
        if (strcmp(got_, (want)) != 0) {                                                       \
            failures++;                                                                        \
            printf("%s:%d: %s -> \"%s\", want \"%s\"\n", __FILE__, __LINE__, cmd, got_, want); \
        }                                                                                      \
    } while (0)

static void set(const char *line) {
    scpi_out_t out = {.buf = reply, .cap = sizeof reply};
    scpi_execute(line, strlen(line), &out);
    int e = scpi_error_pop();
    CHECK(e == 0);
    if (e) printf("  %s: error %d\n", line, e);
}

static void uart_record(int ch, float spb, const char *text, int parity) {
    struct synth y;
    synth_init(&y, rec[ch - 1], DEEP_LEN, -30, 30, spb / 4, 3);
    synth_hold(&y, 1, 100);
    for (const char *c = text; *c; c++) synth_uart(&y, spb, (uint8_t)*c, 8, parity, 1);
    synth_hold(&y, 1, DEEP_LEN);
}

static bool gate_closed(void) { return false; }

static struct synth ya, yb;
static void both(int a, int b, float d) {
    synth_hold(&ya, a, d);
    synth_hold(&yb, b, d);
}

int main(void) {
    scpi_init("0", "t");
    decode_scpi_register();

    CHECK_Q(":DECode:PROTocol?", "OFF");
    CHECK_Q(":DECode:UART:BAUD?", "AUTO");
    CHECK_Q(":DECode:UART:FORMat?", "8N1");
    CHECK_Q(":DECode:UART:SOURce?", "CH1");
    CHECK_Q(":DECode:UART:POLarity?", "NORMal");

    // UART at 9600 baud, 500 kS/s: detected
    uart_record(1, 500000.0f / 9600, "Hi!\n", 0);
    CHECK_Q(":DECode:UART?", "48 69 21 0A");
    CHECK_Q(":DECode:PROTocol?", "UART");
    CHECK_Q(":DECode:STATus?", "UART,4,500000,9600,-33,33,0,0,OK");
    CHECK_Q(":DECode:LIST?", "110,629,48,0;630,1149,69,0;1151,1670,21,0;1671,2190,0A,0");

    // Set baud, 8E1 with a wrong-parity source (odd), on CH2
    uart_record(2, 500000.0f / 19200, "OK", 1);
    set(":DECode:UART:BAUD 19200");
    set(":DEC:UART:FORM 8E1");
    set(":DECode:UART:SOURce CH2");
    CHECK_Q(":DECode:UART?", "4F? 4B?");
    set(":DECode:UART:FORMat 8O1");
    CHECK_Q(":DECode:UART?", "4F 4B");
    CHECK_Q(":DECode:UART:BAUD?", "19200");
    q(":DECode:UART:FORMat 9N1");
    CHECK(scpi_error_pop() == SCPI_ERR_ILLEGAL_VALUE);
    q(":DECode:UART:FORMat 8");
    CHECK(scpi_error_pop() == SCPI_ERR_ILLEGAL_VALUE);

    // Too few samples per bit: NONE, status SLOW
    set(":DECode:UART:BAUD 200000");
    CHECK_Q(":DECode:UART?", "NONE");
    CHECK_Q(":DECode:STATus?", "UART,0,500000,200000,-33,33,0,0,SLOW");
    set(":DECode:UART:BAUD AUTO");

    // Inverted line on CH1
    set(":DECode:UART:SOURce CH1");
    set(":DECode:UART:FORMat 8N1");
    uart_record(1, 26.0f, "Z", 0);
    for (unsigned i = 0; i < DEEP_LEN; i++) rec[0][i] = (int8_t)-rec[0][i];
    set(":DECode:UART:POLarity INVerted");
    CHECK_Q(":DECode:UART?", "5A");
    set(":DECode:UART:POLarity NORMal");

    // No signal, read failure, busy
    memset(rec[0], 3, DEEP_LEN);
    CHECK_Q(":DECode:UART?", "NONE");
    CHECK_Q(":DECode:STATus?", "UART,0,500000,0,3,3,0,0,NOSIGNAL");
    fail_read = true;
    CHECK_Q(":DECode:UART?", "error");
    CHECK(scpi_error_pop() == SCPI_ERR_EXEC);
    fail_read = false;
    tx_busy = true;
    CHECK(decode_capture() == -1);
    tx_busy = false;

    // I2C: SDA on CH1, SCL on CH2; a write of 0x12 to 0x50, STOP
    synth_init(&ya, rec[0], DEEP_LEN, -40, 40, 1, 2);
    synth_init(&yb, rec[1], DEEP_LEN, -40, 40, 1, 2);
    both(1, 1, 20);
    both(0, 1, 5);
    both(0, 0, 5);
    unsigned bytes[] = {0x50 << 1, 0x12};
    for (int b = 0; b < 2; b++) {
        for (int k = 7; k >= -1; k--) {
            int v = k >= 0 ? (int)(bytes[b] >> k & 1U) : 0;
            both(v, 0, 5);
            both(v, 1, 10);
            both(v, 0, 5);
        }
    }
    both(0, 1, 5);
    both(1, 1, DEEP_LEN);
    holds = resumes = 0;
    CHECK_Q(":DECode:I2C?", "S50W+ 12+P");
    CHECK_Q(":DECode:LIST?", "36,205,A0,52;216,385,12,24");  // flags: START|ADDR|ACK = 0x34, ACK|STOP = 0x18
    CHECK(holds == 1 && resumes == 1 && was_held);
    set(":DECode:I2C:SDA CH2");  // swapped: garbage or nothing, but no crash
    q(":DECode:I2C?");
    set(":DECode:I2C:SDA CH1");
    CHECK_Q(":DECode:I2C:SDA?", "CH1");

    // SPI mode 0 on CLK CH1, data CH2: A5 3C
    synth_init(&ya, rec[0], DEEP_LEN, -40, 40, 0, 0);
    synth_init(&yb, rec[1], DEEP_LEN, -40, 40, 0, 0);
    both(0, 0, 30);
    unsigned w[] = {0xA5, 0x3C};
    for (int i = 0; i < 2; i++) {
        for (int k = 7; k >= 0; k--) {
            both(0, (int)(w[i] >> k & 1U), 4);
            both(1, (int)(w[i] >> k & 1U), 4);
        }
        both(0, 0, 50);
    }
    both(0, 0, DEEP_LEN);
    CHECK_Q(":DECode:SPI?", "A5 3C");
    set(":DECode:SPI:ORDer LSB");
    CHECK_Q(":DECode:SPI?", "A5 3C");  // A5 and 3C are their own bit reverses
    set(":DECode:SPI:ORDer MSB");
    set(":DECode:SPI:MODE 1");
    CHECK_Q(":DECode:SPI:MODE?", "1");
    q(":DECode:SPI?");  // sampled on the falling edge: shifted by half a bit, no check of the values
    q(":DECode:SPI:MODE 4");
    CHECK(scpi_error_pop() == SCPI_ERR_ILLEGAL_VALUE);
    set(":DECode:SPI:MODE 0");

    // Screen labels from the last capture (two SPI words at samples 30-90 and 140-200: before the window)
    struct dec_label l[4];
    CHECK(decode_labels(l, 4) == 0);
    uart_record(1, 500000.0f / 9600, "UUUUUUUUUUUU", 0);
    set(":DECode:PROTocol UART");
    CHECK(decode_capture() == 12);
    unsigned nl = decode_labels(l, 4);
    // Frame 630-1149 starts before the window (852): cut, columns 0-14; back to back, the next shares column 14
    CHECK(nl == 4 && l[0].cut_left && l[0].x0 == 0 && l[0].x1 == 14 && l[1].x0 == 14 && l[1].x1 == 40);

    // Deep memory: 4-byte LE length, then the values
    memset(rec[1], -5, DEEP_LEN);
    scpi_out_t out = {.buf = reply, .cap = sizeof reply};
    CHECK(scpi_execute(":DATa:WAVe:DEPMem:CH2?", 22, &out));
    CHECK(out.len == 4 && (uint8_t)reply[0] == 0x40 && (uint8_t)reply[1] == 0x1F && out.ext == (const uint8_t *)buf &&
          out.ext_len == DEEP_LEN && out.raw && !out.tail_nl && buf[7999] == -5);
    CHECK_Q(":DATa:WAVe:DEPMem:BLOCk?", "600");
    set(":DATa:WAVe:DEPMem:BLOCk 8000");
    CHECK_Q(":DATa:WAVe:DEPMem:BLOCk?", "8000");
    q(":DATa:WAVe:DEPMem:BLOCk 0");
    CHECK(scpi_error_pop() == SCPI_ERR_ILLEGAL_VALUE);

    // Gate closed (the meter screen holds the buffer): no read, decode or list touches it
    decode_scpi_gate(gate_closed);
    unsigned before = reads;
    buf[0] = 42;
    q(":DATa:WAVe:DEPMem:CH1?");
    CHECK(scpi_error_pop() == SCPI_ERR_EXEC);
    q(":DECode:UART?");
    CHECK(scpi_error_pop() == SCPI_ERR_EXEC);
    q(":DECode:LIST?");
    CHECK(scpi_error_pop() == SCPI_ERR_EXEC);
    CHECK(decode_capture() < 0 && reads == before && buf[0] == 42);
    decode_scpi_gate(NULL);
    CHECK_Q(":DECode:PROTocol?", "UART");  // settings still answer

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
