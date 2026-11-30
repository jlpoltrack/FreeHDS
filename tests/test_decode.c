// Host test of src/decode/: thresholding, UART (set and detected baud), I2C, SPI and the screen mapping, on
// synthetic records with noise and slow edges. Prints the samples-per-bit limits it finds.
#include <stdio.h>
#include <string.h>

#include "decode/decode.h"
#include "synth.h"

static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

#define N 8000U
static int8_t raw[N], raw2[N];
static uint8_t bits[(N + 7) / 8], bits2[(N + 7) / 8];
static struct dec_item items[200];
static struct dec_result res = {items, 200, 0, false};

static struct dig to_dig(const int8_t *s, uint8_t *b, bool invert) {
    struct dig_level lv;
    dig_levels(s, N, &lv);
    dig_threshold(s, N, &lv, invert, b);
    return (struct dig){b, N};
}

static const struct uart_fmt F8N1 = {8, UART_PARITY_NONE, 1};

// "Hello, UART" plus all-ones/zeros bytes, after idle; returns the byte count written
static const uint8_t msg[] = "Hello, UART\x00\xFF\x55\xAA";
#define MSG_LEN (sizeof msg - 1)

static void make_uart(float spb, float edge, int noise, const struct uart_fmt *f, unsigned count) {
    struct synth y;
    synth_init(&y, raw, N, -40, 40, edge, noise);
    synth_hold(&y, 1, 37.3f);
    for (unsigned i = 0; i < count; i++) {
        int par = f->parity == UART_PARITY_ODD ? 1 : f->parity == UART_PARITY_EVEN ? 2 : 0;
        synth_uart(&y, spb, msg[i % MSG_LEN] & ((1U << f->bits) - 1), f->bits, par, f->stop);
    }
    synth_hold(&y, 1, (float)N);
}

// Frames that fit the record, all right and in order
static bool uart_ok(float spb, const struct uart_fmt *f, unsigned count) {
    if (res.n == 0) return false;
    for (unsigned i = 0; i < res.n; i++) {
        if (res.item[i].flags || res.item[i].value != (msg[i % MSG_LEN] & ((1U << f->bits) - 1))) return false;
    }
    unsigned frame = 1U + f->bits + (f->parity ? 1U : 0U) + f->stop;
    unsigned fit = (unsigned)((N - 38) / (spb * (float)frame)), want = count < fit ? count : fit;
    return res.n == (int)want || (want == fit && res.n + 1 == (int)want);  // the last may touch the record's end
}

static void test_levels(void) {
    struct dig_level lv;
    memset(raw, 5, N);
    CHECK(!dig_levels(raw, N, &lv));  // flat: no signal
    make_uart(10, 0, 0, &F8N1, 4);
    CHECK(dig_levels(raw, N, &lv));
    CHECK(lv.low == -40 && lv.high == 40 && lv.lo == -10 && lv.hi == 10);
    raw[100] = 127;  // one spike is dropped as an outlier
    raw[200] = -128;
    CHECK(dig_levels(raw, N, &lv) && lv.high == 40 && lv.low == -40);
    for (int inv = 0; inv < 2; inv++) {  // in place, as decode_scpi.c's second channel: the same bits
        make_uart(3, 0.4f, 6, &F8N1, 200);
        dig_levels(raw, N, &lv);
        dig_threshold(raw, N, &lv, inv, bits);
        dig_threshold(raw, N, &lv, inv, (uint8_t *)raw);
        CHECK(!memcmp(bits, raw, sizeof bits));
    }
}

