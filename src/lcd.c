#include "lcd.h"

#include "board.h"
#include "boardmap.h"
#include "cal.h"
#include "fpga.h"
#include "log.h"

// Two pixels per byte, even column in the high nibble (bringup-notes section 6). Only the loader uses it: the main
// image draws in bands (frame.c), and --gc-sections drops this buffer there.
static uint8_t frame[LCD_W * LCD_H / 2];

// Stock palette, regs 0xC0-0xCD (RGB565); values 14 and 15 are never written by stock
static const uint16_t palette[14] = {
    0x3A0C, 0x10A3, 0xFF20, 0x6E3E, 0x07E0, 0xCE9B, 0xF8E0,
    0x4A69, 0x2187, 0x7431, 0xFBE4, 0x17DE, 0xB9F7, 0x9CD3,
};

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

#ifdef FLASH_FOR_APP  // the loader does without, as Owon's bootloader does
// The older board's panel (docs/models.md): record +0x1E7 = 55, its one setup word 3A <+0x1E8>, *likely* VCOM
static bool panel_vcom(void) { return CAL_REC[0x1E7] == 0x55; }

// Any byte but 5A there has a setup of its own (FF at the record's start: no record)
static bool older_panel(void) { return CAL_REC[0] != 0xFF && CAL_REC[0x1E7] != 0x5A; }

static void wait_ms(uint32_t ms) {
    for (uint32_t t0 = board_millis(); board_millis() - t0 <= ms;) board_watchdog_feed();
}

// The third panel's words, as stock writes them (0803B494): 70 and a register, then 72 and its value
static void panel_long(uint8_t reg, uint16_t value) {
    for (int i = 0; i < 2; i++) {
        fpga_write(FPGA_PANEL, i ? value : reg);
        fpga_write(FPGA_PANEL + 1, i ? 0x72 : 0x70);
        wait_ms(10);
    }
}

// After scope_init(): its F8 may reset the panel, and stock sends either setup after F8 too
void lcd_panel_late(void) {
    if (!older_panel() || CAL_REC[0x7C] == 1 || CAL_REC[0x7D] == 1) return;
    if (!panel_vcom() && boardmap()->is_1m) return;  // FPGA_PANEL is another register there
    wait_ms(20);  // stock leaves far longer after its F8
    if (panel_vcom()) {
        fpga_write(FPGA_PANEL, (uint16_t)(0x3A00U | CAL_REC[0x1E8]));
    } else {
        panel_long(0x0E, 0x2CC0);
        panel_long(0x0D, 0x322D);
        panel_long(0x1E, CAL_REC[0x1E8]);
    }
    log_printf("lcd: older board's panel, setup %s sent (record %02X %02X)", panel_vcom() ? "3A" : "0E 0D 1E",
               CAL_REC[0x1E7], CAL_REC[0x1E8]);
}

uint16_t lcd_backlight_extra(void) { return panel_vcom() ? 130 : 0; }
#endif

// The unit record names the panel: +0x7C = 1 this list, else +0x7D = 1 the same with three other values
// (08040FE4). The older boards' panels (0803B494) get theirs in lcd_panel_late().
static void panel_init(void) {
    int type = CAL_REC[0x7C] == 1 ? 0 : CAL_REC[0x7D] == 1 ? 1 : -1;
#ifdef FLASH_FOR_APP
    if (type < 0 && older_panel()) return;
#endif
    if (type < 0) {
        log_printf("lcd: panel type not known (record 7C %02X, 7D %02X), setup not sent", CAL_REC[0x7C],
                   CAL_REC[0x7D]);
        return;
    }
    // Our gateware (ID registers "FH", "DS") has the panel's setup port at FPGA_PANEL on every board
    uint8_t port = boardmap()->panel_port;
    if (port != FPGA_PANEL && fpga_read(0x00) == 0x4648U && fpga_read(0x04) == 0x4453U) port = FPGA_PANEL;
    for (unsigned i = 0; i < sizeof panel_setup / sizeof panel_setup[0]; i++) {
        uint8_t reg = panel_setup[i][0], value = panel_setup[i][1];
        if (type == 1 && reg >= 0x11 && reg <= 0x16) {
            value = reg == 0x11 ? 0x60 : reg == 0x15 ? 0x20 : reg == 0x16 ? 0x30 : value;
        }
        fpga_write(port, (uint16_t)(reg << 8 | value));
        for (uint32_t t0 = board_millis(); board_millis() - t0 <= 5U;) {  // stock waits 5 ms after each
            board_watchdog_feed();
        }
    }
    log_printf("lcd: panel setup sent (type %d)", type);
}

// The main image starts dark: the panel still shows the loader's picture until its first frame (powermgr_frame_shown)
#ifdef FLASH_FOR_APP
#define BOOT_DUTY 0
#else
#define BOOT_DUTY 300
#endif

void lcd_init(void) {
    lcd_backlight(BOOT_DUTY);
    fpga_write(FPGA_RUN, 1);
    lcd_palette(palette, 14);
    panel_init();
}

void lcd_palette(const uint16_t *rgb565, int n) {
    for (int i = 0; i < n && i < 14; i++) {
        fpga_write((uint8_t)(FPGA_PALETTE + i), rgb565[i]);
    }
}

void lcd_backlight(uint16_t duty) { fpga_write(FPGA_BACKLIGHT, duty > 1000 ? 1000 : duty); }

uint8_t *lcd_frame(void) { return frame; }

void lcd_frame_begin(void) { fpga_write(FPGA_LCD_WRITE, 1); }
void lcd_frame_end(void) { fpga_write(FPGA_LCD_WRITE, 0); }

// By the CPU, bound by the EXMC write cycle (about 0.17 us a half-word)
void lcd_frame_rows(const uint8_t *rows, unsigned bytes) {
    const uint16_t *half = (const uint16_t *)(const void *)rows;
    volatile uint16_t *data = fpga_reg(FPGA_LCD_DATA);
    for (unsigned i = 0; i < bytes / 2; i++) {
        *data = half[i];
    }
}

void lcd_flush(void) {
    lcd_frame_begin();
    lcd_frame_rows(frame, sizeof frame);
    lcd_frame_end();
}
