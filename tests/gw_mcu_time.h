// The MCU's own time in a Verilated core's test, whose time passes on the FPGA's bus alone: what sinc_columns takes (some 8 us a
// column, tools/curvemodel.py), while mcu_time is set. It takes sinc.c's place in the test (CMakeLists.txt gw_mcu_time)
#ifndef GW_MCU_TIME_H
#define GW_MCU_TIME_H

#include <stdbool.h>
#include <stdint.h>

#include "gw_model.h"
#include "sinc.h"

void sinc_columns_only(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n);
#define sinc_columns sinc_columns_only  // Apple's linker has no --wrap
#include "../src/sinc.c"
#undef sinc_columns

static bool mcu_time;
void sinc_columns(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n) {
    sinc_columns_only(p, at, step, from, to, out, n);
    if (mcu_time) gw_run_us(8 * n);
}

#endif
