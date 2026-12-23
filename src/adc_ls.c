#include "adc_ls.h"

#include "board.h"
#include "fpga.h"
#include "hot.h"
#include "log.h"

#define R_LS_CLOCK 0x50U
#define LS_PLL 1U       // the ADC's PLL runs
#define LS_CORE 2U      // the core onto its clock
#define LS_LOCKED 0x10U
#define LS_GOOD 0x20U
#define LS_TAKEN 0x40U
#define LS_STEADY 0x80U
#define R_LS_CTL 0x53U
#define LS_SENDING 0x8000U
#define R_LS_LOW 0x58U
#define R_LS_ADC 0x59U
#define R_LS_CHIP 0x5AU

#define CLOCK_WAIT_MS 500U  // for the ADC's clock after its set-up, and for the core on it
#define WATCH_MS 10U
#define CALM_MS 60000U      // on this long, a stopped clock counts as the first again

// The clock chip's eight words as stock sends them, register 7 first: 1 GSa/s
static const uint32_t chip[8] = {0x02D0F087U, 0x030C0006U, 0x00400005U, 0x002031FCU,
                                 0x0080801BU, 0x0006B342U, 0x00007FF9U, 0x01F40000U};
// F9's steps after them: the converter held, reset, let go; each with its pause
static const struct {
    uint8_t value, ms;
} ctl[] = {{6, 1}, {1, 10}, {0, 12}};
// To switch it off: the same eight words with the power-down bit of register 2 set, then these, 10 ms apart
#define CHIP_OFF 0x20U
static const uint8_t ctl_off[4] = {1, 0, 1, 6};

// The converter's registers, a half after the other: CH2's is half 0. 29 is the clock's delays (DELAY below)
static const struct {
    uint8_t reg;
    uint16_t value;
} setup[] = {{0x12, 0x4ADD}, {0x29, 0},      {0x2A, 0x3C26}, {0x30, 0x0007}, {0x13, 0x8038}, {0x08, 0xE600},
             {0x24, 0x0127}, {0x2D, 0x0044}, {0x15, 0x0103}, {0x02, 0x0600}, {0x05, 0x0600}, {0x08, 0xE600},
             {0x0B, 0x0600}, {0x0E, 0x0600}, {0x0F, 0x4008}};
#define SETUP_N (sizeof setup / sizeof setup[0])

// The gain's 128 steps in stock's order, coarse in bits 6:4 and fine in 3:0, as registers 02 to 0E take them; 11 has
// the same bits in other places
static const uint8_t gains[128] = {
    0x38, 0x28, 0x18, 0x08, 0x78, 0x39, 0x68, 0x29, 0x58, 0x19, 0x48, 0x09, 0x79, 0x3A, 0x69, 0x2A, 0x59, 0x1A, 0x49,
    0x0A, 0x7A, 0x3B, 0x6A, 0x2B, 0x5A, 0x1B, 0x4A, 0x0B, 0x7B, 0x3C, 0x6B, 0x2C, 0x5B, 0x1C, 0x4B, 0x0C, 0x7C, 0x3D,
    0x6C, 0x2D, 0x5C, 0x1D, 0x4C, 0x0D, 0x7D, 0x3E, 0x6D, 0x2E, 0x5D, 0x1E, 0x4D, 0x0E, 0x7E, 0x3F, 0x6E, 0x2F, 0x5E,
    0x1F, 0x0F, 0x4E, 0x30, 0x7F, 0x20, 0x6F, 0x10, 0x5F, 0x00, 0x4F, 0x31, 0x70, 0x21, 0x60, 0x11, 0x50, 0x01, 0x40,
    0x32, 0x71, 0x22, 0x61, 0x12, 0x51, 0x02, 0x41, 0x33, 0x72, 0x23, 0x62, 0x13, 0x52, 0x03, 0x42, 0x34, 0x73, 0x24,
    0x63, 0x14, 0x53, 0x04, 0x43, 0x35, 0x74, 0x25, 0x64, 0x15, 0x54, 0x05, 0x36, 0x44, 0x75, 0x26, 0x65, 0x16, 0x55,
    0x06, 0x37, 0x45, 0x76, 0x27, 0x66, 0x17, 0x56, 0x07, 0x46, 0x77, 0x67, 0x57, 0x47};
