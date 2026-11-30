// Debug log on USART0 (PA9 TX, PA10 RX, 115200 8N1), read over BLE through the bridge on the internal header.
#ifndef LOG_H
#define LOG_H

// Lines wait in RAM and go out only as the reply to "LOG?\n": the bridge sleeps between commands and would lose
// unsolicited bytes. Reply: the lines, then "LOG END <bytes> <dropped lines>\r\n". "*IDN?\n" gets LOG_IDN.
#define LOG_IDN "OpenScopemeter,HDS25S,0,bring-up\r\n"

void log_init(void);
// Main context only. Formats %d %i %u %x %X %c %s %% (flags 0 and -, width, l); adds uptime in ms and "\r\n".
// A line that doesn't fit the buffer is dropped and counted.
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
