// FPGA register access on EXMC bank 0 region 0: 256 16-bit registers, index i at 0x60000000 + (i << 17).
#ifndef FPGA_H
#define FPGA_H

#include <stdbool.h>
#include <stdint.h>

// Register indexes from the stock firmware (Tools-Bench hds25s/docs/bringup-notes.md, sections 5-6)
enum {
    FPGA_LCD_DATA = 0x01,   // frame half-words are streamed here
    FPGA_LCD_WRITE = 0x02,  // 1 while a frame is streamed
    FPGA_RUN = 0x03,        // layers: 1 MCU frame only, 3 frame plus traces (likely; fpga-registers.md)
    FPGA_READY = 0x49,      // reads 1 once the FPGA is configured
    FPGA_METER = 0xAA,      // bit 0: meter chip on (likely); bit 1: set by some input patterns (meter.c)
    FPGA_BUZZER = 0xAB,
    FPGA_BACKLIGHT = 0xAD,  // duty, at most 1000
    FPGA_PALETTE = 0xC0,    // 0xC0 + n: RGB565 colour of pixel value n + 3 (0xCD: FPGA layer only)
    FPGA_PANEL = 0xFC,      // serial bridge to the LCD panel's driver (likely): (register << 8) | value
};

void fpga_bus_init(void);
bool fpga_wait_ready(uint32_t timeout_ms);

static inline volatile uint16_t *fpga_reg(uint8_t index) {
    return (volatile uint16_t *)(0x60000000UL + ((uint32_t)index << 17));
}
static inline void fpga_write(uint8_t index, uint16_t value) { *fpga_reg(index) = value; }
static inline uint16_t fpga_read(uint8_t index) { return *fpga_reg(index); }

#endif
