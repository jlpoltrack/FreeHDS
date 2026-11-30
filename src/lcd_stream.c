#include "lcd_stream.h"

#include "log.h"

static const struct lcd_stream_hw *hw;
static bool dma, active, first_seen;
static uint32_t t_start, last_us;

static uint32_t since_us(void) { return (hw->ticks() - t_start) / hw->ticks_per_us; }

void lcd_stream_init(const struct lcd_stream_hw *h, bool use_dma) {
    hw = h;
    dma = use_dma;
    active = false;
    first_seen = false;
    last_us = 0;
}

static void end(void) {
    hw->stop();
    active = false;
    last_us = since_us();
}

// An error or a hang: stop, send the (untouched) frame by the CPU, and leave DMA off
static void fail(const char *why) {
    log_printf("lcd: DMA %s, frame sent by the CPU, DMA off", why);
    hw->stop();
    active = false;
    dma = false;
    hw->cpu_send();
    last_us = since_us();
}

void lcd_stream_poll(void) {
    if (!active) return;
    if (hw->failed()) fail("transfer error");
    else if (hw->done()) end();
    else if (since_us() > LCD_STREAM_TIMEOUT_US) fail("transfer hung");
}

bool lcd_stream_busy(void) {
    lcd_stream_poll();
    return active;
}

bool lcd_stream_begin(void) {
    if (lcd_stream_busy()) return false;
    t_start = hw->ticks();
    if (!dma) {
        hw->cpu_send();
        last_us = since_us();
        return true;
    }
    hw->start();
    active = true;
    if (!first_seen) {  // once: spin on it to time it exactly (later frames: to the poll that sees it)
        first_seen = true;
        lcd_stream_wait();
        if (dma) log_printf("lcd: first frame by DMA in %lu us", (unsigned long)last_us);
    }
    return true;
}

void lcd_stream_wait(void) {
    while (lcd_stream_busy()) {
    }
}

uint32_t lcd_stream_us(void) { return last_us; }
bool lcd_stream_dma(void) { return dma; }
