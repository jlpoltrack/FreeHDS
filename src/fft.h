// A spectrum on the MCU: 4096 samples to 2048 levels, in place, so it needs no memory beyond the samples'. Hardware-free;
// docs/spectrum.md, tests/test_fft.c.
#ifndef FFT_H
#define FFT_H

#include <stdint.h>

#define FFT_LEN 4096U
#define FFT_BINS (FFT_LEN / 2U)
#define FFT_DB (10.0f * 0.30103f / 256.0f)  // dB a level's unit: levels are 256 log2 of the power, 0 for none
#define FFT_ONE 9728  // the level of a sine whose amplitude is 1 count: 512 more each time it doubles

// X: FFT_LEN samples in, FFT_BINS levels out in its first half (as uint16_t), bin K at K / FFT_LEN of the sample rate,
// Hann's window applied. The samples are counts times 64, so of 8 bits; anything up to 16 bits works
void fft_levels(int16_t *x);

#endif
