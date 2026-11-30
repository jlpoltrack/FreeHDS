// Serial decoders on a captured record: UART, I2C, SPI. Hardware-free (tests/test_decode.c): they work on
// thresholded 1-bit traces, made from the deep read's signed 8-bit samples by dig_threshold().
#ifndef DECODE_H
#define DECODE_H

#include <stdbool.h>
#include <stdint.h>

// --- digital traces ------------------------------------------------------------------------------------

struct dig {
    const uint8_t *bits;  // sample i is bit (i & 7) of bits[i >> 3]
    uint32_t n;
};

static inline int dig_at(const struct dig *d, uint32_t i) { return d->bits[i >> 3] >> (i & 7) & 1; }
uint32_t dig_find(const struct dig *d, uint32_t from, int level);  // first i >= from at level; n if none

#define DIG_MIN_SWING 6  // counts (0.24 div): less is taken as no signal

struct dig_level {
    int low, high;  // signal levels: the extremes after dropping n/2000 outliers at each end
    int lo, hi;     // switching thresholds: mid-level -/+ an eighth of the swing (at least 1 count)
};

// Levels and thresholds of a record; false if its swing is below DIG_MIN_SWING
bool dig_levels(const int8_t *s, uint32_t n, struct dig_level *lv);
// Comparator with hysteresis: goes high above hi, low below lo; invert flips the result.
// bits needs (n + 7) / 8 bytes.
void dig_threshold(const int8_t *s, uint32_t n, const struct dig_level *lv, bool invert, uint8_t *bits);

// --- results -------------------------------------------------------------------------------------------

enum {
    DEC_F_FRAMING = 1U << 0,  // UART stop bit low; I2C/SPI byte cut short (START, STOP, gap or record end)
    DEC_F_PARITY = 1U << 1,   // UART parity wrong
    DEC_F_START = 1U << 2,    // I2C: a START (or repeated START) came before this byte
    DEC_F_STOP = 1U << 3,     // I2C: a STOP followed this byte
    DEC_F_ACK = 1U << 4,      // I2C: acknowledged (SDA low on the 9th clock)
    DEC_F_ADDR = 1U << 5,     // I2C: address byte (value holds address << 1 | R/W)
    DEC_F_READ = 1U << 6,     // I2C: address byte with R/W = 1
};

struct dec_item {
    uint16_t start, end;  // record samples: first and last of the frame
    uint8_t value, flags;
};

struct dec_result {
    struct dec_item *item;
    uint16_t cap, n;
    bool overflow;  // more frames than cap: the rest were dropped
};

void dec_reset(struct dec_result *r);
void dec_push(struct dec_result *r, uint32_t start, uint32_t end, uint8_t value, uint8_t flags);

// --- UART ----------------------------------------------------------------------------------------------

enum uart_parity { UART_PARITY_NONE, UART_PARITY_ODD, UART_PARITY_EVEN };

struct uart_fmt {
    uint8_t bits;  // 5-8
    enum uart_parity parity;
    uint8_t stop;  // 1 or 2
};

#define UART_MIN_SPB 4.0f  // samples per bit below which uart_decode() refuses (tests: 4 decodes cleanly)

// Frames of an idle-high trace (invert before if the line idles low), spb samples per bit
int uart_decode(const struct dig *d, float spb, const struct uart_fmt *f, struct dec_result *r);
// Samples per bit from the shortest pulses, refined over all pulses; 0 if none found
float uart_bit_samples(const struct dig *d);
// Nearest standard baud rate within 3 %, else the rounded estimate
uint32_t uart_snap_baud(float baud);

// --- I2C -----------------------------------------------------------------------------------------------

int i2c_decode(const struct dig *sda, const struct dig *scl, struct dec_result *r);

// --- SPI -----------------------------------------------------------------------------------------------

struct spi_cfg {
    uint8_t mode;  // 0-3: CPOL = bit 1, CPHA = bit 0; data is taken on the rising clock in modes 0 and 3
    bool lsb_first;
    uint8_t bits;  // per word, 1-8
};

// No chip select: a word starts at the first clock edge after a gap of more than 2.5 clock periods
int spi_decode(const struct dig *clk, const struct dig *data, const struct spi_cfg *c, struct dec_result *r);

// --- screen --------------------------------------------------------------------------------------------

struct dec_label {
    uint16_t x0, x1;  // columns, 0 .. columns - 1, clipped to the window
    uint8_t value, flags;
    bool cut_left, cut_right;  // the frame continues outside the window
};

// Frames overlapping the window: column c shows samples start + c * step .. + step - 1
unsigned dec_visible(const struct dec_result *r, int32_t start, uint32_t step, uint32_t columns,
                     struct dec_label *out, unsigned max);

#endif
