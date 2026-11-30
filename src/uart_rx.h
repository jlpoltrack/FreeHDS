// USART0 reception by DMA into a RAM ring, drained by polling the DMA's remaining-count register: no interrupt per
// byte, so the USART's one-byte receive buffer is never waiting on the CPU. Hardware-free (the registers are read by
// uart_dma.c and passed in), host-tested on a fake counter (tests/test_uart_rx.c). Used by the main image and the loader.
#ifndef UART_RX_H
#define UART_RX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "uart_baud.h"

// The ring: 2 KB is 44 ms of 460800 baud (22 ms of 921600). What fills it between two passes of the main loop: a frame drawn
// (about 7 ms) or an Auto Setup step; a flash erase in the loader (45 ms typical, 800 ms worst) is not covered and is not
// meant to be: oscupdate.py sends nothing while the loader writes flash (AGENTS.md), and a line lost to it is sent again.
#define UART_RX_RING 2048U

struct uart_rx {
    const volatile uint8_t *buf;  // the DMA's memory, UART_RX_RING bytes (the test's: any size)
    uint32_t size, tail;          // tail: the next byte to take
    struct uart_stats st;
};

typedef void (*uart_rx_sink)(char c, bool error);

void uart_rx_init(struct uart_rx *r, const volatile uint8_t *buf, uint32_t size);

// One pass of the main loop. cnt: the DMA channel's remaining-transfer count (size down to 1, then size again: circular);
// tc: its transfer-complete flag (the ring wrapped since the flag was last cleared); bad, over: the USART's framing or
// noise and overrun flags, as seen in STAT0. Every byte stored since the last pass goes to sink (error true for the last
// one when a flag was seen: the line it ends is damaged and dropped whole). Returns the bytes delivered.
// A flag that disagrees with the pointers (wrapped but not behind the tail, or behind it without a wrap) means the ring may
// have lapped, or that the flag was read just across a wrap: counted as an overrun, the bytes are delivered all the same.
uint32_t uart_rx_poll(struct uart_rx *r, uint32_t cnt, bool tc, bool bad, bool over, uart_rx_sink sink);

#endif
