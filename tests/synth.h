// Synthetic scope records for the decoder tests: logic levels drawn as signed 8-bit samples with
// linear (slow) edges, noise and an offset, like the deep read's counts (25 per division).
#ifndef SYNTH_H
#define SYNTH_H

#include <stdint.h>
#include <string.h>

struct synth {
    int8_t *s;
    uint32_t n;
    int low, high;    // counts
    float edge;       // samples per full edge (0: instant)
    int noise;        // peak noise, counts
    uint32_t seed;
    float t;          // current time in samples
    int level;        // current logic level
};

static uint32_t synth_rand(struct synth *y) {
    y->seed = y->seed * 1664525U + 1013904223U;
    return y->seed >> 8;
}

static int synth_clamp(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }

static void synth_init(struct synth *y, int8_t *s, uint32_t n, int low, int high, float edge, int noise) {
    memset(y, 0, sizeof *y);
    y->s = s;
    y->n = n;
    y->low = low;
    y->high = high;
    y->edge = edge;
    y->noise = noise;
    y->seed = 12345;
    y->level = 1;
}

// Holds `level` for dur samples (fractional), drawing the edge from the previous level at its start
static void synth_hold(struct synth *y, int level, float dur) {
    float t0 = y->t, t1 = y->t + dur;
    float from = (float)(y->level ? y->high : y->low), to = (float)(level ? y->high : y->low);
    uint32_t i0 = t0 < 0 ? 0 : (uint32_t)t0;
    if ((float)i0 < t0) i0++;  // ceil: t0 + 0.999999f rounds up past whole numbers in float
    for (uint32_t i = i0; i < y->n && (float)i < t1; i++) {
        float f = y->edge > 0 ? ((float)i - t0) / y->edge : 1.0f;
        if (f > 1) f = 1;
        float v = from + (to - from) * f;
        int nz = y->noise ? (int)(synth_rand(y) % (uint32_t)(2 * y->noise + 1)) - y->noise : 0;
        y->s[i] = (int8_t)synth_clamp((int)(v + (v >= 0 ? 0.5f : -0.5f)) + nz);
    }
    y->t = t1;
    y->level = level;
}

// One UART frame: start, data LSB first, optional parity (1 odd, 2 even), stop bits
static void synth_uart(struct synth *y, float spb, unsigned v, int bits, int parity, int stop) {
    synth_hold(y, 0, spb);
    unsigned ones = 0;
    for (int k = 0; k < bits; k++) {
        int b = (int)(v >> k & 1U);
        ones += (unsigned)b;
        synth_hold(y, b, spb);
    }
    if (parity) synth_hold(y, parity == 1 ? !(ones & 1U) : (int)(ones & 1U), spb);
    synth_hold(y, 1, spb * (float)stop);
}

#endif
