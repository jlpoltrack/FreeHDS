// The scope for test_gateware.py: the real commands (gateware_scpi.c, fpgaflash.c) on the fake chip, a line in on stdin,
// the reply as it would go over USB out, after four bytes of its length. Arguments: the chip's file, what runs, [power cut]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deepread.h"
#include "fake_fpgaflash.h"
#include "gateware_scpi.h"
#include "scpi.h"

static int8_t buffer[DEEP_LEN];
int8_t *deep_buffer(void) { return buffer; }
static enum gw_running what;
static enum gw_running running(void) { return what; }
static bool power_ok(void) { return true; }
static size_t map(void *dst, size_t cap) {
    memset(dst, 0, cap < 3424 ? cap : 3424);
    return 3424;
}

int main(int argc, char **argv) {
    static const struct gw_hw hw = {running, power_ok, map};
    if (argc < 3) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(mem, 1, sizeof mem, f) != sizeof mem) return 2;
    fclose(f);
    what = (enum gw_running)atoi(argv[2]);
    c.id = FF_JEDEC;
    c.budget = argc > 3 ? atol(argv[3]) : -1;
    ff_init(&bus, hold);
    scpi_init("1", "test");
    gateware_scpi_register(&hw);
    char line[SCPI_LINE_MAX + 2], text[512];
    while (fgets(line, sizeof line, stdin)) {
        scpi_out_t out = {.buf = text, .cap = sizeof text};
        uint32_t n = 0;
        if (scpi_execute(line, strlen(line) - 1U, &out)) n = (uint32_t)(out.len + out.ext_len + out.tail_nl);
        if (n) {
            fwrite(&n, 4, 1, stdout);
            fwrite(text, 1, out.len, stdout);
            if (out.ext_len) fwrite(out.ext, 1, out.ext_len, stdout);
            if (out.tail_nl) fputc('\n', stdout);
            fflush(stdout);
        }
        for (int i = 0; i < 300; i++) {
            struct ff_status st;
            ff_status(&st);
            if (st.state != FF_BUSY) break;  // or the clock runs round while nothing happens
            c.now += 20000U;
            ff_poll();
        }
        if (c.dead) break;
    }
    f = fopen(argv[1], "wb");
    if (!f || fwrite(mem, 1, sizeof mem, f) != sizeof mem || fclose(f)) return 2;
    return c.outside || c.wrong ? 3 : 0;
}
