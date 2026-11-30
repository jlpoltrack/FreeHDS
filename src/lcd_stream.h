// The frame's trip to the FPGA as a state machine over a small hardware interface (hardware-free, host-tested):
// started by DMA and finished by polling, so the CPU draws and serves the main loop meanwhile. Whoever owns the
// frame must not touch it while lcd_stream_busy(). A transfer that errors or hangs is stopped and the frame sent
// again by the CPU; DMA then stays off.
#ifndef LCD_STREAM_H
#define LCD_STREAM_H

#include <stdbool.h>
#include <stdint.h>

struct lcd_stream_hw {
    void (*start)(void);           // LCD_WRITE = 1, then the channel enabled over the whole frame
    bool (*done)(void);            // full-transfer flag
    bool (*failed)(void);          // transfer-error flag
    void (*stop)(void);            // channel off, flags cleared, LCD_WRITE = 0
    void (*cpu_send)(void);        // the whole frame by the CPU, LCD_WRITE included (the old loop)
    uint32_t (*ticks)(void);       // a free-running counter (wraps at 2^32: only differences are used)
    uint32_t ticks_per_us;
};

#define LCD_STREAM_TIMEOUT_US 30000U  // a frame takes about 3.3 ms; beyond this the transfer is taken as hung

// dma false: every frame goes by the CPU (no working channel). Leaves nothing in flight.
void lcd_stream_init(const struct lcd_stream_hw *hw, bool dma);
bool lcd_stream_busy(void);  // polls first: false once the transfer is finished and stopped
void lcd_stream_poll(void);  // finishes a done, failed or hung transfer; cheap when idle
// Sends the frame; the CPU is free again at return (DMA) or after the frame (CPU). false when still busy, nothing
// started. The first DMA frame is waited for, to measure it.
bool lcd_stream_begin(void);
void lcd_stream_wait(void);  // returns when idle (bounded by the timeout)
uint32_t lcd_stream_us(void);  // the last frame's transfer: DMA start to the poll that saw it done, or the CPU's loop
bool lcd_stream_dma(void);   // DMA in use (false after a failure)

#endif