static const uint8_t gain_regs[6] = {0x02, 0x05, 0x08, 0x0B, 0x0E, 0x11};

enum step { CHIP, CTL = CHIP + 16, LIMITS = CTL + 3, SETUP = LIMITS + 2, LAST = SETUP + 2 * SETUP_N, GAINS = LAST + 4,
            PLL, CORE, UP, DOWN, ASLEEP = DOWN + 12 };

static struct {
    enum adc_ls_state state;
    enum step step;
    uint32_t next, since;   // the next step's time; when this one, or being on, began
    uint8_t tries;
    uint8_t phase;          // of the pattern at a record's first sample
    uint8_t trim[2];        // of half 0, CH2's, and half 1, CH1's
    uint8_t left[2];        // of their six words
    bool known[2];
    uint32_t more[8];       // the bench's words to go, the next one first
    uint8_t more_n;
    bool pattern;
    uint32_t more_at, pattern_at;
    uint16_t delay[2];      // register 29 as a start sends it, by half
} ls;

static void send(uint8_t reg, uint32_t word) {
    fpga_write(R_LS_LOW, (uint16_t)word);
    fpga_write(reg, (uint16_t)(word >> 16));
}
static void adc(unsigned half, uint8_t reg, uint16_t value) { send(R_LS_ADC, half << 24 | (uint32_t)reg << 16 | value); }

// Register 29's bits 6:1, two delays of three bits of the converter's clock against its data. Measured with our image on one
// HDS2202S (2026-12-23, docs/hds2202s.md): 3 and 3 is the middle of what both channels read without an error. The record's
// value (1EA) is what stock's calibration found for its own image's paths, so it isn't used
#define DELAY (3U << 3 | 3U)
#define DELAYS (uint16_t)(0xD101U | DELAY << 1)

SLOW static void restart(void) {
    fpga_write(R_LS_CLOCK, 0);
    ls.state = ADC_LS_STARTING;
    ls.step = CHIP;
    ls.next = board_millis();
    for (unsigned h = 0; h < 2; h++) ls.left[h] = ls.known[h] ? 6U : 0U;
    ls.more_n = 0;
}

SLOW void adc_ls_start(void) {
    ls.tries = 0;
    ls.pattern = false;
    ls.delay[0] = ls.delay[1] = DELAYS;
    restart();
}

// The core back on its own clock first; a record in memory stays
SLOW void adc_ls_sleep(void) {
    if (ls.state != ADC_LS_ON) return;
    fpga_write(R_LS_CLOCK, 0);
    ls.state = ADC_LS_OFF;
    ls.step = DOWN;
    ls.next = board_millis();
}

enum adc_ls_state adc_ls_state(void) { return ls.state; }

void adc_ls_gain(int ch, uint16_t trim) {
    unsigned h = ch == 1 ? 1U : 0U;
    uint8_t t = (uint8_t)(trim > 127U ? 127U : trim);
    if (ls.known[h] && ls.trim[h] == t) return;
    ls.trim[h] = t;
    ls.known[h] = true;
    ls.left[h] = 6;
}

bool adc_ls_busy(void) { return ls.state == ADC_LS_STARTING || ls.left[0] || ls.left[1] || ls.more_n; }

