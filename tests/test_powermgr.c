// Host test for powermgr.c's backlight: the set level, dim and wake, the low-battery halving, and the blank at the end
// of the power-off hold (nothing relights it). lcd.c, log and the SCPI line counters are stubs.
#include <stdarg.h>
#include <stdio.h>

#include "battery.h"
#include "lcd.h"
#include "log.h"
#include "powermgr.h"
#include "scpi.h"
#include "uart_scpi.h"

static int fails;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); \
            fails++;                                              \
        }                                                         \
    } while (0)

static int duty_now = -1;
void lcd_backlight(uint16_t duty) { duty_now = duty; }
void log_printf(const char *fmt, ...) { (void)fmt; }
uint32_t scpi_lines(void) { return 0; }
uint32_t uart_scpi_lines(void) { return 0; }

int main(void) {
    powermgr_init(0);
    powermgr_set_brightness(5);
    CHECK(duty_now == 310);  // 50 * 5 + 60
    powermgr_set_dim(1);     // 30 s
    CHECK(powermgr_poll(29000, 4000, false) == PM_NONE && duty_now == 310);
    CHECK(powermgr_poll(30000, 4000, false) == PM_NONE && duty_now == 60);
    CHECK(powermgr_key(31000) && duty_now == 310);  // the key only woke the screen

    // The power-off hold completes: dark, and nothing brings it back
    powermgr_blank();
    CHECK(duty_now == 0);
    powermgr_activity(32000);
    powermgr_set_brightness(9);
    CHECK(duty_now == 0);
    CHECK(powermgr_poll(33000, 3640, false) == PM_BATTERY_WARN && duty_now == 0);  // under the 5 % save point: no write
    CHECK(powermgr_poll(33001, 4100, false) == PM_NONE && duty_now == 0);          // and back above 8 %
    CHECK(powermgr_key(34000) && duty_now == 0);  // a key is dropped (as when dimmed), the screen stays dark

    if (fails) {
        fprintf(stderr, "%d failures\n", fails);
        return 1;
    }
    printf("powermgr: ok\n");
    return 0;
}
