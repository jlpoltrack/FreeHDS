// 320x240 display, 4 bits per pixel, fed through the FPGA. Pixel value 0 shows the FPGA layer, 1 white, 2 black,
// 3-15 palette registers 0xC0-0xCC (measured, docs/re/bringup-notes.md section 6).
#ifndef LCD_DISPLAY_H
#define LCD_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#define LCD_W 320
#define LCD_H 240

void lcd_init(void);  // backlight, layers, the panel driver's setup (about 0.3 s), stock's palette
void lcd_palette(const uint16_t *rgb565, int n);  // regs 0xC0.. from RGB565[0..n-1]
void lcd_backlight(uint16_t duty);                // reg 0xAD, clamped to 1000
uint8_t *lcd_frame(void);  // the 4-bpp frame lcd_flush() sends (two pixels per byte), for gfx_init()
void lcd_clear(uint8_t colour);
void lcd_fill(int x, int y, int w, int h, uint8_t colour);
// 5x7 glyphs scaled by SCALE; returns the x after the text
int lcd_text(int x, int y, const char *s, uint8_t colour, int scale);
// Sending the frame. The main image streams it by DMA (LCD_DMA): lcd_flush_begin() returns at once and the frame
// must not change until lcd_flush_busy() is false. The loader (no DMA) sends it by the CPU, so these block there.
void lcd_flush(void);        // the whole frame by the CPU after any transfer in flight; blocks about 3.2 ms
void lcd_flush_begin(void);  // starts the frame's transfer; the caller checked lcd_flush_busy() first
bool lcd_flush_busy(void);   // a transfer still reads the frame (finishes a done one: LCD_WRITE back to 0)
void lcd_flush_wait(void);   // returns when none is in flight
void lcd_poll(void);         // every main-loop pass: ends a finished transfer promptly
uint32_t lcd_flush_us(void); // the last frame's transfer time (DMA: to the poll that saw it done)

#endif
