// The DMA receive ring's logic (src/uart_rx.c) on a fake DMA channel: the remaining-count register counting down and
// reloading, the transfer-complete flag set at each wrap and cleared by the poll, bytes written behind the CPU's back.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "line_rx.h"
#include "uart_rx.h"

static int fails;
#define CHECK(c)                                              \
    do {                                                      \
        if (!(c)) {                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                          \
        }                                                     \
    } while (0)

#define SIZE 16U

static struct {
    uint8_t mem[SIZE];
    uint32_t pos;  // where the DMA writes next
    bool tc;       // the channel's transfer-complete flag
} dma;

static struct uart_rx rx;
static char got[4096];
static unsigned ngot;
static bool last_error;
static unsigned errors_seen;

static void sink(char c, bool error) {
    if (ngot < sizeof got) got[ngot++] = c;
    last_error = error;
    if (error) errors_seen++;
}

static void reset(void) {
    memset(&dma, 0, sizeof dma);
    uart_rx_init(&rx, dma.mem, SIZE);
    ngot = errors_seen = 0;
}

static void hw_write(const char *s, size_t n) {  // the USART receives, the DMA stores
    for (size_t i = 0; i < n; i++) {
        dma.mem[dma.pos] = (uint8_t)s[i];
        if (++dma.pos == SIZE) {
            dma.pos = 0;
            dma.tc = true;
        }
    }
}

// One pass as uart_dma_poll does it: count from the register (SIZE - pos, reloading), flag read and cleared
static uint32_t pass(bool bad, bool over) {
    uint32_t cnt = SIZE - dma.pos;
    bool tc = dma.tc;
    dma.tc = false;
    return uart_rx_poll(&rx, cnt, tc, bad, over, sink);
}

static void test_basic(void) {
    reset();
    CHECK(pass(false, false) == 0);
    hw_write("abc", 3);
    CHECK(pass(false, false) == 3 && !strncmp(got, "abc", 3) && rx.st.rx_n == 3);
    CHECK(pass(false, false) == 0);
    hw_write("de", 2);
    CHECK(pass(false, false) == 2 && !strncmp(got, "abcde", 5));
    CHECK(rx.st.over_n == 0 && rx.st.bad_n == 0);
}

static void test_wrap(void) {
    reset();
    hw_write("0123456789AB", 12);
    CHECK(pass(false, false) == 12);
    ngot = 0;
    hw_write("CDEFGHIJ", 8);  // 4 to the end, the flag, 4 from the start
    CHECK(dma.tc);
    CHECK(pass(false, false) == 8 && ngot == 8 && !strncmp(got, "CDEFGHIJ", 8));
    CHECK(rx.st.over_n == 0);
    // the ring ends exactly at the end: the count reloads to SIZE (head 0) and the flag is set
    ngot = 0;
    hw_write("KLMNOPQRSTUV", 12);
    CHECK(dma.pos == 0 && dma.tc);
    CHECK(pass(false, false) == 12 && !strncmp(got, "KLMNOPQRSTUV", 12) && rx.st.over_n == 0);
}

static void test_full_and_lap(void) {
    // A lap between two passes cannot be told from the count alone: the flag against the pointers gives it away
    reset();
    hw_write("0123", 4);
    pass(false, false);
    ngot = 0;
    hw_write("ABCDEFGHIJKLMNOPQRST", 20);  // 20 bytes into 16: the oldest 4 are gone
    pass(false, false);
    CHECK(rx.st.over_n == 1);  // counted; what is there is delivered (the line CRCs and line_rx's drop-whole cope)
    // exactly SIZE bytes: head back at the tail, the flag set: counted too
    reset();
    hw_write("0123", 4);
    pass(false, false);
    hw_write("ABCDEFGHIJKLMNOP", 16);
    CHECK(pass(false, false) == 0 && rx.st.over_n == 1);
    // the pass after it carries on from where the pointers are
    hw_write("xy", 2);
    CHECK(pass(false, false) == 2);
}

static void test_flags(void) {
    reset();
    hw_write("abcd", 4);
    CHECK(pass(true, false) == 4 && last_error && errors_seen == 1 && rx.st.bad_n == 1);  // only the last byte carries it
    hw_write("ef", 2);
    pass(false, true);
    CHECK(!last_error && rx.st.over_n == 1);
    hw_write("g", 1);
    pass(true, true);
    CHECK(rx.st.bad_n == 2 && rx.st.over_n == 2);
    // a flag with nothing to deliver is counted and no byte is blamed
    uint32_t before = errors_seen;
    pass(true, false);
    CHECK(errors_seen == before && rx.st.bad_n == 3);
    // a wrap seen without the flag (read across the wrap): counted, delivered
    reset();
    hw_write("0123456789AB", 12);
    pass(false, false);
    hw_write("CDEFGHIJ", 8);
    dma.tc = false;
    CHECK(pass(false, false) == 8 && rx.st.over_n == 1);
}

// Into a line receiver: a damaged byte at the end of a batch drops that line only
static struct line_rx lr;
static void to_lines(char c, bool error) { line_rx_byte(&lr, c, error); }

static void test_lines(void) {
    reset();
    memset(&lr, 0, sizeof lr);
    hw_write("*IDN?\n", 6);
    uart_rx_poll(&rx, SIZE - dma.pos, false, false, false, to_lines);
    CHECK(line_rx_peek(&lr) && !strcmp(line_rx_peek(&lr), "*IDN?"));
    line_rx_release(&lr);
    hw_write("BAD", 3);
    uart_rx_poll(&rx, SIZE - dma.pos, false, true, false, to_lines);  // the batch's last byte is damaged
    hw_write("\n*OPC\n", 6);
    uart_rx_poll(&rx, SIZE - dma.pos, dma.tc, false, false, to_lines);
    CHECK(lr.lost == 1);
    CHECK(line_rx_peek(&lr) && !strcmp(line_rx_peek(&lr), "*OPC"));
}

// A long random stream, polled at random: every byte arrives once, in order, nothing counted, as long as no pass
// finds more than SIZE - 1 bytes waiting
static unsigned seq;
static void check_sink(char c, bool error) {
    CHECK(c == (char)('a' + seq % 26) && !error);
    seq++;
}

static void test_stream(void) {
    reset();
    seq = 0;
    unsigned sent = 0;
    srand(7);
    for (int round = 0; round < 20000; round++) {
        size_t n = (size_t)(rand() % 12);
        char b[12];
        for (size_t i = 0; i < n; i++) b[i] = (char)('a' + (sent + i) % 26);
        hw_write(b, n);
        sent += (unsigned)n;
        uint32_t waiting = (dma.pos + SIZE - rx.tail) % SIZE;
        if (waiting >= 4 || rand() % 3 == 0) {  // at most 3 left over plus 11 written: never a lap
            uint32_t cnt = SIZE - dma.pos;
            bool tc = dma.tc;
            dma.tc = false;
            uart_rx_poll(&rx, cnt, tc, false, false, check_sink);
        }
    }
    uint32_t cnt = SIZE - dma.pos;
    uart_rx_poll(&rx, cnt, dma.tc, false, false, check_sink);
    CHECK(seq == sent && rx.st.rx_n == sent);
    CHECK(rx.st.over_n == 0);
}

int main(void) {
    test_basic();
    test_wrap();
    test_full_and_lap();
    test_flags();
    test_lines();
    test_stream();
    printf("%s\n", fails ? "uart_rx: FAILED" : "uart_rx: OK");
    return fails != 0;
}
