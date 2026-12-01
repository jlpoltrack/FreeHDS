// scpi_chan.c: two links feeding one parser. Lines arrive in packets of 64 and 32 bytes, replies come back one at a time
// and always for the link the line came from; an over-long line is dropped whole and counted; a full buffer is run.
#include <stdio.h>
#include <string.h>

#include "scpi_chan.h"

static int fails;
#define CHECK(c)                                                \
    do {                                                        \
        if (!(c)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                            \
        }                                                       \
    } while (0)

static int q_echo(const scpi_req_t *req, scpi_out_t *out) {
    scpi_out_str(out, req->params);
    return SCPI_OK;
}
static const scpi_cmd_t cmds[] = {{"ECHO", NULL, q_echo, NULL}};

static uint8_t bufa[SCPI_LINE_MAX + 64], bufb[SCPI_LINE_MAX + 32];
static struct scpi_chan A, B;
static struct scpi_chan *const chans[2] = {&A, &B};
static unsigned rearms[2];
static void rearm(struct scpi_chan *c) {
    c->ready = false;
    rearms[c == &B]++;
}

// The interrupt: the packets of a stream, as many as the channel accepts (one that is ready stays NAK)
static size_t feed(struct scpi_chan *c, const char *s, size_t n) {
    size_t done = 0;
    while (done < n && !c->ready) {
        size_t k = n - done < c->mps ? n - done : c->mps;
        chan_rx(c, (const uint8_t *)s + done, k);
        done += k;
    }
    return done;
}

static char got[16][600];
static int who[16];
static unsigned ngot;

static void drain(void) {
    static char rep[600];
    unsigned rr = 0;
    for (;;) {
        scpi_out_t out = {.buf = rep, .cap = sizeof rep};
        int i = chans_poll(chans, 2, &rr, &out, rearm);
        if (i < 0) break;
        CHECK(ngot < 16);
        rep[out.len] = 0;
        memcpy(got[ngot], rep, out.len + 1);
        who[ngot++] = i;
    }
}

int main(void) {
    scpi_init("SER", "1");
    SCPI_REGISTER(cmds);
    chan_init(&A, bufa, sizeof bufa, 64);
    chan_init(&B, bufb, sizeof bufb, 32);

    // a line in several packets, two lines in one packet, and the other link's line in between
    const char *a = "ECHO? a1\nECHO? a2\nECHO? a-long-line-that-crosses-two-packets-of-sixty-four-bytes-abcdefghij\n";
    const char *b = "ECHO? b1\n";
    size_t da = feed(&A, a, strlen(a));  // stops at the packet with a line end: the host waits (NAK) until they have run
    CHECK(da < strlen(a) && A.ready);
    CHECK(feed(&B, b, strlen(b)) == strlen(b));
    drain();
    feed(&A, a + da, strlen(a) - da);
    drain();
    CHECK(ngot == 4);
    CHECK(who[0] == 0 && strcmp(got[0], "a1\n") == 0);  // nobody is favoured: A first, then B, then A again
    CHECK(who[1] == 1 && strcmp(got[1], "b1\n") == 0);
    CHECK(who[2] == 0 && strcmp(got[2], "a2\n") == 0);
    CHECK(who[3] == 0 && strncmp(got[3], "a-long-line-that-crosses", 23) == 0);
    CHECK(rearms[0] >= 1 && rearms[1] == 1 && !A.ready && !B.ready);

    // each link answers its own *IDN? text on its own side, whatever the other is doing
    ngot = 0;
    feed(&B, "ECHO? from-b\n", 13);
    feed(&A, "ECHO? from-a\n", 13);
    drain();
    CHECK(ngot == 2 && who[0] == 0 && who[1] == 1 && strstr(got[0], "from-a") && strstr(got[1], "from-b"));

    // a line without its end and then its end, across packets and across replies
    ngot = 0;
    feed(&B, "ECHO? split-", 12);
    drain();
    CHECK(ngot == 0 && !B.ready);
    feed(&B, "line\nECHO? next\n", 16);
    drain();
    CHECK(ngot == 2 && strcmp(got[0], "split-line\n") == 0 && strcmp(got[1], "next\n") == 0);

    // an over-long line (no end in 300 bytes) is dropped whole, the error is queued, the next line runs
    ngot = 0;
    (void)scpi_error_pop();
    char longline[400];
    memset(longline, 'x', 300);
    memcpy(longline + 300, "\nECHO? ok\n", 11);
    size_t sent = 0;
    for (unsigned guard = 0; guard < 20 && sent < 310; guard++) {  // the host keeps sending while the endpoint is armed
        sent += feed(&B, longline + sent, 310 - sent);
        drain();
    }
    drain();
    CHECK(ngot == 1 && strcmp(got[0], "ok\n") == 0);
    CHECK(scpi_error_pop() == SCPI_ERR_INPUT_OVERRUN);

    // a reset forgets half a line
    feed(&A, "ECHO? gone", 10);
    chan_reset(&A);
    ngot = 0;
    feed(&A, "ECHO? fresh\n", 12);
    drain();
    CHECK(ngot == 1 && strcmp(got[0], "fresh\n") == 0);

    printf(fails ? "test_scpi_chan: %d failures\n" : "test_scpi_chan: all passed\n", fails);
    return fails ? 1 : 0;
}
