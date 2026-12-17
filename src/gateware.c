#include "gateware.h"

#include "battery.h"
#include "board.h"
#include "fpga.h"
#include "fpgaflash.h"
#include "gateware_scpi.h"
#include "gd32f303.h"
#include "hw.h"
#include "loader_mgr.h"
#include "log.h"
#include "pinmap.h"
#include "spi1_hw.h"
#include "usb.h"

// docs/gateware-registers.md, gateware/rtl/fh_regs.vh
#define FH_ID0 0x00U
#define FH_ID1 0x04U
#define FH_REBOOT_ADDR 0x0AU
#define FH_REBOOT_KEY 0x0BU

static int reload_from = -1;

static enum gw_running running(void) {
    for (int i = 0; i < 256; i++) (void)fpga_read(FPGA_READY);  // 40 us: lines nobody drives settle to their pull-ups
    if (fpga_read(FPGA_READY) != 1U) return GW_NONE;
    return fpga_read(FH_ID0) == 0x4648U && fpga_read(FH_ID1) == 0x4453U ? GW_FREEHDS : GW_STOCK;
}

static bool power_ok(void) { return usb_configured() || battery_mv() >= LOADER_MIN_MV; }

// --- pinmap.c's lines ---

// PD0-15: D2 D3 - - NOE NWE - NE D13 D14 D15 A16 A17 A18 D0 D1; PE2-15: A23 A19 A20 A21 A22 D4-D12
#define PD_BUS 0xFFB3U
#define PE_BUS 0xFFFCU
#define PD_DATA 0xC703U
#define PE_DATA 0xFF80U

void hw_put(uint32_t l) {  // shifts, not a loop: a code's shortest phase is 1.5 us
    uint32_t d = (l >> 2 & 3U) | (l >> 25 & 3U) << 4 | (l >> 24 & 1U) << 7 | (l >> 13 & 7U) << 8 | (l >> 16 & 7U) << 11 |
                 (l & 3U) << 14;
    uint32_t e = (l >> 23 & 1U) << 2 | (l >> 19 & 15U) << 3 | (l >> 4 & 0x1FFU) << 7;
    GPIO_BOP(GPIOE) = e | (~e & PE_BUS) << 16;
    GPIO_BOP(GPIOD) = d | (~d & PD_BUS) << 16;
}

void hw_data_out(int on) {  // or inputs with the pull that hw_put's level chose: up in every read
    gpio_config(GPIOD, PD_DATA, on ? GPIO_OUT_PP | GPIO_2MHZ : GPIO_IN_PULLUP);
    gpio_config(GPIOE, PE_DATA, on ? GPIO_OUT_PP | GPIO_2MHZ : GPIO_IN_PULLUP);
}

uint16_t hw_get(void) {
    uint32_t d = GPIO_ISTAT(GPIOD), e = GPIO_ISTAT(GPIOE);
    return (uint16_t)((d >> 14 & 3U) | (d & 3U) << 2 | (e >> 7 & 0x1FFU) << 4 | (d >> 8 & 7U) << 13);
}

uint32_t hw_now(void) { return DWT->CYCCNT; }
void hw_feed(void) { board_watchdog_feed(); }

void hw_quiet(int on) {
    if (on) __disable_irq();
    else __enable_irq();
}

static void lines_by_hand(void) {
    hw_put(0x07FFFFFFU);
    gpio_config(GPIOD, PD_BUS & ~PD_DATA, GPIO_OUT_PP | GPIO_2MHZ);
    gpio_config(GPIOE, PE_BUS & ~PE_DATA, GPIO_OUT_PP | GPIO_2MHZ);
    hw_data_out(0);
}

void hw_burst(int write, uint32_t n) {
    fpga_bus_init();
    for (uint32_t i = 0; i < n; i++) {
        if (write) fpga_write(6U, 0x5AA5U);
        else (void)fpga_read(6U);
    }
    __DSB();
    lines_by_hand();
}

static bool clock_ok(void) {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    return rcu_ck_sys() == PM_HZ;
}

#define HOLD_US 10000U  // the first round's codes; each round doubles it
#define ROUNDS 6U       // 1.9 s in all

static size_t map(void *dst, size_t cap) {
    if (cap < sizeof(pm_result_t) || !clock_ok()) return 0;
    __DSB();
    lines_by_hand();
    pm_run(dst, HOLD_US, ROUNDS);
    fpga_bus_init();
    return sizeof(pm_result_t);
}

// --- the module ---

static const struct gw_hw hw = {running, power_ok, map};

void gateware_init(void) {
    ff_init(&spi1_hw_bus, spi1_hw_hold);
    gateware_scpi_register(&hw);
}

void gateware_poll(void) { ff_poll(); }

bool gateware_busy(void) {
    struct ff_status st;
    ff_status(&st);
    return st.state == FF_BUSY;
}

bool gateware_reload_due(void) {
    if (reload_from < 0) reload_from = gateware_take_reload();
    return reload_from >= 0;
}

void gateware_reload(void) {
    if (reload_from < 0) return;
    if (running() == GW_FREEHDS) {
        fpga_write(FH_REBOOT_ADDR, (uint16_t)reload_from);
        fpga_write(FH_REBOOT_KEY, 0xB007U);
    } else if (clock_ok()) {  // the mapping gateware: it must learn the lines first
        lines_by_hand();
        pm_reload((uint32_t)reload_from, HOLD_US, ROUNDS);
        fpga_bus_init();
    }
    reload_from = -1;
}
