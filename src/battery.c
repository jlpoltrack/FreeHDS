#include "battery.h"

#ifndef BATTERY_HOST_TEST
#include "gd32f303.h"
#include "log.h"
#endif

// 1.194 mV per count off the charger (Tools-Bench hds25s/docs/bringup-notes.md, two points near 4.16 V).
// While charging the reading sits about 0.1 V high; linearity below 3.9 V is not yet checked.
#define UV_PER_COUNT 1194
#define AVG_N 64
#define PERIOD_MS 5

int battery_counts_to_mv(int counts) { return (int)(((long)counts * UV_PER_COUNT + 500) / 1000); }

// Typical Li-ion open-circuit curve under light load; stock's level thresholds span 3.54-4.06 V.
// Under load, 0 % where the board cuts out (~3.65 V, measured); the points between are unverified
static const int16_t curve_mv[] = {3650, 3700, 3750, 3800, 3850, 3900, 4000, 4100, 4180};
static const int8_t curve_pc[] = {0, 5, 12, 20, 30, 42, 65, 85, 100};

int battery_mv_to_percent(int mv) {
    const int n = (int)(sizeof curve_mv / sizeof curve_mv[0]);
    if (mv <= curve_mv[0]) return 0;
    if (mv >= curve_mv[n - 1]) return 100;
    for (int i = 1; i < n; i++) {
        if (mv <= curve_mv[i]) {
            int span = curve_mv[i] - curve_mv[i - 1];
            return curve_pc[i - 1] + (curve_pc[i] - curve_pc[i - 1]) * (mv - curve_mv[i - 1]) / span;
        }
    }
    return 100;
}

#ifndef BATTERY_HOST_TEST

static uint32_t sum, count, last_ms, log_ms;
static int raw_avg = -1;
static int busy;

// Stock's setup, as read from the chip while stock's app had run (it does not survive a power cycle):
// PC3/PC5 analog, scan mode, inserted ranks ch15 then ch13, long sample times, software trigger.
void battery_init(void) {
    RCU_APB2EN |= RCU_APB2_ADC0 | RCU_APB2_PC;
    // Stock's ADC clock APB2/12 = 10 MHz (ADCPSC 0101); left alone it is /2 = 60 MHz, above the 40 MHz limit
    RCU_CFG0 = (RCU_CFG0 & ~(RCU_CFG0_ADCPSC_LO | RCU_CFG0_ADCPSC_2)) | (1U << 14) | RCU_CFG0_ADCPSC_2;
    GPIO_CTL0(GPIOC) &= ~((0xFU << 12) | (0xFU << 20));  // PC3, PC5: analog input
    if (!(ADC0_CTL1 & ADC_CTL1_ADCON)) {
        ADC0_CTL0 = 0x100U;      // scan
        ADC0_SAMPT0 = 0x30C00U;  // ch13, ch15: 239.5 cycles
        ADC0_ISQ = 0x16BC00U;    // two inserted conversions: ch15, ch13
        ADC0_CTL1 = 0xF000U | ADC_CTL1_ADCON;
        for (volatile int i = 0; i < 2000; i++) {}  // > 14 ADC clocks before calibration
        ADC0_CTL1 |= ADC_CTL1_RSTCLB;
        for (int i = 0; i < 100000 && (ADC0_CTL1 & ADC_CTL1_RSTCLB); i++) {}
        ADC0_CTL1 |= ADC_CTL1_CLB;
        for (int i = 0; i < 100000 && (ADC0_CTL1 & ADC_CTL1_CLB); i++) {}
        log_printf("battery: ADC0 set up and calibrated (CTL1 %08lX)", (unsigned long)ADC0_CTL1);
    }
    ADC0_STAT = 0;
    ADC0_CTL1 |= ADC_CTL1_SWICST;
    busy = 1;
}

void battery_poll(uint32_t now) {
    if (!busy || now - last_ms < PERIOD_MS || !(ADC0_STAT & ADC_STAT_EOIC)) return;
    last_ms = now;
    sum += ADC0_IDATA0 & 0xFFFU;
    if (++count == AVG_N) {
        raw_avg = (int)((sum + AVG_N / 2) / AVG_N);
        sum = count = 0;
        if (now - log_ms >= 60000U || log_ms == 0) {
            log_ms = now ? now : 1;
            log_printf("battery: %d counts, %d mV, %d%%", raw_avg, battery_mv(), battery_percent());
        }
    }
    ADC0_STAT = 0;
    ADC0_CTL1 |= ADC_CTL1_SWICST;
}

int battery_raw(void) { return raw_avg; }
int battery_mv(void) { return raw_avg < 0 ? -1 : battery_counts_to_mv(raw_avg); }
int battery_percent(void) { return raw_avg < 0 ? -1 : battery_mv_to_percent(battery_mv()); }

#endif