// Its words, one a WORD_MS as stock paces them
#define WORD_MS 9U
SLOW static bool queue(const uint32_t *w, unsigned count) {
    if (ls.state != ADC_LS_ON || ls.more_n + count > sizeof ls.more / sizeof ls.more[0]) return false;
    for (unsigned i = 0; i < count; i++) ls.more[ls.more_n++] = w[i];
    return true;
}
SLOW bool adc_ls_pattern(bool on) {
    static const uint32_t words[2][6] = {{0x006C0000U, 0x016C0000U, 0x001E0127U, 0x011E0127U},
                                         {0x006C0004U, 0x0070827DU, 0x001E8127U, 0x016C0004U, 0x0170827DU, 0x011E8127U}};
    if (!queue(words[on], on ? 6U : 4U)) return false;
    ls.pattern = on;
    ls.pattern_at = board_millis();
    return true;
}
bool adc_ls_pattern_on(void) { return ls.pattern; }
// By a start of its own: changed while the converter runs, its clock jumps, and now and then some of its eight wires then run a
// sample or more off the others until its next reset (measured, docs/hds2202s.md)
SLOW bool adc_ls_delays(unsigned ch1, unsigned ch2) {
    if (ch1 > 0x3FU || ch2 > 0x3FU || ls.state != ADC_LS_ON || ls.more_n) return false;
    ls.delay[1] = (uint16_t)((DELAYS & ~0x7EU) | ch1 << 1), ls.delay[0] = (uint16_t)((DELAYS & ~0x7EU) | ch2 << 1);
    restart();
    return true;
}
SLOW unsigned adc_ls_delay(int ch) { return ls.delay[ch == 1] >> 1 & 0x3FU; }
// The pattern as the board sends it: 82 five times, 7D five times. The bits a sample has off, i samples from an 82's first
#define PERIOD 10U
static unsigned pattern_off(int8_t v, uint32_t i) { return (uint8_t)v ^ 0x80U ^ (i % PERIOD < PERIOD / 2U ? 0x82U : 0x7DU); }
SLOW void adc_ls_lanes(const int8_t *v, unsigned n, uint32_t first, uint32_t wrong[8]) {
    unsigned least = ~0U;
    for (unsigned p = 0; first == 0 && p < PERIOD; p++) {
        unsigned off = 0;
        for (unsigned i = 0; i < n; i++) off += (unsigned)__builtin_popcount(pattern_off(v[i], i + p));
        if (off < least) least = off, ls.phase = (uint8_t)p;
    }
    for (unsigned i = 0; i < n; i++) {
        unsigned x = pattern_off(v[i], first + i + ls.phase);
        for (unsigned b = 0; x; b++, x >>= 1) wrong[b] += x & 1U;
    }
}
SLOW void adc_ls_bench_end(void) {
    if (ls.state != ADC_LS_ON && ls.state != ADC_LS_STARTING) return;
    if (adc_ls_delay(1) != DELAY || adc_ls_delay(2) != DELAY) adc_ls_start();
    else if (ls.state == ADC_LS_STARTING) ls.pattern = false;  // it isn't sent yet
    else if (ls.pattern) (void)adc_ls_pattern(false);
}
SLOW static void more_word(uint32_t now) {
    if (now - ls.more_at < WORD_MS) return;
    ls.more_at = now;
    send(R_LS_ADC, ls.more[0]);
    ls.more_n--;
    for (unsigned i = 0; i < ls.more_n; i++) ls.more[i] = ls.more[i + 1U];
}

unsigned adc_ls_slips(void) { return fpga_read(R_LS_CLOCK) >> 8; }

// The next word of a gain, CH1's first; false with none left
static bool gain_word(void) {
    for (unsigned h = 2; h-- > 0;) {
        if (!ls.left[h]) continue;
        unsigned k = 6U - ls.left[h]--, g = gains[ls.trim[h]];
        adc(h, gain_regs[k], (uint16_t)(k < 5U ? 0x0600U | g : 0x200EU | (g >> 4) << 9 | (g & 8U) << 5 | (g & 7U) << 5));
        return true;
    }
    return false;
}

