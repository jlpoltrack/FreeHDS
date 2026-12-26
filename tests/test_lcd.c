// Host test for lcd.c's panel setup: which list each unit record gets, and when, against a log of the FPGA writes.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "boardmap.h"
#include "lcd.h"
#include "log.h"

uint8_t rec_image[0x674];
static int fails;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                              \
        }                                                         \
    } while (0)

static struct boardmap board = {.panel_port = FPGA_PANEL};
const struct boardmap *boardmap_now = &board;
static uint16_t fc[64];
static int n, port_seen;
void fpga_write(uint8_t index, uint16_t value) {
    if ((index == FPGA_PANEL || index == board.panel_port) && n < 64) fc[n++] = value, port_seen = index;
}
uint16_t fpga_read(uint8_t index) { (void)index; return 0; }  // stock's gateware: no ID
static uint16_t port;
volatile uint16_t *fpga_reg(uint8_t index) { (void)index; return &port; }
uint32_t board_millis(void) { static uint32_t t; return t++; }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

static void record(uint8_t a, uint8_t b, uint8_t kind, uint8_t vcom) {
    memset(rec_image, 0, sizeof rec_image);
    rec_image[0x7C] = a, rec_image[0x7D] = b, rec_image[0x1E7] = kind, rec_image[0x1E8] = vcom;
    n = 0;
}

int main(void) {
    record(1, 0, 0, 0x56);  // an HDS242S on V8.6.4: the list, nothing later
    lcd_init();
    CHECK(n == 48 && fc[0] == 0x1009 && fc[1] == 0x1140 && fc[5] == 0x1540 && fc[47] == 0x6500);
    lcd_panel_late();
    CHECK(n == 48 && lcd_backlight_extra() == 0);

    CHECK(port_seen == FPGA_PANEL);
    board.panel_port = 0xFD;  // the 1 MB board under stock's image
    n = 0;
    lcd_init();
    CHECK(n == 48 && port_seen == 0xFD);
    board.panel_port = FPGA_PANEL;

    record(0, 1, 0, 0);  // the second list: three other values
    lcd_init();
    CHECK(n == 48 && fc[1] == 0x1160 && fc[5] == 0x1520 && fc[6] == 0x1630);

    record(0, 0, 0x55, 0x66);  // an HDS272S on V7.1.1: one word, after scope_init() only
    lcd_init();
    CHECK(n == 0);
    lcd_panel_late();
    CHECK(n == 1 && fc[0] == 0x3A66 && lcd_backlight_extra() == 130);

    record(1, 0, 0x55, 0x66);  // the flags go first, as in stock; the backlight goes by the byte alone
    lcd_init();
    lcd_panel_late();
    CHECK(n == 48 && lcd_backlight_extra() == 130);

    record(0, 0, 0x5A, 0x66);  // stock sends nothing
    lcd_init();
    lcd_panel_late();
    CHECK(n == 0 && lcd_backlight_extra() == 0);
    memset(rec_image, 0xFF, sizeof rec_image);  // no record
    lcd_init();
    lcd_panel_late();
    CHECK(n == 0 && lcd_backlight_extra() == 0);

    if (fails) return 1;
    printf("lcd: ok\n");
    return 0;
}
