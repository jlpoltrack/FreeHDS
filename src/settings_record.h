// The settings record kept over power-off: its struct, version and block table (settings.c collects, applies and
// writes it). Hardware-free, so the host test loads a record through the real table (tests/test_record.c).
#ifndef SETTINGS_RECORD_H
#define SETTINGS_RECORD_H

#include <stdint.h>

#include "ilv.h"
#include "settings_log.h"
#include "tcmeter.h"

#define SETTINGS_VERSION 1  // change it whenever struct settings changes: older records then give defaults

// Laid out without padding, so two copies compare with memcmp
struct settings {
    double gen_freq_hz;
    int32_t gen_amp_mv, gen_offset_mv;
    uint32_t dec_baud;       // 0: detect
    int16_t trig_mv;         // of the trigger source: counts (settings_level.h), or mV in older records
    uint16_t meas_on;        // scope_ui.c's panel items, bit = row
    uint8_t boot_mode;       // enum app_mode: the screen last shown
    uint8_t timebase;        // timebase.c's index
    uint8_t ch1_range, ch2_range;  // 0 = 10 mV ... 9 = 10 V per division
    uint8_t ch2_on, trig_source, trig_falling, trig_sweep;
    uint8_t meas_ch, readouts, brightness, dim;
    uint8_t autooff, meter_func, gen_shape, gen_duty;
    uint8_t gen_symmetry, dec_proto, dec_source, trig_ac;  // trig_ac: a spare byte, 0 (DC) before
    int32_t hoff;            // horizontal position in columns at `timebase`; the spare bytes' place, 0 before
    struct ilv_cal ilv;      // this unit's interleave trims: kept over Restore defaults; a 48-byte record reads as zero
    struct tcmeter_cfg tc;   // thermocouple mode (zero = defaults); its MCU offset is this unit's, kept like `ilv`
    uint8_t trend_span;      // the meter's trend span, meterfmt.h METER_SPAN_*; a 120-byte record gets the default
    uint8_t probe[2];        // CH1, CH2: 1 + index of 1X, 10X, 100X, 1000X; 0 (older records) is the default, 10X
    uint8_t spare[5];        // pads the block (8-byte alignment), zero
};
#define SETTINGS_V1_LEN 48U   // the record before `ilv`: same VERSION, same first 48 bytes
#define SETTINGS_V1B_LEN 112U // the record before `tc`: the same first 112 bytes
#define SETTINGS_V1C_LEN 120U // the record before `trend_span`: the same first 120 bytes

// The record is a run of blocks, each appended by a later build and never changed (AGENTS.md): a record of any
// length gives the blocks it holds whole and the defaults for the rest, and a block that fails its check gives its
// defaults alone. A new field is a new block here, with its own check.
extern const struct slog_block settings_blocks[];
extern const int settings_block_count;

#endif
