// The generator on the HDS2202S: gen.c and cal.c with a made-up record of this board's kind (ls_stock.h), against what stock
// writes for the same settings (ls_stock_gen.h, from stock in an emulator): range, amplitude and offset codes, the wave tables.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cal.h"
#include "gen.h"
#include "ls_stock.h"
#include "ls_stock_gen.h"

uint8_t rec_image[0x674];
static uint16_t regs[256], wave[8192];
static unsigned waves;

void fpga_write(uint8_t index, uint16_t value) {
    regs[index] = value;
    if (index == 0x83) waves = 0;
    if (index == 0x84 && waves < 8192) wave[waves++] = value;
}
uint16_t fpga_read(uint8_t index) { return regs[index]; }
uint32_t board_millis(void) { return 0; }
void board_watchdog_feed(void) {}
void log_printf(const char *fmt, ...) { (void)fmt; }
static bool opened;
static int group(bool open) {  // our gateware's: 1 when it was shut until now
    int was_shut = !opened;
    opened = open;
    return open ? was_shut : 0;
}

static int fails, checks;
#define CHECK(c, ...)                         \
    do {                                      \
        checks++;                             \
        if (!(c)) {                           \
            printf("FAIL %d: ", __LINE__);    \
            printf(__VA_ARGS__);              \
            printf("\n");                     \
            fails++;                          \
        }                                     \
    } while (0)

static void same_wave(const char *name, const uint16_t *stock, int most) {  // stock's ramp adds up rounded steps
    int off = 0;
    CHECK(waves == 8192, "%s: %u values", name, waves);
    for (int i = 0; i < 128; i++) {
        int d = wave[i * 64] - stock[i];
        if (d < 0) d = -d;
        if (d > off) off = d;
    }
    CHECK(off <= most, "%s: up to %d of 16384 from stock's", name, off);
}

int main(void) {
    const size_t n = sizeof stock_gen / sizeof stock_gen[0];
    memcpy(rec_image, stock_record, sizeof rec_image);
    CHECK(!(cal_check(CAL_REC) & CAL_BAD_GEN), "the record's generator part is taken: %X", cal_check(CAL_REC));
    gen_set_group(group);
    gen_init();
    CHECK(gen_present() && !gen_levels_fixed(), "fitted, its levels from the record");
    CHECK(regs[0x90] == 0 && regs[0xB8] == 1, "off after the start");
    uint16_t zero = stock_gen[0].r56;  // no offset in the first row
    CHECK(regs[0x56] == zero && regs[0x57] == zero, "0 V at the start and for the shut group: %04X %04X, stock %04X", regs[0x56],
          regs[0x57], zero);
    for (size_t i = 0; i < n; i++) {
        bool set = gen_set_load(stock_gen[i].load) && gen_set_freq((double)stock_gen[i].hz) && gen_set_offset(0) &&
                   gen_set_amplitude(stock_gen[i].amp) && gen_set_offset(stock_gen[i].off) && gen_shape(GEN_SINE);
        CHECK(set, "row %u taken: %d mV %d mV %ld Hz %u ohm", (unsigned)i, stock_gen[i].amp, stock_gen[i].off, stock_gen[i].hz,
              stock_gen[i].load);
        CHECK(regs[0x54] == stock_gen[i].r54 && regs[0x5B] == stock_gen[i].r5b && regs[0x56] == stock_gen[i].r56,
              "%d mV %d mV %ld Hz %u ohm: 54=%04X 5B=%04X 56=%04X, stock %04X %04X %04X", stock_gen[i].amp, stock_gen[i].off,
              stock_gen[i].hz, stock_gen[i].load, regs[0x54], regs[0x5B], regs[0x56], stock_gen[i].r54, stock_gen[i].r5b,
              stock_gen[i].r56);
        CHECK(regs[0x90] == 1 && regs[0xB8] == 0, "on");
    }
    same_wave("sine", stock_sine, 1);
    CHECK(gen_set_freq(1000) && gen_set_symmetry(25) && gen_load(GEN_RAMP, true), "ramp, rising for 25 %%");
    same_wave("ramp", stock_ramp, 16);
    CHECK(gen_set_offset(1000) && regs[0x56] != zero, "1 V of offset");
    gen_output(false);
    CHECK(regs[0x56] == zero && regs[0x90] == 0 && regs[0xB8] == 1, "off again, at 0 V: 56=%04X", regs[0x56]);
    CHECK(gen_freq_max(GEN_SINE) == 25e6, "the sine to 25 MHz, as stock's on this model");
    CHECK(n > 70, "%u rows", (unsigned)n);
    printf("gen_ls: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
