// scope.c's trigger coupling on a fake FPGA, against stock's writes for the same steps
// (tools/re/fpgasweep.py, 2026-11-30): 0x2F, and the levels 0x33/0x34 kept per coupling, AC's without the position.
#include <stdarg.h>
#include <stdio.h>

#include "scope.h"

uint8_t rec_image[0x674];
static uint16_t regs[256];
static int failures;

void fpga_write(uint8_t index, uint16_t value) { regs[index] = value; }
uint16_t fpga_read(uint8_t index) { return index == 0x3B || index == 0x4E ? 1 : 0; }
uint32_t board_millis(void) {
    static uint32_t t;
    return t++;
}
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }

static void expect(const char *step, uint16_t r2f, uint16_t r33, uint16_t r34) {
    if (regs[0x2F] != r2f || regs[0x33] != r33 || regs[0x34] != r34) {
        printf("FAIL %s: 2F=%04X 33=%04X 34=%04X, want %04X %04X %04X\n", step, regs[0x2F], regs[0x33],
               regs[0x34], r2f, r33, r34);
        failures++;
    }
}

static void expect_trigger(const char *step, bool ac, int level_mv) {
    struct scope_trigger t;
    scope_trigger(&t);
    if (t.ac != ac || t.level_mv != level_mv) {
        printf("FAIL %s: ac %d level %d mV, want %d %d\n", step, t.ac, t.level_mv, ac, level_mv);
        failures++;
    }
}

int main(void) {
    scope_init();  // CH1 1 V/div, 480 mV rising, DC
    scope_set_probe(1, 1);  // stock's 1X: the expected writes are stock's (the firmware's default is 10X)
    scope_set_probe(2, 1);
    expect("boot", 0, 0x000C, 0x0000);
    scope_set_coupling(true);  // AC level of this unit's settings: 0
    expect("AC", 1, 0x0000, 0xFFF4);
    expect_trigger("AC", true, 0);
    scope_set_trigger_mv(1000);
    expect("AC level 1 V", 1, 0x0019, 0x000D);
    scope_set_pos(1, 25);  // +1 div: the AC thresholds stay
    expect("AC, position +1 div", 1, 0x0019, 0x000D);
    scope_set_coupling(false);  // DC: 480 mV again, now above the moved position
    expect("DC", 0, 0x0025, 0x0019);
    expect_trigger("DC", false, 480);
    scope_set_edge(true);  // stock rewrites only 0x31 here; ours moves the band to the falling side
    expect("DC falling", 0, 0x0031, 0x0025);
    scope_set_coupling(true);
    expect("AC falling", 1, 0x0025, 0x0019);
    expect_trigger("AC falling", true, 1000);
    scope_set_coupling(false);
    expect("DC falling again", 0, 0x0031, 0x0025);
    if (!failures) printf("trigger coupling: all steps match stock\n");
    return failures ? 1 : 0;
}