// A step of the start, or of switching it off, and the pause after it, ms: stock's, which are longer than the words take
SLOW static uint32_t step(void) {
    unsigned s = ls.step;
    if (s >= DOWN + 8U) {
        fpga_write(R_LS_CTL, ctl_off[(s - DOWN - 8U) & 3U]);
        return 10;
    }
    if (s >= DOWN) {
        uint32_t w = chip[s - DOWN];
        send(R_LS_CHIP, (w & 7U) == 2U ? w | CHIP_OFF : w);
        return s == DOWN + 7U ? 16U : 11U;
    }
    if (s < CTL) {
        send(R_LS_CHIP, chip[(s - CHIP) & 7U]);
        return s == CTL - 1U ? 38U : 11U;  // the last pause longer: its PLL settles
    }
    if (s < LIMITS) {
        fpga_write(R_LS_CTL, ctl[s - CTL].value);
        return ctl[s - CTL].ms;
    }
    if (s < SETUP) {
        adc(s - LIMITS, 0x2E, 0xFFFF);
        return 9;
    }
    if (s < LAST) {
        unsigned half = (s - SETUP) / SETUP_N, k = (s - SETUP) % SETUP_N;
        adc(half, setup[k].reg, setup[k].reg == 0x29U ? ls.delay[half] : setup[k].value);
        return s == LAST - 1U ? 150U : 9U;
    }
    unsigned k = s - LAST;  // the pattern it can send instead of samples: off
    adc(k & 1U, k < 2U ? 0x6C : 0x1E, k < 2U ? 0U : 0x0127U);
    return 14;
}

// No clock, or not the core's: again from the beginning, at most ADC_LS_TRIES times
SLOW static void give_up(const char *what, uint16_t state) {
    ls.tries++;
    log_printf("the ADC: %s (LS_CLOCK %04X), start %u of %u", what, state, ls.tries, ADC_LS_TRIES);
    if (ls.tries < ADC_LS_TRIES) {
        restart();
        return;
    }
    fpga_write(R_LS_CLOCK, 0);
    ls.state = ADC_LS_FAILED;
}

void adc_ls_poll(void) {
    if (ls.state != ADC_LS_STARTING && ls.state != ADC_LS_ON && (ls.step < DOWN || ls.step >= ASLEEP)) return;
    uint32_t now = board_millis();
    if ((int32_t)(now - ls.next) < 0 && ls.step != UP) return;
    if (ls.step == UP || ls.step == GAINS) {
        if (fpga_read(R_LS_CTL) & LS_SENDING) return;
        if (gain_word()) return;
        if (ls.more_n) {
            more_word(now);
            return;
        }
        if (ls.pattern && now - ls.pattern_at >= ADC_LS_BENCH_MS) (void)adc_ls_pattern(false);
    }
    uint16_t c;
    switch (ls.step) {
        case GAINS:
            fpga_write(R_LS_CLOCK, LS_PLL);
            ls.since = now;
            ls.step = PLL;
            break;
        case PLL:
            c = fpga_read(R_LS_CLOCK);
            if ((c & (LS_LOCKED | LS_GOOD)) == (LS_LOCKED | LS_GOOD)) {
                fpga_write(R_LS_CLOCK, LS_PLL | LS_CORE);
                ls.since = now;
                ls.step = CORE;
            } else if (now - ls.since >= CLOCK_WAIT_MS) {
                give_up("no clock from it", c);
            }
            break;
        case CORE:
            c = fpga_read(R_LS_CLOCK);
            if ((c & (LS_TAKEN | LS_STEADY)) == (LS_TAKEN | LS_STEADY)) {
                ls.since = ls.next = now;
                ls.step = UP;
                ls.state = ADC_LS_ON;
                if (ls.pattern) (void)adc_ls_pattern(true);  // new delays, asked for while it ran
            } else if (now - ls.since >= CLOCK_WAIT_MS) {
                give_up("its clock wasn't taken", c);
            }
            break;
        case UP:
            if ((int32_t)(now - ls.next) < 0) return;
            ls.next = now + WATCH_MS;
            c = fpga_read(R_LS_CLOCK);
            if (c & LS_TAKEN) break;
            if (now - ls.since >= CALM_MS) ls.tries = 0;
            give_up("its clock stopped", c);  // the gateware is back on its own clock by itself
            break;
        default:
            if (fpga_read(R_LS_CTL) & LS_SENDING) return;
            ls.next = now + step();
            ls.step++;
            break;
    }
}
