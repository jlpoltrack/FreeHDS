// The sin(x)/x curve through a record's points as our gateware draws it (docs/gateware-registers.md "The sin(x)/x curve"),
// to the bit: the MCU's readout of a record, and its traces where the image has no curve (docs/hds2202s-curve.md).
// Hardware-free (tests/test_sinc.c).
#ifndef SINC_H
#define SINC_H

#include <stdbool.h>
#include <stdint.h>

#define SINC_POINTS 16U  // the points a value is made of: p[SINC_BEFORE] is the one at or before its place
#define SINC_BEFORE 7
#define SINC_STEPS 64U   // the places between two points
#define SINC_VALUES 4U   // values a column
#define SINC_ONE (1 << 18)  // a point, in the units of a place

// The value step/64 of the way from p[SINC_BEFORE] to the next, in the points' units, rounded and cut to 16 bits
int16_t sinc_value(const int16_t p[SINC_POINTS], unsigned step);

// A column's highest and lowest value; none: hi < lo
struct sinc_span {
    int16_t hi, lo;
};
// n columns from the one whose left edge is at place `at`, `step` a value: each spans its four values and the next
// column's first. p[SINC_BEFORE] is place 0; values before `from` or from `to` on are none (outside the record)
void sinc_columns(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n);

// The columns as rows, {top, bottom}, drawn as trace_cols.v draws them: three pixels square, or the thin pen
#define SINC_NONE 0xFF00U  // a column without a span
struct sinc_pen {
    uint16_t gain;  // 1/65536 row a unit
    int16_t pos;
    bool thin;
    uint8_t top[2], bottom[2];  // of the two columns before: sinc_pen_up's
};
void sinc_pen_up(struct sinc_pen *pen);  // before a picture's first column
void sinc_rows(struct sinc_pen *pen, const struct sinc_span *s, unsigned n, uint16_t *out);

#endif
