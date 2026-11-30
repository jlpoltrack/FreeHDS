// 320x240 display, 4 bits per pixel, fed through the FPGA. Pixel value 0 shows the FPGA layer, 1 white, 2 black,
// 3-15 palette registers 0xC0-0xCC (measured, Tools-Bench bringup-notes section 6).
#ifndef LCD_DISPLAY_H
#define LCD_DISPLAY_H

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
void lcd_flush(void);

#endif
