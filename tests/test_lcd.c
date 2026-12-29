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
static uint16_t hi[64];  // the register after it: the high half of a 24-bit word, with the write before it
static uint32_t at[64], now_ms;
void fpga_write(uint8_t index, uint16_t value) {
    if (index == FPGA_PANEL + 1 && !board.is_1m && n) hi[n - 1] = value;
    if ((index == FPGA_PANEL || index == board.panel_port) && n < 64) at[n] = now_ms, fc[n++] = value, port_seen = index;
}
uint16_t fpga_read(uint8_t index) { (void)index; return 0; }  // stock's gateware: no ID
static uint16_t port;
volatile uint16_t *fpga_reg(uint8_t index) { (void)index; return &port; }
uint32_t board_millis(void) { return now_ms++; }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

static void record(uint8_t a, uint8_t b, uint8_t kind, uint8_t vcom) {
    memset(rec_image, 0, sizeof rec_image);
    rec_image[0] = 'H';
    rec_image[0x7C] = a, rec_image[0x7D] = b, rec_image[0x1E7] = kind, rec_image[0x1E8] = vcom;
    memset(hi, 0, sizeof hi);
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

    // An HDS272S on V3.3.3 (issue #15: 00 00), and a byte that shows: three registers, as V3.3.3's own code writes them
    for (int vcom = 0; vcom <= 0xA5; vcom += 0xA5) {
        record(0, 0, 0, (uint8_t)vcom);
        lcd_init();
        CHECK(n == 0);
        uint32_t t0 = now_ms;
        lcd_panel_late();
        const uint16_t low[6] = {0x0E, 0x2CC0, 0x0D, 0x322D, 0x1E, (uint16_t)vcom};
        CHECK(n == 6 && at[0] - t0 >= 20 && lcd_backlight_extra() == 0);
        for (int i = 0; i < 6; i++) {
            CHECK(fc[i] == low[i] && hi[i] == (i & 1 ? 0x72 : 0x70));
            CHECK(!i || at[i] - at[i - 1] >= 10);
        }
    }
    board.is_1m = true;  // no such unit known, and the port is another register there
    n = 0;
    lcd_panel_late();
    CHECK(n == 0);
    board.is_1m = false;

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
