// Stock's scope reply formats and unit parsing (Tools-Bench hds25s/docs/protocol.md). Pure C, no hardware:
// host-tested in tests/test_scpi.c. osc_scpi.c feeds it scope.c's state.
#ifndef OSCFMT_H
#define OSCFMT_H

#include <stdbool.h>
#include <stdint.h>

#include "scope.h"
#include "scpi.h"

struct oscfmt_chan {
    bool on;
    const char *scale;  // V/div as stock writes it: "200mV", "1V"
    int offset;         // position in counts, 25 per division
    int probe;          // 1, 10, 100, 1000 ("PROBE"; SCALE stays at the BNC: hds25s.py multiplies them); 0 = 1
};

struct oscfmt_head {
    const char *timebase;  // "20us", "1.0ms"
    double rate_hz;        // Sa/s
    int hoffset;           // horizontal position in columns, 25 per division
    const char *run;  // "AUTo", "TRIG", "STOP", "READy"
    struct oscfmt_chan ch[2];
    long long trig_uv;    // level at the probe tip, microvolts
    int trig_source;      // 1 or 2
    bool trig_falling;
    bool trig_ac;         // trigger coupling: "AC", else "DC"
    const char *sweep;    // "AUTo", "NORMal", "SINGle"
    const char *idn, *model;
};

enum oscfmt_item {
    OSCFMT_MAX, OSCFMT_MIN, OSCFMT_PKPK, OSCFMT_VAMP, OSCFMT_AVERAGE, OSCFMT_RMS,
    OSCFMT_FREQ, OSCFMT_PERIOD, OSCFMT_PWIDTH, OSCFMT_NWIDTH, OSCFMT_RTIME, OSCFMT_FTIME,
};
// :MEASurement:CHn:<item>? from the FPGA's registers, scaled as stock (0803885C, emulated with set register
// answers): volts "%.4e", frequency " %.4e" Hz, times " %.4e" picoseconds, "  ?" when invalid, "OFF".
void oscfmt_measure(scpi_out_t *out, enum oscfmt_item item, const struct scope_meas *m);
// The number behind it: volts, Hz, picoseconds (period and widths); false when invalid ("  ?"). FLAG is '>' or
// '<' for a value clipped at the screen's edge, else 0. Ignores m->on.
bool oscfmt_measure_value(enum oscfmt_item item, const struct scope_meas *m, double *v, char *flag);
// A frequency or period readout that is not to be trusted at 4 digits: the counter and the screen's period disagree, or
// the counter's agreement filter found no majority. The screen shows `~`; SCPI replies stay plain numbers.
bool oscfmt_freq_unsure(const struct scope_meas *m);

// :DATa:WAVe:SCReen:HEAD? JSON, keys, order and value formats as stock's (protocol.md, "Header JSON")
void oscfmt_head(scpi_out_t *out, const struct oscfmt_head *h);
void oscfmt_fixed2(scpi_out_t *out, long hundredths);  // -300 -> "-3.00" (stock's offsets in divisions)
// Stock's rate strings (08075F70-0807611C): "25MSa/s", "62.5MSa/s", "500KSa/s", "0.025Sa/s"; 3 decimals at most
void oscfmt_rate(scpi_out_t *out, double sa_s);
void oscfmt_level(scpi_out_t *out, long long uv);     // microvolts as stock's text: "2.80mV", "480mV", "1.40V"
// A number with an optional SI prefix (n u µ m k) and unit, any case: "200us", "0.5", "500 mV" -> base units
bool oscfmt_parse(const char *tok, const char *unit, double *v);
long oscfmt_round(double v);

#endif
