// The mapping program on the scope: runs from RAM, started over SWD by tools/re/pinmap.py while FreeHDS is halted.
// It writes no flash. Afterwards it keeps the power on; the power key held 1 s switches off.
#include "../../../src/gd32f303.h"
#include "pinmap.h"

#define DEMCR REG32(0xE000EDFCU)
#define DWT_CTRL REG32(0xE0001000U)
#define DWT_CYCCNT REG32(0xE0001004U)
#define NVIC_ICER(n) REG32(0xE000E180U + 4U * (n))
#define SYST_CSR REG32(0xE000E010U)
#define DMA1_BASE 0x40020400U

// PD0-15: D2 D3 - - NOE NWE - NE D13 D14 D15 A16 A17 A18 D0 D1; PE2-15: A23 A19 A20 A21 A22 D4-D12
#define PD_BUS 0xFFB3U
#define PE_BUS 0xFFFCU
#define PD_DATA 0xC703U
#define PE_DATA 0xFF80U

pm_result_t pm_result __attribute__((section(".result")));
extern uint32_t _sbss[], _ebss[];

static void config(uint32_t port, uint32_t pins, uint32_t mode) {
    for (uint32_t half = 0; half < 2U; half++) {
        uint32_t v = REG32(port + 4U * half);
        for (uint32_t i = 0; i < 8U; i++) {
            if (pins >> (8U * half + i) & 1U) v = (v & ~(0xFU << (4U * i))) | mode << (4U * i);
        }
        REG32(port + 4U * half) = v;
    }
}

void hw_put(uint32_t l) {  // shifts, not a loop: a code's shortest phase is 1.5 us
    uint32_t d = (l >> 2 & 3U) | (l >> 25 & 3U) << 4 | (l >> 24 & 1U) << 7 | (l >> 13 & 7U) << 8 | (l >> 16 & 7U) << 11 |
                 (l & 3U) << 14;
    uint32_t e = (l >> 23 & 1U) << 2 | (l >> 19 & 15U) << 3 | (l >> 4 & 0x1FFU) << 7;
    GPIO_BOP(GPIOE) = e | (~e & PE_BUS) << 16;
    GPIO_BOP(GPIOD) = d | (~d & PD_BUS) << 16;
}

void hw_data_out(int on) {  // push-pull 2 MHz, or input with the pull that hw_put's level chose: up in every read
    config(GPIOD, PD_DATA, on ? 0x2U : 0x8U);
    config(GPIOE, PE_DATA, on ? 0x2U : 0x8U);
}

uint16_t hw_get(void) {
    uint32_t d = GPIO_ISTAT(GPIOD), e = GPIO_ISTAT(GPIOE);
    return (uint16_t)((d >> 14 & 3U) | (d & 3U) << 2 | (e >> 7 & 0x1FFU) << 4 | (d >> 8 & 7U) << 13);
}

uint32_t hw_now(void) { return DWT_CYCCNT; }
void hw_feed(void) { FWDGT_CTL = FWDGT_KEY_RELOAD; }

void hw_burst(int write, uint32_t n) {
    volatile uint16_t *scratch = (volatile uint16_t *)(0x60000000U + (6U << 17));
    config(GPIOD, PD_BUS, 0xBU);  // AF push-pull 50 MHz, as the firmware
    config(GPIOE, PE_BUS, 0xBU);
    for (uint32_t i = 0; i < n; i++) {
        if (write) *scratch = 0x5AA5U;
        else (void)*scratch;
    }
    __asm volatile("dsb");
    hw_put(0x07FFFFFFU);
    config(GPIOD, PD_BUS & ~PD_DATA, 0x2U);
    config(GPIOE, PE_BUS & ~PE_DATA, 0x2U);
    hw_data_out(0);
}

static void __attribute__((noreturn)) idle(void) {
    uint32_t held = hw_now();
    for (;;) {
        hw_feed();
        if (!(GPIO_ISTAT(GPIOA) & 1U)) held = hw_now();
        if (hw_now() - held > PM_HZ) GPIO_BC(GPIOA) = 2U;  // power hold off
    }
}

void __attribute__((noreturn)) pm_main(void) {
    __asm volatile("cpsid i");
    GPIO_BOP(GPIOA) = 2U;  // power hold first
    config(GPIOA, 2U, 0x2U);
    hw_feed();
    SYST_CSR = 0;
    for (uint32_t i = 0; i < 3U; i++) NVIC_ICER(i) = 0xFFFFFFFFU;
    for (uint32_t ch = 0; ch < 7U; ch++) DMA_CHCTL(DMA0, ch) &= ~DMA_CHCTL_CHEN;  // FreeHDS's may use the bus
    if (REG32(RCU_BASE + 0x14U) & 2U) {  // DMA1 clocked
        for (uint32_t ch = 0; ch < 5U; ch++) DMA_CHCTL(DMA1_BASE, ch) &= ~DMA_CHCTL_CHEN;
    }
    for (uint32_t *p = _sbss; p < _ebss; p++) *p = 0;
    DEMCR |= 1U << 24;
    DWT_CTRL |= 1U;
    pm_result.magic = PM_MAGIC;
    if ((RCU_CFG0 & RCU_CFG0_SCSS) != RCU_SCSS_PLL) {
        pm_result.state = PM_WRONG_CLOCK;
        idle();
    }
    RCU_AHBEN |= RCU_AHBEN_EXMC;
    EXMC_SNCTL0 = 0x00001091U;
    EXMC_SNTCFG0 = 0x00010914U;
    hw_put(0x07FFFFFFU);
    hw_data_out(0);
    config(GPIOD, PD_BUS & ~PD_DATA, 0x2U);
    config(GPIOE, PE_BUS & ~PE_DATA, 0x2U);
    pm_run(&pm_result, 10000U, 6U);
    idle();
}
