// The MCU's own time in a Verilated core's test, whose time passes on the FPGA's bus alone: what sinc_columns takes (some 8 us a
// column, tools/curvemodel.py), while mcu_time is set. Linked with --wrap=sinc_columns (CMakeLists.txt gw_mcu_time)
#ifndef GW_MCU_TIME_H
#define GW_MCU_TIME_H

#include <stdbool.h>
#include <stdint.h>

#include "gw_model.h"
#include "sinc.h"

static bool mcu_time;
void __real_sinc_columns(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n);
void __wrap_sinc_columns(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n);
void __wrap_sinc_columns(const int16_t *p, int32_t at, uint32_t step, int32_t from, int32_t to, struct sinc_span *out, unsigned n) {
    __real_sinc_columns(p, at, step, from, to, out, n);
    if (mcu_time) gw_run_us(8 * n);
}

#endif
