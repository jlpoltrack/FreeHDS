// The settings record kept over power-off: its struct, version and block table (settings.c collects, applies and
// writes it). Hardware-free, so the host test loads a record through the real table (tests/test_record.c).
#ifndef SETTINGS_RECORD_H
#define SETTINGS_RECORD_H

#include <stdint.h>

#include "ilv.h"
#include "settings_log.h"

#define SETTINGS_VERSION 1  // change it whenever struct settings changes: older records then give defaults

// Laid out without padding, so two copies compare with memcmp
struct settings {
    double gen_freq_hz;
    int32_t gen_amp_mv, gen_offset_mv;
    uint32_t dec_baud;       // 0: detect
    int16_t trig_mv;         // of the trigger source: counts (settings_level.h), or mV in older records
    uint16_t meas_on;        // scope_ui.c's panel items, bit = row, rows 0-8 (written so; 0.7 records may hold 9-10)
    uint8_t boot_mode;       // enum app_mode: the screen last shown
    uint8_t timebase;        // timebase.c's index; up to 34 (1000 s) from 0.10, loaded as the slowest now there
    uint8_t ch1_range, ch2_range;  // 0 = 10 mV ... 9 = 10 V per division
    uint8_t ch2_on, trig_source, trig_falling, trig_sweep;
    uint8_t meas_ch, readouts, brightness, dim;
    uint8_t autooff, meter_func, gen_shape, gen_duty;
    uint8_t gen_symmetry, dec_proto, dec_source, trig_ac;  // trig_ac: a spare byte, 0 (DC) before
    int32_t hoff;            // horizontal position in columns at `timebase`; the spare bytes' place, 0 before
    struct ilv_cal ilv;      // this unit's interleave trims: kept over Restore defaults; a 48-byte record reads as zero
    uint8_t meas_both;       // Measure > Source Both (2026-12-02); was a spare byte written as zero, so 0 is one panel
    uint8_t spare_tc[4];     // the thermocouple's settings until 2026-12-01 (removed): any content, written as zero
    uint8_t refs_more, refs, refs_check;  // the thermocouple's last three bytes until then: settings_refs() reads them
    uint8_t trend_span;      // the meter's trend span, meterfmt.h METER_SPAN_*; a 120-byte record gets the default
    uint8_t probe[2];        // CH1, CH2: 1 + index of 1X, 10X, 100X, 1000X; 0 (older records) is the default, 10X
    uint8_t input[2];        // CH1, CH2: enum scope_input; the spare bytes' place, 0 (DC) in older records
    uint8_t flags;           // SETTINGS_F_*: 0 in older records (no limit, grid shown, no beep)
    uint8_t disp;            // SETTINGS_D_*: 0 in older records (screen span; persistence off)
    uint8_t meas_more;       // panel items from row 9 on (Ctr, Duty), apart from meas_on so 0.6 keeps the record
};
#define SETTINGS_MEAS_CORE 9U  // panel rows meas_on keeps: 0.6 refuses a record with more
#define SETTINGS_METER_FUNC_TEMP 13U  // the removed thermocouple function: a record with it starts in DC V
#define SETTINGS_F_BWL1 0x01U     // CH1 bandwidth limit
#define SETTINGS_F_BWL2 0x02U
#define SETTINGS_F_NO_GRID 0x04U  // Display > Grid off
#define SETTINGS_F_BEEP 0x08U     // System > Key beep
#define SETTINGS_F_ROLL_SHIFT 4U  // bits 4-5: enum scope_roll (0 Auto in older records)
#define SETTINGS_F_ROLL_MASK 0x30U
#define SETTINGS_F_PEAK 0x40U     // Acquire > Mode Peak
#define SETTINGS_F_ALL 0x7FU
#define SETTINGS_D_WAKE_MASK 0x03U     // System > Wake on: enum wake_on (bits 0-2 were Persistence's, never stored)
#define SETTINGS_D_SPAN_RECORD 0x08U   // Measure > Span: Record
#define SETTINGS_D_ALL 0x0BU
#define SETTINGS_V1_LEN 48U   // the record before `ilv`: same VERSION, same first 48 bytes
#define SETTINGS_TIMEBASES_STORED 35U  // indices a record may hold: 0.10's list ran to 1000 s/div
#define SETTINGS_V1B_LEN 112U // the record before `tc`: the same first 112 bytes
#define SETTINGS_V1C_LEN 120U // the record before `trend_span`: the same first 120 bytes

// The references' state (refs_app.h's: bits 0-3 shown, 4-7 follow the scale, 8 source CH2) with a check byte, as old
// records hold any content there: bytes that fail the check (all zero included) read as 0, none shown and CH1
uint16_t settings_refs(const struct settings *s);
void settings_set_refs(struct settings *s, uint16_t v);

// The record is a run of blocks, each appended by a later build and never changed (AGENTS.md): a record of any
// length gives the blocks it holds whole and the defaults for the rest, and a block that fails its check gives its
// defaults alone. A new field is a new block here, with its own check.
extern const struct slog_block settings_blocks[];
extern const int settings_block_count;

#endif
