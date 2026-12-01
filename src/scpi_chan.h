// The line buffer of one SCPI link over USB (the vendor interface, the CDC serial port) and the rule for running several:
// lines are cut from the packets in the interrupt, run in the main loop one reply at a time, and each reply goes back to the
// link its line came from. Hardware-free (tests/test_scpi_chan.c); usb_comp.c owns the endpoints.
#ifndef SCPI_CHAN_H
#define SCPI_CHAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scpi.h"

struct scpi_chan {
    uint8_t *buf;
    size_t cap;  // buffer size: a full line plus one packet
    unsigned mps;  // OUT packet size: the buffer is full when less than that is left
    volatile size_t len;
    volatile bool ready;  // lines wait to be run: the OUT endpoint stays NAK until they are
    size_t start;         // main context: where the next line begins
    bool discarding;      // dropping the rest of an over-long line
};

void chan_init(struct scpi_chan *c, uint8_t *buf, size_t cap, unsigned mps);
void chan_reset(struct scpi_chan *c);  // empties it (bus reset, configuration): the caller then re-arms the endpoint
// Interrupt context, only while !ready: one OUT packet. True: the endpoint may take another packet
bool chan_rx(struct scpi_chan *c, const uint8_t *pkt, size_t n);
// Main context, when ready. Runs lines until one has a reply (true: OUT holds it, more lines may follow) or none is left
// (false: the buffer is emptied and *REARM says the endpoint may be armed again)
bool chan_step(struct scpi_chan *c, scpi_out_t *out, bool *rearm);

// Runs the channels in turn, none favoured: the index of the one whose reply is in OUT, or -1. REARM(c) for each channel
// found empty. *RR remembers where to start.
int chans_poll(struct scpi_chan *const *c, unsigned n, unsigned *rr, scpi_out_t *out, void (*rearm)(struct scpi_chan *));

#endif
