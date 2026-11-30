#include "lcd.h"

#include "board.h"
#include "cal.h"
#include "fpga.h"
#include "log.h"
#ifdef LCD_DMA
#include "gd32f303.h"
#include "hw.h"
#include "lcd_stream.h"
#endif

// Two pixels per byte, even column in the high nibble (bringup-notes section 6)
static uint8_t frame[LCD_W * LCD_H / 2];

// Stock palette, regs 0xC0-0xCD (RGB565); values 14 and 15 are never written by stock
static const uint16_t palette[14] = {
    0x3A0C, 0x10A3, 0xFF20, 0x6E3E, 0x07E0, 0xCE9B, 0xF8E0,
    0x4A69, 0x2187, 0x7431, 0xFBE4, 0x17DE, 0xB9F7, 0x9CD3,
};

// Classic 5x7 font, column-wise, bit 0 at the top: ' ', '-', '.', ':', '0'-'9', 'A'-'Z', then the unit
// prefixes k m n p u, '/' and 's' (seconds)
static const char glyph_chars[] = " -.:0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZkmnpu/s";
static const uint8_t glyphs[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00},
    {0x00, 0x36, 0x36, 0x00, 0x00}, {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x7E, 0x11, 0x11, 0x11, 0x7E},
    {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x22, 0x1C},
    {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01}, {0x3E, 0x41, 0x49, 0x49, 0x7A},
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3F, 0x01},
    {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 0x09, 0x09, 0x09, 0x06},
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F},
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07},
    {0x61, 0x51, 0x49, 0x45, 0x43}, {0x7F, 0x10, 0x28, 0x44, 0x00}, {0x7C, 0x04, 0x18, 0x04, 0x78},
    {0x7C, 0x08, 0x04, 0x04, 0x78}, {0x7C, 0x14, 0x14, 0x14, 0x08}, {0x3C, 0x40, 0x40, 0x20, 0x7C},
    {0x20, 0x10, 0x08, 0x04, 0x02}, {0x48, 0x54, 0x54, 0x54, 0x24},
};

static void plot(int x, int y, uint8_t c) {
    if (x < 0 || y < 0 || x >= LCD_W || y >= LCD_H) {
        return;
    }
    uint8_t *p = &frame[(y * LCD_W + x) / 2];
    *p = (x & 1) ? (uint8_t)((*p & 0xF0) | (c & 0x0F)) : (uint8_t)((*p & 0x0F) | (c << 4));
}

// Panel driver setup: the 48 register writes stock's app sends at every boot (080410A0), {register, value}.
// The bootloader doesn't send them, so without this the panel keeps its power-on defaults.
static const uint8_t panel_setup[][2] = {
    {0x10, 0x09}, {0x11, 0x40}, {0x12, 0x40}, {0x13, 0x7F}, {0x14, 0x41}, {0x15, 0x40}, {0x16, 0x40}, {0x17, 0x2B},
    {0x18, 0x0C}, {0x19, 0xE0}, {0x1B, 0x0C}, {0x1C, 0x38}, {0x1C, 0x38}, {0x40, 0x41}, {0x41, 0x00}, {0x44, 0x40},
    {0x45, 0x00}, {0x46, 0x00}, {0x47, 0x00}, {0x49, 0x04}, {0x4A, 0x00}, {0x20, 0x00}, {0x21, 0x00}, {0x22, 0x00},
    {0x23, 0x00}, {0x24, 0x00}, {0x25, 0x00}, {0x26, 0x00}, {0x27, 0x00}, {0x28, 0x00}, {0x29, 0x00}, {0x30, 0x00},
    {0x31, 0x00}, {0x32, 0x00}, {0x33, 0x00}, {0x34, 0x00}, {0x35, 0x00}, {0x36, 0x00}, {0x37, 0x00}, {0x38, 0x00},
    {0x39, 0x00}, {0x01, 0x00}, {0x02, 0x00}, {0x03, 0x00}, {0x04, 0x78}, {0x05, 0x64}, {0x60, 0x44}, {0x65, 0x00},
};

