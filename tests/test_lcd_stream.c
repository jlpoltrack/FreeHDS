// lcd_stream.c on a fake DMA: it reads the frame a slice per call of the fake clock, like the channel reads it while
// the CPU runs. A UI loop that draws only when lcd_stream_busy() is false must see every frame arrive whole.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/lcd_stream.h"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

void log_printf(const char *fmt, ...) {
    char b[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    printf("  log: %s\n", b);
}

#define FRAME 64U  // half-words in the fake frame
static uint16_t frame[FRAME], received[FRAME];
static unsigned got;           // half-words the fake channel has moved
static bool running, lcd_write, hang, error;
static unsigned starts, stops, cpu_sends, slice = 8;
static uint32_t now_us;

static void hw_start(void) {
    CHECK(!running);
    lcd_write = true;
    running = true;
    got = 0;
    starts++;
}
// The fake channel advances on every look at it, as time passes between the polls of the main loop
static void advance(void) {
    if (!running || hang) return;
    for (unsigned i = 0; i < slice && got < FRAME; i++, got++) received[got] = frame[got];
}
static bool hw_done(void) {
    advance();
    return running && got == FRAME;
}
static bool hw_failed(void) { return error && running; }
static void hw_stop(void) {
    running = false;
    lcd_write = false;
    stops++;
}
static void hw_cpu(void) {
    lcd_write = true;
    memcpy(received, frame, sizeof frame);
    lcd_write = false;
    cpu_sends++;
    now_us += 3200;
}
static uint32_t hw_ticks(void) { return now_us * 4U; }  // 4 ticks a microsecond
static const struct lcd_stream_hw hw = {hw_start, hw_done, hw_failed, hw_stop, hw_cpu, hw_ticks, 4};

static void reset(bool dma) {
    memset(frame, 0, sizeof frame);
    memset(received, 0, sizeof received);
    running = lcd_write = hang = error = false;
    starts = stops = cpu_sends = 0;
    now_us = 1000;
    lcd_stream_init(&hw, dma);
}

// The main loop's use: draw into the frame only when not busy, then begin; time passes between passes
static void draw_pattern(uint16_t v) {
    for (unsigned i = 0; i < FRAME; i++) frame[i] = (uint16_t)(v + i);
}

static void test_no_tearing(void) {
    reset(true);
    uint16_t drawn = 0;
    int frames = 0;
    CHECK(!lcd_stream_busy());
    for (int pass = 0; pass < 400; pass++) {
        now_us += 60;  // a pass of the loop
        if (!lcd_stream_busy()) {
            if (frames) CHECK(memcmp(received, frame, sizeof frame) == 0);  // the last one arrived whole
            draw_pattern((uint16_t)(0x100 * (frames + 1)));
            drawn = (uint16_t)(0x100 * (frames + 1));
            CHECK(lcd_stream_begin());
            frames++;
            CHECK(frame[0] == drawn);
        }
    }
    CHECK(frames > 10);
    CHECK(starts == (unsigned)frames);
    CHECK(cpu_sends == 0 && lcd_stream_dma());
    CHECK(lcd_write == lcd_stream_busy());  // LCD_WRITE is 1 only while a transfer is in flight
}

// The fake does show tearing when the rule is broken (the check above has teeth)
static void test_tearing_is_visible(void) {
    reset(true);
    draw_pattern(1);
    lcd_stream_begin();
    slice = 4;
    draw_pattern(0x100);
    lcd_stream_begin();
    CHECK(lcd_stream_busy());
    draw_pattern(0x200);  // drawn while the transfer reads the frame
    slice = 8;
    lcd_stream_wait();
    CHECK(memcmp(received, frame, sizeof frame) != 0);
}

static void test_first_frame_timed(void) {
    reset(true);
    draw_pattern(1);
    CHECK(lcd_stream_begin());
    CHECK(!lcd_stream_busy());  // the first DMA frame is waited for
    CHECK(received[FRAME - 1] == frame[FRAME - 1]);
    CHECK(starts == 1 && stops == 1 && !lcd_write);
    draw_pattern(2);
    slice = 4;
    CHECK(lcd_stream_begin());
    CHECK(lcd_stream_busy());  // later frames return at once
    CHECK(!lcd_stream_begin() && starts == 2);  // refused while busy, nothing started
    slice = 8;
    lcd_stream_wait();
    CHECK(!lcd_stream_busy() && memcmp(received, frame, sizeof frame) == 0 && !lcd_write);
}

static void test_error_falls_back(void) {
    reset(true);
    draw_pattern(1);
    lcd_stream_begin();
    draw_pattern(5);
    error = true;
    slice = 4;
    CHECK(lcd_stream_begin());
    CHECK(lcd_stream_busy() == false);  // the error was seen at once: stopped, frame sent by the CPU
    CHECK(cpu_sends == 1 && !lcd_stream_dma() && !running && !lcd_write);
    CHECK(memcmp(received, frame, sizeof frame) == 0);
    error = false;
    draw_pattern(9);
    unsigned s = starts;
    CHECK(lcd_stream_begin() && cpu_sends == 2 && starts == s && !lcd_stream_busy());  // DMA stays off
    CHECK(memcmp(received, frame, sizeof frame) == 0);
    slice = 8;
}

static void test_hang_times_out(void) {
    reset(true);
    draw_pattern(1);
    lcd_stream_begin();
    hang = true;
    draw_pattern(3);
    CHECK(lcd_stream_begin());
    now_us += 5000;
    CHECK(lcd_stream_busy());  // not hung yet
    now_us += LCD_STREAM_TIMEOUT_US;
    CHECK(!lcd_stream_busy());
    CHECK(cpu_sends == 1 && !lcd_stream_dma() && !lcd_write && !running);
    CHECK(memcmp(received, frame, sizeof frame) == 0);
    hang = false;
}

static void test_no_dma(void) {
    reset(false);
    draw_pattern(7);
    CHECK(lcd_stream_begin() && !lcd_stream_busy());
    CHECK(starts == 0 && cpu_sends == 1 && memcmp(received, frame, sizeof frame) == 0);
    CHECK(lcd_stream_us() == 3200);
}

static void test_tick_wrap(void) {
    reset(true);
    draw_pattern(1);
    lcd_stream_begin();
    draw_pattern(2);
    slice = 1;
    now_us = 0xFFFFFFFFU / 4U - 100U;  // the 32-bit tick counter wraps inside the transfer
    lcd_stream_begin();
    int spins = 0;
    while (lcd_stream_busy() && spins++ < 1000) now_us += 7;
    CHECK(spins < 1000 && cpu_sends == 0 && lcd_stream_dma());  // a wrap is not a hang
    slice = 8;
}

int main(void) {
    test_no_tearing();
    test_tearing_is_visible();
    test_first_frame_timed();
    test_error_falls_back();
    test_hang_times_out();
    test_no_dma();
    test_tick_wrap();
    printf(failures ? "test_lcd_stream: %d FAILED\n" : "test_lcd_stream: ok\n", failures);
    return failures != 0;
}
