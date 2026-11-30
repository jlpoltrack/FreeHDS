// Debug log on USART0 (PA9 TX, PA10 RX, 115200 8N1), read over BLE through the bridge on the internal header.
#ifndef LOG_H
#define LOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Lines wait in RAM and go out only as the reply to "LOG?\n": the bridge sleeps between commands and would lose
// unsolicited bytes. Reply: the lines, then "LOG END <bytes> <dropped lines>\r\n". "*IDN?\n" gets scpi_idn()'s text,
// as over USB.

void log_init(void);
// Main context only. Formats %d %i %u %x %X %c %s %% (flags 0 and -, width, l); adds uptime in ms and "\r\n".
// A line that doesn't fit the buffer is dropped and counted.
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// Main context: takes up to cap waiting bytes (whole ring: RING_SIZE), as "LOG?" would send them; *lost: lines
// dropped since the last report. Returns 0 while a UART dump is running.
size_t log_take(char *dst, size_t cap, uint32_t *lost);
uint32_t log_rx_lines(void);  // lines received on USART0 so far (activity for auto-off)
// ":SYSTem:LOADer\n" on USART0 (the BLE bridge): true once per request. No reply is sent.
bool log_take_loader_request(void);
bool log_tx_busy(void);  // a USART0 reply is still going out

#endif
