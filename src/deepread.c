// The whole record of one channel and the buffer it goes to; the backend (scope_hw.h) reads it, and
// scope_deep_restore() puts the acquisition setup back.
#include "deepread.h"

#include "scope.h"
#include "scope_hw.h"

static int8_t buf[DEEP_BUF_LEN] __attribute__((aligned(8)));  // aligned: lent to the meter's trend outside the scope
static struct deep_info info;

int8_t *deep_buffer(void) { return buf; }

int deep_read(int ch, int8_t *dst, unsigned n) { return deep_read_at(ch, dst, 0, n); }

int deep_read_at(int ch, int8_t *dst, uint32_t first, unsigned n) {
    struct scope_window w;
    scope_window(&w);
    if (first > w.len) first = w.len;
    if (n > w.len - first) n = w.len - first;
    if (n > DEEP_LEN) n = DEEP_LEN;
    info.ready_wait_ms = 0;
    // Stopped while reading: a capture finishing mid-read reset the window after the first block, and the
    // rest came at the screen's step (edges 25x too close, 2026-11-29). Nested in deep_hold() it is a no-op.
    bool held = deep_hold();
    struct scope_info si;
    scope_info(&si);
    if (!held && si.running && !scope_paused()) {  // refused (ours: busy_ms, stopping): a restore would restart
        info.timeouts++;                             // the capture under way, which a Stop may be waiting for
        return -1;
    }
    bool ok = scope_hw->record(ch, dst, first, n, w.len, &info);
    scope_deep_restore();
    deep_resume(held);
    if (!ok) {
        info.timeouts++;
        return -1;
    }
    info.reads++;
    return (int)n;
}

uint32_t deep_shown_first(unsigned n) {
    struct scope_window w;
    scope_window(&w);
    if (w.len <= n) return 0;  // stock's 8000: from 0 as ever
    if (w.roll) return w.len - n;
    struct scope_display d;
    scope_display(&d);
    int64_t c = (int64_t)d.map_start + d.map_span / 2 - (int64_t)(n / 2U);
    return (uint32_t)(c < 0 ? 0 : c > (int64_t)(w.len - n) ? (int64_t)(w.len - n) : c);
}

// Stop's and Run's writes as a pause: the screen and the status keep reading running (scope_pause)
bool deep_hold(void) {
    info.stopped_for_pair = scope_pause(true);
    if (!info.stopped_for_pair) return false;
    scope_hw->wait_stop();
    return true;
}

void deep_resume(bool was_running) {
    if (was_running) scope_pause(false);
}
