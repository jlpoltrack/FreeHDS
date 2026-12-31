// fft.c against an exact transform in double: every bin near the highest in dB, the others by their distance to it.
#include <complex.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "fft.h"

#define PI 3.14159265358979323846

static int failures, checks;

static void check(int ok, const char *name, const char *what, double got, double limit) {
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL %s: %s %.2f, limit %.2f\n", name, what, got, limit);
}

static void exact(double complex *v, unsigned n) {  // recursive, in place
    if (n == 1) return;
    double complex *t = malloc(n * sizeof *t);
    for (unsigned i = 0; i < n / 2; i++) t[i] = v[2 * i], t[n / 2 + i] = v[2 * i + 1];
    exact(t, n / 2);
    exact(t + n / 2, n / 2);
    for (unsigned k = 0; k < n / 2; k++) {
        double complex o = cexp(-2 * PI * (double complex)I * k / n) * t[n / 2 + k];
        v[k] = t[k] + o;
        v[k + n / 2] = t[k] - o;
    }
    free(t);
}

// NEAR: dB off at most, of the bins within 30 dB of the highest; RMS and MOST: the others' amplitude error in dB of it
static void record(const char *name, const double *in, double near, double rms, double most) {
    static int16_t x[FFT_LEN];
    static double complex v[FFT_LEN];
    static double want[FFT_BINS];
    for (unsigned i = 0; i < FFT_LEN; i++) {
        double s = in[i] < -32768 ? -32768 : in[i] > 32767 ? 32767 : rint(in[i]);
        x[i] = (int16_t)s;
        v[i] = s;
    }
    exact(v, FFT_LEN);
    double top = 0;
    for (unsigned k = 0; k < FFT_BINS; k++) {  // Hann's window, the amplitude in counts of 64
        want[k] = cabs(v[k] - 0.5 * (v[(k + FFT_LEN - 1) % FFT_LEN] + v[k + 1])) / (FFT_LEN / 2) / 64;
        top = fmax(top, want[k]);
    }
    fft_levels(x);
    const uint16_t *lv = (const uint16_t *)x;
    if (top == 0) {
        for (unsigned k = 0; k < FFT_BINS; k++) check(!lv[k], name, "level", lv[k], 0);
        return;
    }
    double off = 0, sum = 0, worst = 0;
    unsigned n = 0;
    for (unsigned k = 0; k < FFT_BINS; k++) {
        double got = lv[k] ? pow(10, (lv[k] - FFT_ONE) * (double)FFT_DB / 20) : 0;
        if (want[k] > top * 0.0316) {
            off = fmax(off, fabs(20 * log10(fmax(got, 1e-9) / want[k])));
        } else {
            double e = fabs(got - want[k]) / top;
            sum += e * e, worst = fmax(worst, e), n++;
        }
    }
    double r = n ? 10 * log10(sum / n + 1e-20) : -200, w = 20 * log10(worst + 1e-10);
    printf("%-34s near %.3f dB, the others off by %.1f dB rms, %.1f dB at most\n", name, off, r, w);
    check(off <= near, name, "dB off near the highest", off, near);
    check(r <= rms, name, "rms", r, rms);
    check(w <= most, name, "at most", w, most);
}

static double in[FFT_LEN];
#define FILL(expr) for (unsigned i = 0; i < FFT_LEN; i++) in[i] = (expr)
static double turn(double bin, unsigned i) { return sin(2 * PI * bin * i / FFT_LEN + 0.3); }
static double code(double v) { return 64 * fmax(-128, fmin(127, rint(v))); }  // an 8-bit sample
static double noise(void) {
    double s = 0;
    for (int i = 0; i < 12; i++) s += rand() / (double)RAND_MAX;
    return s - 6;
}

int main(void) {
    srand(1);
    FILL(code(120 * turn(1000, i)));
    record("sine on a bin", in, 0.1, -80, -68);
    FILL(code(120 * turn(1234.5, i)));
    record("sine between two", in, 0.1, -80, -68);
    FILL(code(60 * turn(37.4, i) + 40 * turn(700.7, i) + 5 * turn(2000.2, i)));
    record("three sines", in, 0.1, -80, -68);
    FILL(code(2 * noise()));
    record("two counts of noise", in, 0.5, -60, -50);
    FILL(code(1.2 * turn(300.3, i)));
    record("one count", in, 0.1, -70, -60);
    FILL(turn(3, i) >= 0 ? 32767 : -32768);
    record("square of 16 bits", in, 0.1, -80, -68);
    FILL(32767 * turn(1500.2, i) + 3 * turn(400.4, i));
    record("sine of 16 bits", in, 0.1, -80, -68);
    FILL(i & 1 ? 32767 : -32768);
    record("the highest frequency", in, 0.1, -80, -68);
    FILL(-32768);
    record("DC at the rail", in, 0.1, -80, -68);
    FILL(rand() & 1 ? 32767 : -32768);
    record("rail to rail at random", in, 0.5, -60, -50);
    // Every halving at its edge: sines and pairs a bin apart from half scale to full, near both ends and the middle
    for (int k = 0; k < 60; k++) {
        static const double bins[] = {3, 5.5, 1000, 1024, 1500.5, 2043};
        double b = bins[k % 6], amp = 16000 * (1 + k / 60.0);
        FILL(k < 30 ? 1.02 * amp * turn(b, i) : amp / 2 * (turn(b, i) + turn(FFT_BINS - b, i)));
        record("sweep", in, 0.1, -75, -60);
    }
    FILL(0);
    record("nothing", in, 0, 0, 0);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
