// The HDS2202S's converter as its gateware's ADC_LIVE (52) shows it, for the fakes: its own pattern once both halves got the
// words for it, else a level. A wire can be stuck low or come a sample late, each channel's in the bits of its byte of 52
#ifndef FAKE_LS_ADC_H
#define FAKE_LS_ADC_H
#include <stdint.h>

static struct {
    uint16_t stuck, late;
    uint8_t on;         // bit 0 CH2's half, 1 CH1's
    uint32_t clock, step;  // moved by STEP a read (17 for 0)
} ls_adc;

static inline void ls_adc_word(uint32_t w) {
    uint8_t half = (uint8_t)(1U << (w >> 24 & 1U));
    if ((w >> 16 & 0xFFU) == 0x1EU) ls_adc.on = (uint8_t)((ls_adc.on & ~half) | ((w & 0x8000U) ? half : 0U));
}

static inline uint8_t ls_adc_byte(unsigned ch) {
    uint8_t stuck = (uint8_t)(ls_adc.stuck >> 8U * ch), late = (uint8_t)(ls_adc.late >> 8U * ch);
    uint32_t i = 8U * ls_adc.clock + 3U;
    uint8_t now = i % 10U < 5U ? 0x82U : 0x7DU, was = (i - 1U) % 10U < 5U ? 0x82U : 0x7DU;
    if (!(ls_adc.on & (ch ? 1U : 2U))) now = was = 0x91U;
    return (uint8_t)((((now & ~late) | (was & late)) & ~stuck) ^ 0x80U);
}

static inline uint16_t ls_adc_live(void) {
    ls_adc.clock += ls_adc.step ? ls_adc.step : 17U;
    return (uint16_t)(ls_adc_byte(1) << 8 | ls_adc_byte(0));
}
#endif