static void test_uart_basic(void) {
    make_uart(10, 0, 0, &F8N1, 20);
    struct dig d = to_dig(raw, bits, false);
    CHECK(uart_decode(&d, 10, &F8N1, &res) == 20);
    CHECK(uart_ok(10, &F8N1, 20));
    CHECK(res.item[0].start == 38 && res.item[0].end == 37 + 100);  // edge at 37.3: first low sample 38
    CHECK(uart_decode(&d, 3, &F8N1, &res) < 0);                       // below UART_MIN_SPB

    // Inverted line (idle low)
    for (unsigned i = 0; i < N; i++) raw[i] = (int8_t)-raw[i];
    d = to_dig(raw, bits, true);
    CHECK(uart_decode(&d, 10, &F8N1, &res) == 20 && uart_ok(10, &F8N1, 20));

    // 8E1 and 7N1, 8O2
    static const struct uart_fmt f8e1 = {8, UART_PARITY_EVEN, 1}, f7n1 = {7, UART_PARITY_NONE, 1},
                                 f8o2 = {8, UART_PARITY_ODD, 2};
    make_uart(9, 2, 4, &f8e1, 30);
    d = to_dig(raw, bits, false);
    uart_decode(&d, 9, &f8e1, &res);
    CHECK(uart_ok(9, &f8e1, 30));
    uart_decode(&d, 9, &(struct uart_fmt){8, UART_PARITY_ODD, 1}, &res);  // wrong parity: every byte flagged
    CHECK(res.n == 30 && (res.item[3].flags & DEC_F_PARITY));
    make_uart(9, 2, 4, &f7n1, 30);
    d = to_dig(raw, bits, false);
    uart_decode(&d, 9, &f7n1, &res);
    CHECK(uart_ok(9, &f7n1, 30));
    make_uart(9, 2, 4, &f8o2, 30);
    d = to_dig(raw, bits, false);
    uart_decode(&d, 9, &f8o2, &res);
    CHECK(uart_ok(9, &f8o2, 30));

    // Stop bit held low (a break): framing error, then decoding resumes
    struct synth y;
    synth_init(&y, raw, N, -40, 40, 0, 0);
    synth_hold(&y, 1, 50);
    synth_uart(&y, 10, 'A', 8, 0, 1);
    synth_hold(&y, 0, 200);
    synth_hold(&y, 1, 30);
    synth_uart(&y, 10, 'B', 8, 0, 1);
    synth_hold(&y, 1, N);
    d = to_dig(raw, bits, false);
    uart_decode(&d, 10, &F8N1, &res);
    CHECK(res.n == 3 && res.item[0].value == 'A' && res.item[1].value == 0 &&
          (res.item[1].flags & DEC_F_FRAMING) && res.item[2].value == 'B' && !res.item[2].flags);
}

// Smallest samples per bit (in 0.5 steps) that decodes every frame, set baud or detected
static float min_spb(float edge_frac, int noise, bool detect) {
    for (float spb = 2.0f; spb <= 16.0f; spb += 0.5f) {
        make_uart(spb, edge_frac * spb, noise, &F8N1, 400);
        struct dig d = to_dig(raw, bits, false);
        float use = spb;
        if (detect) {
            float p = uart_bit_samples(&d);
            if (p <= 0) continue;
            use = p;
        }
        if (use < UART_MIN_SPB) continue;
        if (uart_decode(&d, use, &F8N1, &res) > 0 && uart_ok(spb, &F8N1, 400)) return spb;
    }
    return 99;
}

static void test_uart_limits(void) {
    float clean = min_spb(0, 0, false), slow = min_spb(0.4f, 6, false);
    float aclean = min_spb(0, 0, true), aslow = min_spb(0.4f, 6, true);
    printf("UART min samples per bit: set baud %.1f clean, %.1f slow edges + noise; detected %.1f, %.1f\n",
           (double)clean, (double)slow, (double)aclean, (double)aslow);
    CHECK(clean <= 4.0f && slow <= 4.0f);
    CHECK(aclean <= 5.0f && aslow <= 6.0f);

    // Every spb from 4 up decodes with a set baud, also off-grid ones
    for (float spb = 4.0f; spb < 60.0f; spb += 0.37f) {
        make_uart(spb, 0.3f * spb, 6, &F8N1, 400);
        struct dig d = to_dig(raw, bits, false);
        uart_decode(&d, spb, &F8N1, &res);
        CHECK(uart_ok(spb, &F8N1, 400));
        if (!uart_ok(spb, &F8N1, 400)) {
            unsigned bad = 0;
            while (bad < res.n && !res.item[bad].flags && res.item[bad].value == msg[bad % MSG_LEN]) bad++;
            printf("  spb %.2f: %u frames, first bad %u (%02X flags %X)\n", (double)spb, res.n, bad,
                   bad < res.n ? res.item[bad].value : 0, bad < res.n ? res.item[bad].flags : 0);
        }
    }
    // A 2 % baud error still decodes (10 bits: 0.2 bit of drift by the stop bit)
    make_uart(10.2f, 3, 6, &F8N1, 400);
    struct dig d = to_dig(raw, bits, false);
    uart_decode(&d, 10, &F8N1, &res);
    CHECK(uart_ok(10.2f, &F8N1, 400));
}