// The unit record names the panel: +0x7C = 1 this list, else +0x7D = 1 the same with three other values
// (08040FE4). Any other panel has another driver chip (0803B494): not sent, never seen by us.
static void panel_init(void) {
    int type = CAL_REC[0x7C] == 1 ? 0 : CAL_REC[0x7D] == 1 ? 1 : -1;
    if (type < 0) {
        log_printf("lcd: panel type not known (record 7C %02X, 7D %02X), setup not sent", CAL_REC[0x7C],
                   CAL_REC[0x7D]);
        return;
    }
    for (unsigned i = 0; i < sizeof panel_setup / sizeof panel_setup[0]; i++) {
        uint8_t reg = panel_setup[i][0], value = panel_setup[i][1];
        if (type == 1 && reg >= 0x11 && reg <= 0x16) {
            value = reg == 0x11 ? 0x60 : reg == 0x15 ? 0x20 : reg == 0x16 ? 0x30 : value;
        }
        fpga_write(FPGA_PANEL, (uint16_t)(reg << 8 | value));
        for (uint32_t t0 = board_millis(); board_millis() - t0 <= 5U;) {  // stock waits 5 ms after each
            board_watchdog_feed();
        }
    }
    log_printf("lcd: panel setup sent (type %d)", type);
}

#ifdef LCD_DMA
static void dma_init(void);
#endif

void lcd_init(void) {
    lcd_backlight(300);
    fpga_write(FPGA_RUN, 1);
    lcd_palette(palette, 14);
    panel_init();
#ifdef LCD_DMA
    dma_init();
#endif
}

void lcd_palette(const uint16_t *rgb565, int n) {
    for (int i = 0; i < n && i < 14; i++) {
        fpga_write((uint8_t)(FPGA_PALETTE + i), rgb565[i]);
    }
}

void lcd_backlight(uint16_t duty) { fpga_write(FPGA_BACKLIGHT, duty > 1000 ? 1000 : duty); }

uint8_t *lcd_frame(void) { return frame; }

void lcd_clear(uint8_t colour) {
    uint8_t b = (uint8_t)((colour << 4) | (colour & 0x0F));
    for (unsigned i = 0; i < sizeof frame; i++) {
        frame[i] = b;
    }
}

void lcd_fill(int x, int y, int w, int h, uint8_t colour) {
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            plot(i, j, colour);
        }
    }
}

int lcd_text(int x, int y, const char *s, uint8_t colour, int scale) {
    for (; *s; s++) {
        int g = 0;
        while (glyph_chars[g] && glyph_chars[g] != *s) {
            g++;
        }
        if (glyph_chars[g]) {
            for (int col = 0; col < 5; col++) {
                for (int row = 0; row < 7; row++) {
                    if (glyphs[g][col] & (1U << row)) {
                        lcd_fill(x + col * scale, y + row * scale, scale, scale, colour);
                    }
                }
            }
        }
        x += 6 * scale;
    }
    return x;
}

static void cpu_send(void) {
    const uint16_t *half = (const uint16_t *)frame;
    volatile uint16_t *data = fpga_reg(FPGA_LCD_DATA);
    fpga_write(FPGA_LCD_WRITE, 1);
    for (unsigned i = 0; i < sizeof frame / 2; i++) {
        *data = half[i];
    }
    fpga_write(FPGA_LCD_WRITE, 0);
}

#ifdef LCD_DMA
// The frame goes to the FPGA's data register by DMA0 channel 0, memory to memory: 19200 half-words from the frame
// (source, incrementing) to register 1 (destination, fixed). The transfer is bound by the EXMC write cycle, as the loop.
#define DMA_CH 0U
#define STREAM_CTL (DMA_CHCTL_M2M | DMA_CHCTL_PRIO_HIGH | DMA_CHCTL_MWIDTH_16 | DMA_CHCTL_PWIDTH_16 | DMA_CHCTL_PNAGA)

static uint32_t ticks_per_us;

