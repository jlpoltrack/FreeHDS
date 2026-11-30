// The loader's update commands and its UART line receiver, hardware-free (tests/test_update.c): flash goes
// through flash.h, and the loader (or a test's fakes) provides the three functions at the end.
#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scpi.h"

#define UPDATE_DATA_MAX 120U  // bytes per :LOADer:DATA line (240 hex digits fit SCPI_LINE_MAX)
#define UPDATE_PUT_MAX 171U   // bytes per :LOADer:PUT line (228 base64 characters; the line is 254 with its CRC)
#define UPDATE_WINDOW 8192U   // RAM for bytes received but not yet programmed (a multiple of FLASH_PAGE)

// Registers :LOADer:BEGin, :DATA, :DATA?, :PUT, :PUT?, :WINdow?, :END?, :RUN and :STATus?; reason: why the
// loader stayed.
void update_register(const char *reason);
bool update_image_ok(const char **why);  // committed, plausible vectors, CRC over the flash matches
bool update_receiving(void);             // between BEGin and END?
bool update_run_requested(void);         // :LOADer:RUN accepted

// For the loader's screen
enum update_state { UPDATE_IDLE, UPDATE_RECEIVING, UPDATE_DONE, UPDATE_FAILED };
struct update_progress {
    enum update_state state;
    uint32_t received, length;  // bytes in order so far, of the announced length
    const char *reason;         // why the loader stayed, or why the last job failed
};
void update_progress(struct update_progress *p);

// Command lines from a byte stream (USART0), queued in a ring of LINE_RX_SLOTS - 1 waiting lines. A line that
// arrives with the ring full, or after a receive error, is dropped whole (counted in lost): a host sends a
// window of lines only up to what the loader can keep, then waits for the reply (README "Loader").
#define LINE_RX_SLOTS 4U  // a power of two
struct line_rx {
    char slot[LINE_RX_SLOTS][SCPI_LINE_MAX + 1];
    volatile size_t len;      // bytes of the line being received, in slot[head % LINE_RX_SLOTS]
    volatile uint32_t head;   // lines completed
    volatile uint32_t tail;   // lines taken: head - tail wait
    volatile bool skip;       // drop bytes up to the next '\n'
    volatile uint32_t lost;
};
void line_rx_byte(struct line_rx *r, char c, bool error);  // from the RX interrupt
const char *line_rx_peek(struct line_rx *r);               // oldest waiting line (no "\r\n"), or NULL
void line_rx_release(struct line_rx *r);                   // main context, once that line has been run

// Provided by the loader, or by a host test
const uint8_t *update_flash(uint32_t addr);  // flash contents at addr
bool update_vectors_ok(uint32_t base, uint32_t limit);
void update_feed(void);  // the watchdog, around flash erases

#endif