static void test_autobaud(void) {
    // 9600 baud at 500 kS/s (1 ms/div): 52.08 samples per bit; 115200 at 2.5 MS/s (200 us/div): 21.7
    static const struct {
        float rate;
        uint32_t baud;
    } cases[] = {{500000, 9600}, {2500000, 115200}, {2500000, 9600}, {25000000, 1000000}, {500000, 19200}};
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        float spb = cases[i].rate / (float)cases[i].baud;
        make_uart(spb, 0.3f * spb, 6, &F8N1, 400);
        struct dig d = to_dig(raw, bits, false);
        float p = uart_bit_samples(&d);
        uint32_t b = uart_snap_baud(cases[i].rate / p);
        CHECK(b == cases[i].baud);
        if (b != cases[i].baud) printf("  autobaud %u at %.0f: got %u (%.2f spb)\n", cases[i].baud,
                                       (double)cases[i].rate, b, (double)p);
    }
    CHECK(uart_snap_baud(9500) == 9600 && uart_snap_baud(9000) == 9000 && uart_snap_baud(117000) == 115200);
    // A single 1-sample glitch in the idle line doesn't set the bit time
    make_uart(20, 4, 0, &F8N1, 50);
    raw[20] = -40;
    struct dig d = to_dig(raw, bits, false);
    float p = uart_bit_samples(&d);
    CHECK(p > 19.5f && p < 20.5f);
}

// --- I2C -----------------------------------------------------------------------------------------------

static struct synth ya, yb;  // SDA, SCL

static void both(int sda, int scl, float dur) {
    synth_hold(&ya, sda, dur);
    synth_hold(&yb, scl, dur);
}

static void i2c_byte(float q, unsigned v, int ack) {  // q: quarter of an SCL period
    for (int k = 7; k >= -1; k--) {
        int b = k >= 0 ? (int)(v >> k & 1U) : !ack;
        both(b, 0, q);
        both(b, 1, 2 * q);
        both(b, 0, q);
    }
}

static void i2c_start(float q) {
    both(1, 1, q);
    both(0, 1, q);
    both(0, 0, q);
}

static void i2c_stop(float q) {
    both(0, 0, q);
    both(0, 1, q);
    both(1, 1, q);
}

static void make_i2c(float q, float edge, int noise) {
    synth_init(&ya, raw, N, -50, 50, edge, noise);
    synth_init(&yb, raw2, N, -50, 50, edge, noise);
    ya.seed = 777;
    both(1, 1, 20);
    i2c_start(q);  // write 0x12, 0x34 to 0x50, then read one byte with a repeated START
    i2c_byte(q, 0x50 << 1, 1);
    i2c_byte(q, 0x12, 1);
    i2c_byte(q, 0x34, 1);
    both(1, 0, q);
    i2c_start(q);
    i2c_byte(q, 0x50 << 1 | 1, 1);
    i2c_byte(q, 0xC3, 0);
    i2c_stop(q);
    both(1, 1, N);
}

static bool i2c_ok(void) {
    static const struct {
        uint8_t v, f;
    } want[] = {
        {0xA0, DEC_F_START | DEC_F_ADDR | DEC_F_ACK},
        {0x12, DEC_F_ACK},
        {0x34, DEC_F_ACK},
        {0xA1, DEC_F_START | DEC_F_ADDR | DEC_F_READ | DEC_F_ACK},
        {0xC3, DEC_F_STOP},
    };
    if (res.n != 5) return false;
    for (unsigned i = 0; i < 5; i++) {
        if (res.item[i].value != want[i].v || res.item[i].flags != want[i].f) return false;
    }
    return true;
}

static void test_i2c(void) {
    make_i2c(10, 3, 5);
    struct dig sda = to_dig(raw, bits, false), scl = to_dig(raw2, bits2, false);
    CHECK(i2c_decode(&sda, &scl, &res) == 5 && i2c_ok());
    for (unsigned i = 0; !i2c_ok() && i < res.n; i++) {
        printf("  i2c %u: %u-%u %02X %02X\n", i, res.item[i].start, res.item[i].end, res.item[i].value,
               res.item[i].flags);
    }
    CHECK(res.item[0].start < res.item[0].end && res.item[1].start > res.item[0].end);
    float qmin = 99;
    for (float q = 0.5f; q <= 8; q += 0.25f) {
        make_i2c(q, q / 2, 4);
        sda = to_dig(raw, bits, false);
        scl = to_dig(raw2, bits2, false);
        i2c_decode(&sda, &scl, &res);
        if (i2c_ok()) {
            qmin = q;
            break;
        }
    }
    printf("I2C min samples per SCL period: %.1f (slow edges + noise)\n", (double)(4 * qmin));
    CHECK(qmin <= 1.0f);
    // Cut short by a STOP after 4 bits: a flagged partial byte
    synth_init(&ya, raw, N, -50, 50, 0, 0);
    synth_init(&yb, raw2, N, -50, 50, 0, 0);
    both(1, 1, 20);
    i2c_start(5);
    for (int k = 0; k < 4; k++) {
        both(1, 0, 5);
        both(1, 1, 10);
        both(1, 0, 5);
    }
    i2c_stop(5);
    both(1, 1, N);
    sda = to_dig(raw, bits, false);
    scl = to_dig(raw2, bits2, false);
    CHECK(i2c_decode(&sda, &scl, &res) == 1 && (res.item[0].flags & DEC_F_FRAMING) && res.item[0].value == 0xF0);
}

