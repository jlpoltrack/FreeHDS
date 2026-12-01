#include "scpi_chan.h"

#include <string.h>

void chan_init(struct scpi_chan *c, uint8_t *buf, size_t cap, unsigned mps) {
    c->buf = buf;
    c->cap = cap;
    c->mps = mps;
    chan_reset(c);
}

void chan_reset(struct scpi_chan *c) {
    c->len = 0;
    c->start = 0;
    c->ready = false;
    c->discarding = false;
}

bool chan_rx(struct scpi_chan *c, const uint8_t *pkt, size_t n) {
    size_t len = c->len;
    if (n > c->cap - len) n = c->cap - len;
    memcpy(c->buf + len, pkt, n);
    c->len = len + n;
    if (memchr(c->buf + len, '\n', n) || c->cap - c->len < c->mps) c->ready = true;
    return !c->ready;
}

bool chan_step(struct scpi_chan *c, scpi_out_t *out, bool *rearm) {
    size_t len = c->len;
    *rearm = false;
    for (;;) {
        uint8_t *nl = memchr(c->buf + c->start, '\n', len - c->start);
        if (!nl) break;
        size_t end = (size_t)(nl - c->buf);
        bool drop = c->discarding;
        c->discarding = false;
        bool reply = !drop && scpi_execute((char *)c->buf + c->start, end - c->start, out);
        c->start = end + 1;
        if (reply) return true;
    }
    memmove(c->buf, c->buf + c->start, len - c->start);
    len -= c->start;
    c->start = 0;
    if (len > SCPI_LINE_MAX) {
        scpi_error_push(SCPI_ERR_INPUT_OVERRUN);
        len = 0;
        c->discarding = true;
    }
    c->len = len;
    *rearm = true;
    return false;
}

int chans_poll(struct scpi_chan *const *c, unsigned n, unsigned *rr, scpi_out_t *out, void (*rearm)(struct scpi_chan *)) {
    for (unsigned k = 0; k < n; k++) {
        unsigned i = (*rr + k) % n;
        if (!c[i]->ready) continue;
        bool re;
        if (chan_step(c[i], out, &re)) {
            *rr = i + 1U;
            return (int)i;
        }
        if (re) rearm(c[i]);
    }
    return -1;
}