static void channel(const void *src, volatile uint16_t *dst, uint32_t n, uint32_t ctl) {
    DMA_CHCTL(DMA0, DMA_CH) = 0;
    DMA_INTC(DMA0) = DMA_INTC_ALL(DMA_CH);
    DMA_CHPADDR(DMA0, DMA_CH) = (uint32_t)(uintptr_t)src;
    DMA_CHMADDR(DMA0, DMA_CH) = (uint32_t)(uintptr_t)dst;
    DMA_CHCNT(DMA0, DMA_CH) = n;
    DMA_CHCTL(DMA0, DMA_CH) = ctl;
    __DSB();  // LCD_WRITE and the registers are written before the first transfer
    DMA_CHCTL(DMA0, DMA_CH) = ctl | DMA_CHCTL_CHEN;
}

static void dma_start(void) {
    fpga_write(FPGA_LCD_WRITE, 1);
    channel(frame, fpga_reg(FPGA_LCD_DATA), sizeof frame / 2, STREAM_CTL);
}
static bool dma_done(void) { return DMA_INTF(DMA0) & DMA_INTF_FTFIF(DMA_CH); }
static bool dma_failed(void) { return DMA_INTF(DMA0) & DMA_INTF_ERRIF(DMA_CH); }
static void dma_stop(void) {
    DMA_CHCTL(DMA0, DMA_CH) &= ~DMA_CHCTL_CHEN;
    DMA_INTC(DMA0) = DMA_INTC_ALL(DMA_CH);
    fpga_write(FPGA_LCD_WRITE, 0);
}
static uint32_t ticks(void) { return DWT->CYCCNT; }

static struct lcd_stream_hw stream_hw = {dma_start, dma_done, dma_failed, dma_stop, cpu_send, ticks, 1};

// Memory to memory on RAM first: the channel works and PADDR is the source, before the bus to the FPGA relies on it
static bool dma_selftest(void) {
    static uint16_t src[8], dst[8];
    for (unsigned i = 0; i < 8; i++) {
        src[i] = (uint16_t)(0xA500U + i * 0x11U);
        dst[i] = 0;
    }
    channel(src, dst, 8, STREAM_CTL | DMA_CHCTL_MNAGA);
    uint32_t t0 = DWT->CYCCNT;
    while (!(DMA_INTF(DMA0) & (DMA_INTF_FTFIF(DMA_CH) | DMA_INTF_ERRIF(DMA_CH))) &&
           (DWT->CYCCNT - t0) / ticks_per_us < 1000U) {
    }
    bool ok = (DMA_INTF(DMA0) & DMA_INTF_FTFIF(DMA_CH)) != 0;
    DMA_CHCTL(DMA0, DMA_CH) &= ~DMA_CHCTL_CHEN;
    DMA_INTC(DMA0) = DMA_INTC_ALL(DMA_CH);
    for (unsigned i = 0; i < 8; i++) ok = ok && dst[i] == src[i];
    return ok;
}

static void dma_init(void) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;  // the cycle counter times the transfers
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    ticks_per_us = rcu_ck_sys() / 1000000U;
    if (!ticks_per_us) ticks_per_us = 1;
    RCU_AHBEN |= RCU_AHBEN_DMA0;
    bool ok = dma_selftest();
    log_printf("lcd: DMA self-test %s", ok ? "ok, frames by DMA" : "FAILED, frames by the CPU");
    stream_hw.ticks_per_us = ticks_per_us;
    lcd_stream_init(&stream_hw, ok);
}

void lcd_flush(void) {
    lcd_stream_wait();
    cpu_send();
}
void lcd_flush_begin(void) { lcd_stream_begin(); }
bool lcd_flush_busy(void) { return lcd_stream_busy(); }
void lcd_flush_wait(void) { lcd_stream_wait(); }
void lcd_poll(void) { lcd_stream_poll(); }
uint32_t lcd_flush_us(void) { return lcd_stream_us(); }
#else
void lcd_flush(void) { cpu_send(); }
void lcd_flush_begin(void) { cpu_send(); }
bool lcd_flush_busy(void) { return false; }
void lcd_flush_wait(void) {}
void lcd_poll(void) {}
uint32_t lcd_flush_us(void) { return 0; }
#endif