// --- SPI -----------------------------------------------------------------------------------------------

static const uint8_t spi_msg[] = {0x9F, 0x00, 0xFF, 0x5A, 0x01, 0x80};

// Clock on raw (CLK), data on raw2; half: samples per half clock period; gaps between words
static void make_spi(int mode, bool lsb, float half, float gap, float edge, int noise, unsigned bits_last) {
    int cpol = mode >> 1, cpha = mode & 1;
    synth_init(&ya, raw, N, -45, 45, edge, noise);
    synth_init(&yb, raw2, N, -45, 45, edge, noise);
    ya.level = cpol;
    yb.seed = 99;
    both(cpol, 0, 30);  // ya = clock, yb = data here
    for (unsigned w = 0; w < sizeof spi_msg; w++) {
        unsigned nb = w + 1 == sizeof spi_msg ? bits_last : 8;
        for (unsigned k = 0; k < nb; k++) {
            int b = (int)(spi_msg[w] >> (lsb ? k : 7 - k) & 1U);
            // Data changes at the bit's start; CPHA 0 samples on the leading edge mid-bit, CPHA 1 on the trailing
            both(cpha ? !cpol : cpol, b, half);
            both(cpha ? cpol : !cpol, b, half);
        }
        both(cpol, 0, gap > 0 ? gap : 0);
    }
    both(cpol, 0, N);
}

static void test_spi(void) {
    for (int mode = 0; mode < 4; mode++) {
        for (int lsb = 0; lsb < 2; lsb++) {
            make_spi(mode, lsb, 4, 40, 1, 4, 8);
            struct dig clk = to_dig(raw, bits, false), dat = to_dig(raw2, bits2, false);
            struct spi_cfg c = {(uint8_t)mode, lsb != 0, 8};
            spi_decode(&clk, &dat, &c, &res);
            bool ok = res.n == sizeof spi_msg;
            for (unsigned i = 0; ok && i < res.n; i++) ok = res.item[i].value == spi_msg[i] && !res.item[i].flags;
            CHECK(ok);
            if (!ok) printf("  SPI mode %d lsb %d: %u words\n", mode, lsb, res.n);
        }
    }
    // Back-to-back words (no gap), 2 samples per half period
    make_spi(0, false, 2, 0, 0.5f, 3, 8);
    struct dig clk = to_dig(raw, bits, false), dat = to_dig(raw2, bits2, false);
    spi_decode(&clk, &dat, &(struct spi_cfg){0, false, 8}, &res);
    CHECK(res.n == sizeof spi_msg && res.item[3].value == 0x5A);
    // Last word cut at 5 bits: flagged
    make_spi(0, false, 4, 40, 1, 0, 5);
    clk = to_dig(raw, bits, false);
    dat = to_dig(raw2, bits2, false);
    spi_decode(&clk, &dat, &(struct spi_cfg){0, false, 8}, &res);
    CHECK(res.n == sizeof spi_msg && (res.item[5].flags & DEC_F_FRAMING) && res.item[5].value == 0x80);
    CHECK(spi_decode(&clk, &dat, &(struct spi_cfg){4, false, 8}, &res) < 0);
}

static void test_visible(void) {
    struct dec_item it[] = {{100, 199, 1, 0}, {900, 1100, 2, 0}, {5000, 5100, 3, 0}, {6990, 7100, 4, 0},
                            {7200, 7300, 5, 0}};
    struct dec_result r = {it, 5, 5, false};
    struct dec_label l[8];
    // 1 ms/div: window from 999 - 147 = 852, 20 samples per column, 300 columns (852 .. 6851)
    unsigned n = dec_visible(&r, 852, 20, 300, l, 8);
    CHECK(n == 2);
    CHECK(l[0].value == 2 && l[0].x0 == 2 && l[0].x1 == 12 && !l[0].cut_left && !l[0].cut_right);
    CHECK(l[1].value == 3 && l[1].x0 == 207 && l[1].x1 == 212);
    n = dec_visible(&r, 1000, 20, 300, l, 8);  // 1000 .. 6999
    CHECK(n == 3 && l[0].cut_left && l[0].x0 == 0 && l[0].x1 == 5 && l[2].value == 4 && l[2].cut_right &&
          l[2].x1 == 299);
    CHECK(dec_visible(&r, 1000, 20, 300, l, 1) == 1);
}

int main(void) {
    test_levels();
    test_uart_basic();
    test_uart_limits();
    test_autobaud();
    test_i2c();
    test_spi();
    test_visible();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
