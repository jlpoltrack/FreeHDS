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
static uint32_t rate = 500000;
void scope_window(struct scope_window *w) { *w = (struct scope_window){852, 20, 300, rate, 8000, false, -147, 3967, 4031, 4033, 0}; }
bool usb_tx_busy(void) { return tx_busy; }

// --- helpers -------------------------------------------------------------------------------------------

static char reply[600];
static size_t reply_len;

static bool exec(const char *line, scpi_out_t *out) {  // scpi_execute parses in place
    static char lb[SCPI_LINE_MAX + 1];
    size_t n = strlen(line);
    if (n >= sizeof lb) return false;
    memcpy(lb, line, n + 1);
    return scpi_execute(lb, n, out);
}

static const char *q(const char *line) {
    static char tb[512];
    scpi_out_t out = {.buf = tb, .cap = sizeof tb};
    if (!exec(line, &out)) return "";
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

#define CHECK_STR(got, want)                                                       \
    do {                                                                           \
        const char *g_ = (got);                                                    \
        checks++;                                                                  \
        if (strcmp(g_, (want)) != 0) {                                             \
            failures++;                                                            \
            printf("%s:%d: \"%s\", want \"%s\"\n", __FILE__, __LINE__, g_, want); \
        }                                                                          \
    } while (0)

static void set(const char *line) {
    scpi_out_t out = {.buf = reply, .cap = sizeof reply};
    exec(line, &out);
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

// DEC:PROT <p>, the screen's capture, then DEC:DATA?: the items' text column joined by spaces ("48 69 0A"), "NONE" for none, "error" for NAN
static char dec_text[256], dec_rows[512];
static const char *dec(const char *proto) {
    char line[48];
    snprintf(line, sizeof line, ":DECode:PROTocol %s", proto);
    set(line);
    decode_capture();  // as the scope screen does every DECODE_MS while a protocol is on
    const char *r = q(":DECode:DATA?");
    if (!strncmp(r, "NAN", 3)) return "error";
    if (r[0] != '#') return "bad block";
    int d = r[1] - '0';
    const char *p = r + 2 + d;
    size_t t = 0, w = 0;
    dec_text[0] = dec_rows[0] = 0;
    while (*p) {  // "start,end,value,flags,text\n"
        const char *e = strchr(p, '\n');
        if (!e) e = p + strlen(p);
        const char *last = p;
        for (const char *c = p; c < e; c++)
            if (*c == ',') last = c + 1;
        t += (size_t)snprintf(dec_text + t, sizeof dec_text - t, "%s%.*s", t ? " " : "", (int)(e - last), last);
        w += (size_t)snprintf(dec_rows + w, sizeof dec_rows - w, "%s%.*s", w ? ";" : "", (int)(last - 1 - p), p);
        p = *e ? e + 1 : e;
    }
    return t ? dec_text : "NONE";
}

int main(void) {
    scpi_init("0", "t");
    decode_scpi_register();

    CHECK_Q(":DECode:PROTocol?", "OFF");
    CHECK_Q(":DECode:UART:BAUD?", "AUTO");
    CHECK_Q(":DECode:UART:BITS?", "8");
    CHECK_Q(":DECode:UART:PARity?", "NONE");
    CHECK_Q(":DECode:UART:STOP?", "1");
    CHECK_Q(":DECode:STATe?", "0");
    CHECK_Q(":DECode:UART:SOURce?", "CHAN1");
    CHECK_Q(":DECode:UART:POLarity?", "NORM");

    // UART at 9600 baud, 500 kS/s: detected
    uart_record(1, 500000.0f / 9600, "Hi!\n", 0);
    CHECK_STR(dec("UART"), "48 69 21 0A");
    CHECK_STR(dec_rows, "110,629,48,0;630,1149,69,0;1151,1670,21,0;1671,2190,0A,0");
    CHECK_Q(":DECode:PROTocol?", "UART");
    CHECK_Q(":DECode:STATe?", "1");
    CHECK_Q(":DECode:RESult?", "OK,UART,4,500000,9600,-33,33,0,0,0");
    set(":DECode:STATe OFF");
    CHECK_Q(":DECode:PROTocol?", "OFF");
    q(":DECode:DATA?");
    CHECK(scpi_error_pop() == -221);
    set(":DECode:STATe ON");  // the protocol it had
    CHECK_Q(":DECode:PROTocol?", "UART");
    CHECK_Q(":DECode:DATA?", "NAN");  // a setting changed: no result until the next decode
    CHECK(scpi_error_pop() == -230);
    CHECK_Q(":DECode:RESult?", "NONE,UART,4,500000,9600,-33,33,0,0,0");

    // Set baud, 8E1 with a wrong-parity source (odd), on CH2
    uart_record(2, 500000.0f / 19200, "OK", 1);
    set(":DECode:UART:BAUD 19200");
    set(":DEC:UART:PAR EVEN");
    set(":DECode:UART:SOURce CHANnel2");
    CHECK_STR(dec("UART"), "4F? 4B?");
    set(":DECode:UART:PARity ODD");
    CHECK_STR(dec("UART"), "4F 4B");
    CHECK_Q(":DECode:UART:BAUD?", "19200");
    q(":DECode:UART:BITS 9");
    CHECK(scpi_error_pop() == -222);
    q(":DECode:UART:STOP 1.5");
    CHECK(scpi_error_pop() == -241);
    q(":DECode:UART:PARity MARK");
    CHECK(scpi_error_pop() == -241);
    q(":DECode:UART:PARity MAYBE");
    CHECK(scpi_error_pop() == SCPI_ERR_ILLEGAL_VALUE);

    // Too few samples per bit: NONE, status SLOW
    set(":DECode:UART:BAUD 200000");
    CHECK_STR(dec("UART"), "NONE");
    CHECK_Q(":DECode:RESult?", "SLOW,UART,0,500000,200000,-33,33,0,0,0");
    set(":DECode:UART:BAUD AUTO");

    // Inverted line on CH1
    set(":DECode:UART:SOURce CHAN1");
    set(":DECode:UART:PARity NONE");
    uart_record(1, 26.0f, "Z", 0);
    for (unsigned i = 0; i < DEEP_LEN; i++) rec[0][i] = (int8_t)-rec[0][i];
    set(":DECode:UART:POLarity INVerted");
    CHECK_STR(dec("UART"), "5A");
    set(":DECode:UART:POLarity NORMal");

    // No signal, read failure, busy
    memset(rec[0], 3, DEEP_LEN);
    CHECK_STR(dec("UART"), "NONE");
    CHECK_Q(":DECode:RESult?", "NOSIGNAL,UART,0,500000,0,3,3,0,0,0");
    fail_read = true;
    CHECK_STR(dec("UART"), "error");
    CHECK(scpi_error_pop() == -230);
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
    CHECK_STR(dec("I2C"), "S50W+ 12+P");
    CHECK_STR(dec_rows, "36,205,A0,52;216,385,12,24");  // flags: START|ADDR|ACK = 0x34, ACK|STOP = 0x18
    CHECK(holds == 1 && resumes == 1 && was_held);
    set(":DECode:I2C:SDA CHANnel2");  // swapped: garbage or nothing, but no crash
    dec("I2C");
    set(":DECode:I2C:SDA CHANnel1");
    CHECK_Q(":DECode:I2C:SDA?", "CHAN1");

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
    CHECK_STR(dec("SPI"), "A5 3C");
    set(":DECode:SPI:BITOrder LSBFirst");
    CHECK_Q(":DECode:SPI:BITOrder?", "LSBF");
    CHECK_STR(dec("SPI"), "A5 3C");  // A5 and 3C are their own bit reverses
    set(":DECode:SPI:BITOrder MSBF");
    CHECK_Q(":DECode:SPI:SCLK?", "CHAN1");
    set(":DECode:SPI:MODE 1");
    CHECK_Q(":DECode:SPI:MODE?", "1");
    dec("SPI");  // sampled on the falling edge: shifted by half a bit, no check of the values
    q(":DECode:SPI:MODE 4");
    CHECK(scpi_error_pop() == -222);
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

    // Gate closed (the meter screen holds the buffer): no read, decode or list touches it
    decode_scpi_gate(gate_closed);
    unsigned before = reads;
    buf[0] = 42;
    CHECK_STR(dec("UART"), "error");
    CHECK(scpi_error_pop() == -230);
    CHECK(decode_capture() < 0 && reads == before && buf[0] == 42);
    decode_scpi_gate(NULL);
    CHECK_Q(":DECode:PROTocol?", "UART");  // settings still answer

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
