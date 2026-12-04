// Our decode commands (docs/scpi.md "Serial decode"), and the
// decode results for the screen. Captures go through deepread.c; decoding is src/decode/.
#ifndef DECODE_SCPI_H
#define DECODE_SCPI_H

#include <stddef.h>
#include <stdint.h>

#include "decode/decode.h"

#define DECODE_MAX 200U  // frames kept per capture (UART at 4 samples per bit fits at most 200 in 8000)

enum decode_proto { DECODE_OFF, DECODE_UART, DECODE_I2C, DECODE_SPI };
enum decode_state { DECODE_NONE, DECODE_OK, DECODE_NOSIGNAL, DECODE_TIMEOUT, DECODE_SLOW, DECODE_BUSY };

struct decode_status {
    enum decode_proto proto;
    enum decode_state state;
    double rate_hz;          // record's sample rate
    int32_t trig;            // the trigger's record sample, when TRIG_KNOWN (not in roll mode)
    bool trig_known;
    uint32_t baud;           // UART baud used (detected or set)
    struct dig_level lv[2];  // per decoded channel, in the order the protocol takes them
    uint32_t captures;
};

#include <stdbool.h>

void decode_scpi_register(void);  // from osc_scpi_register()
// ALLOWED false: deep_buffer() is lent out, so captures fail (BUSY) and DEC:DATA? answers NAN
void decode_scpi_gate(bool (*allowed)(void));
bool decode_scpi_ready(void);  // the record buffer may be used now (zoyi_scpi.c's waveform commands ask the same)

// Captures and decodes with the protocol last chosen (:DECode:PROTocol or a :DECode:<proto>? query).
// Returns the frame count, or -1 (status says why). Skips while a USB reply is still sent from the buffer.
int decode_capture(void);
void decode_status(struct decode_status *s);

// The last capture's frames (0 unless it decoded with the present protocol), and one as DEC:DATA?'s text column
unsigned decode_items(const struct dec_item **items);
void decode_item_text(char *out, size_t cap, const struct dec_item *it, enum decode_proto p);

// The last capture's frames in the screen's columns (0-299 of the applied timebase's window)
unsigned decode_labels(struct dec_label *out, unsigned max);

// Settings shared with the :DECode commands, for the scope's Decode menu
enum decode_proto decode_proto(void);
void decode_set_proto(enum decode_proto p);
uint32_t decode_baud(void);  // 0: detect
void decode_set_baud(uint32_t baud);
int decode_source(void);  // the protocol's own line: UART data, I2C SDA, SPI clock (the other line on the other channel)
void decode_set_source(int ch);

#endif
