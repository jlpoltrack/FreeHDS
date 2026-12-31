// The record's middle 4096 samples through fft.c, in buffers that are there: read into the record buffer, transformed in
// the decoder's. Nothing on the screen yet: the trial's figures over SCPI (docs/spectrum.md).
#include "spectrum.h"

#include <stdbool.h>
#include <stdint.h>

#include "decode_scpi.h"
#include "deepread.h"
#include "fft.h"
#include "gd32f303.h"
#include "hw.h"
#include "modes.h"
#include "scope.h"
#include "scpi.h"
#include "usb.h"

#define ERR_NO_DATA (-230)

// The highest level's place in 1/256 bin, by a parabola through it and its neighbours
static uint32_t peak_at(const uint16_t *lv, uint32_t *level) {
    uint32_t top = 3;  // past DC and what the window spreads of it
    for (uint32_t k = 4; k < FFT_BINS - 1U; k++) {
        if (lv[k] > lv[top]) top = k;
    }
    int32_t a = lv[top - 1U], b = lv[top], c = lv[top + 1U], bend = 2 * b - a - c;
    int32_t off = bend > 0 ? (c - a) * 128 / bend : 0;
    *level = (uint32_t)(b + (c - a) * off / 1024);
    return (uint32_t)((int32_t)(top * 256U) + off);
}

// :DEBug:SPECtrum? [1|2]: <read us>,<transform us>,<sample rate>,<highest peak's Hz>,<its dB below a full-scale sine>
static int q_spectrum(const scpi_req_t *req, scpi_out_t *out) {
    long ch = 1;
    if (req->params[0] && (!scpi_param_long(req->params, &ch) || ch < 1 || ch > 2)) return SCPI_ERR_ILLEGAL_VALUE;
    struct scope_channel c;
    struct scope_window w;
    if (modes_current() != MODE_SCOPE || !decode_scpi_ready() || usb_tx_busy() || !scope_has_record()) return ERR_NO_DATA;
    scope_channel((int)ch, &c);
    scope_window(&w);
    if (!c.on || w.peak || w.len < FFT_LEN || !(w.rate_hz > 0)) return ERR_NO_DATA;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    uint32_t mhz = rcu_ck_sys() / 1000000U, t0 = DWT->CYCCNT;
    if (deep_read_at((int)ch, deep_buffer(), (w.len - FFT_LEN) / 2U, FFT_LEN) != (int)FFT_LEN) return ERR_NO_DATA;
    uint32_t t1 = DWT->CYCCNT;
    int16_t *x = decode_lend();
    const int8_t *s = deep_buffer();
    for (uint32_t i = 0; i < FFT_LEN; i++) x[i] = (int16_t)(s[i] * 64);
    fft_levels(x);
    uint32_t level, at = peak_at((const uint16_t *)x, &level), t2 = DWT->CYCCNT;

    scpi_out_int(out, (long)((t1 - t0) / mhz));
    scpi_out_str(out, ",");
    scpi_out_int(out, (long)((t2 - t1) / mhz));
    scpi_out_str(out, ",");
    scpi_out_sci(out, w.rate_hz, 6);
    scpi_out_str(out, ",");
    scpi_out_sci(out, w.rate_hz * (double)at / (256.0 * FFT_LEN), 6);
    scpi_out_str(out, ",");
    scpi_out_sci(out, (double)((float)((int32_t)level - FFT_ONE - 7 * 512) * FFT_DB), 3);  // full scale: 128 counts
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {
    {":DEBug:SPECtrum", NULL, q_spectrum, NULL},
};

void spectrum_scpi_register(void) { SCPI_REGISTER(cmds); }
