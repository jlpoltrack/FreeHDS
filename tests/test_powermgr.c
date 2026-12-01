// Host test for powermgr.c's backlight: the set level, dim and wake, the low-battery halving, and the blank at the end
// of the power-off hold (nothing relights it). lcd.c, log and the SCPI line counters are stubs.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "battery.h"
#include "lcd.h"
#include "log.h"
#include "power_scpi.h"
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
uint32_t uart_scpi_lines(void) { return 0; }

static void line(void) {  // a command line over USB: scpi.c counts it
    char l[] = "*OPC";
    char r[8];
    scpi_out_t o = {.buf = r, .cap = sizeof r};
    scpi_execute(l, strlen(l), &o);
}

int main(void) {
    scpi_init("SER", "T");
    power_scpi_register();
    powermgr_init(0);
    duty_now = 0;
    powermgr_set_brightness(5);
    CHECK(duty_now == 0);  // dark until the first frame: the loader's picture is still on the panel
    powermgr_frame_shown();
    CHECK(duty_now == 310);  // 50 * 5 + 60
    powermgr_set_dim(1);     // 30 s
    CHECK(powermgr_poll(29000, 4000, false) == PM_NONE && duty_now == 310);
    CHECK(powermgr_poll(30000, 4000, false) == PM_NONE && duty_now == 60);
    CHECK(powermgr_key(31000) && duty_now == 310);  // the key only woke the screen

    // The display timeout counts only keys (owner, 2026-11-30): command lines keep the scope from switching off, but
    // neither hold the dim back nor wake a dimmed screen
    powermgr_set_autooff(1);  // 10 min
    line();
    CHECK(powermgr_poll(40000, 4000, false) == PM_NONE && duty_now == 310);
    CHECK(powermgr_poll(60999, 4000, false) == PM_NONE && duty_now == 310);
    CHECK(powermgr_poll(61000, 4000, false) == PM_NONE && duty_now == 60);  // 30 s after the key, lines or not
    line();
    CHECK(powermgr_poll(70000, 4000, false) == PM_NONE && duty_now == 60);  // a line does not wake it
    uint32_t t = 70000;
    for (; t < 1000000U; t += 60000U) {  // a line a minute for 15 min: never off
        line();
        CHECK(powermgr_poll(t, 4000, false) == PM_NONE);
    }
    uint32_t last = t - 60000U;
    CHECK(powermgr_poll(last + 599999U, 4000, false) == PM_NONE);
    CHECK(powermgr_poll(last + 600000U, 4000, false) == PM_AUTO_OFF);  // 10 min after the last line
    powermgr_set_autooff(0);
    CHECK(powermgr_key(last + 600001U) && duty_now == 310);
    powermgr_init(31500);

    // The power-off hold completes: dark, and nothing brings it back
    powermgr_blank();
    CHECK(duty_now == 0);
    powermgr_activity(32000);
    powermgr_set_brightness(9);
    CHECK(duty_now == 0);
    CHECK(powermgr_poll(33000, 3640, false) == PM_BATTERY_WARN && duty_now == 0);  // under the 5 % save point: no write
    CHECK(powermgr_poll(33001, 4100, false) == PM_NONE && duty_now == 0);          // and back above 8 %
    CHECK(powermgr_key(34000) && duty_now == 0);  // a key is dropped (as when dimmed), the screen stays dark

    // The same settings over SCPI (power_scpi.c), as OpenOSC names them
    char text[48], rbuf[48];
    struct {
        const char *cmd, *want;
    } cases[] = {
        {"SYST:POW:TIM 30;:SYST:POW:TIM?", "30"}, {"SYST:POW:TIM 15;:SYST:ERR?", "-222,\"Data out of range\""},
        {"SYST:POW:TIM?", "30"},                  {"SYST:DISP:TIM 300;:SYST:DISP:TIM?", "300"},
        {"SYST:DISP:TIM 120;:SYST:ERR?", "-222,\"Data out of range\""}, {"SYST:DISP:DIM?", "6"},
        {"SYST:DISP:DIM 10;:SYST:ERR?", "-222,\"Data out of range\""},  {"SYST:DISP:DIM 6;:SYST:ERR?", "0,\"No error\""},
        {"SYST:POW:TIM 0;:SYST:POW:TIM?", "0"},
        {"SYST:POW:WAKE?", "OFF"}, {"SYST:POW:WAKE scope;:SYST:POW:WAKE?", "SCOP"}, {"SYST:POW:WAKE BOTH;:SYST:POW:WAKE?", "BOTH"},
        {"SYST:POW:WAKE ALL;:SYST:ERR?", "-224,\"Illegal parameter value\""}, {"SYST:POW:WAKE OFF;:SYST:POW:WAKE?", "OFF"},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        snprintf(text, sizeof text, "%s", cases[i].cmd);
        scpi_out_t o = {.buf = rbuf, .cap = sizeof rbuf - 1};
        bool r = scpi_execute(text, strlen(text), &o);
        rbuf[o.len] = 0;
        if (o.len && rbuf[o.len - 1] == '\n') rbuf[o.len - 1] = 0;
        if (!r || strcmp(rbuf, cases[i].want) != 0) fprintf(stderr, "%s -> %s, want %s\n", cases[i].cmd, rbuf, cases[i].want), fails++;
    }
    CHECK(powermgr_autooff() == 0 && powermgr_dim() == 3);

    if (fails) {
        fprintf(stderr, "%d failures\n", fails);
        return 1;
    }
    printf("powermgr: ok\n");
    return 0;
}
