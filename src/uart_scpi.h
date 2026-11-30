// SCPI over USART0 (the BLE bridge on the internal header), hardware-free: bytes come from the DMA ring (uart_rx.c)
// into line_rx.c's ring, run in the main loop through scpi_execute() like USB's, and the reply goes out
// through a small TX ring the TX interrupt drains. docs/scpi.md "Over BLE (USART0)".
#ifndef UART_SCPI_H
#define UART_SCPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "uart_baud.h"

#define UART_SCPI_REPLY_CAP 512U  // as USB's reply buffer: what fits is answered in place, the rest by pointer
#define UART_TX_RING 1024U        // power of two: 22 ms of 460800 baud, so a slow main-loop pass cannot gap a reply

// Called with each byte uart_link_poll() takes from the DMA ring (main context)
void uart_scpi_rx(char c, bool error);  // a received byte (error: one before it was lost)

// Flow control from the bridge (uart_flow.h): the main loop's clock before each pass, and the XON or XOFF bytes the receive
// path takes out of the stream. While the bridge says XOFF the TX interrupt gets no bytes.
void uart_scpi_flow_tick(uint32_t now_ms, struct uart_stats *st);
void uart_scpi_flow_ctl(uint8_t c, struct uart_stats *st);

// Interrupt context
bool uart_scpi_tx_pop(uint8_t *c);      // the next byte to send, false when none or paused

// Main context. buffer_free: nothing else is using the record buffer (no USB reply is going out): a line
// runs only then, one reply at a time. Lines are taken in order; "LOG?" and ":SYSTem:LOADer" are handled here.
void uart_scpi_poll(bool buffer_free);
// A reply is being produced or its last bytes are still queued: the record buffer, the USB side and flash
// writes wait (usb_poll isn't run meanwhile, so a long reply holds USB off).
bool uart_scpi_busy(void);
uint32_t uart_scpi_lines(void);         // lines received so far (activity for auto-off)
bool uart_scpi_take_loader_request(void);  // ":SYSTem:LOADer\n" received: true once; no reply is sent

// uart_link.c (or a host test): the USART's pins, interrupt and TX start. Call it early: the bridge deep-sleeps
// after 1 s of PA9 low.
void uart_link_init(void);
void uart_link_poll(void);                         // every main-loop pass: what the DMA has received goes to uart_scpi_rx
const struct uart_stats *uart_link_stats(void);    // the receive counters (:SYSTem:UART:BAUD?)
void uart_scpi_kick(void);

// Binary replies (an IEEE or length-prefixed block, anything with an ext part, a control character other than
// CR, LF and TAB) go out as one line "B64 <base64 of the bytes USB would send>\r\n": the bridge's UART path
// cuts binary at a zero byte. Everything else is text ending in "\r\n".
bool uart_scpi_is_binary(const char *buf, size_t len, bool ext, bool raw);

#endif
