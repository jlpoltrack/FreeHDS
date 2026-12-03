// XON/XOFF flow control toward the scope's TX (the bridge's radio drains slower than the 460800 baud line fills), hardware-free:
// tests/test_bridge_flow.py compiles it, and Hardware-OpenHDS's tests/test_flow_link.c runs it against the scope's side
// (src/uart_flow.c there). The scope stops sending at XOFF and goes on at XON; it ends a pause by itself after 1 s without
// XOFF (UART_FLOW_TIMEOUT_MS), so the bridge repeats XOFF while it holds the scope and XON a few times after it lets go.
// Flow bytes are sent only after the buffer first passed the high mark, never for a short reply (an older scope image, that
// does not know them, would see them as part of a command; the OTA self-test's *IDN? never gets there).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FLOW_XON 0x11U
#define FLOW_XOFF 0x13U
#define FLOW_REPEAT_MS 250U  // XOFF repeated while holding, XON repeated after letting go: four tries inside the scope's 1 s
#define FLOW_XON_REPEATS 2U  // XON sent again this many times after a resume (a lost XON costs 250 ms, not a timeout)
#define FLOW_HEADROOM_MIN 3072U

enum flow_action { FLOW_NONE, FLOW_SEND_XOFF, FLOW_REPEAT_XOFF, FLOW_SEND_XON, FLOW_REPEAT_XON };

struct flow {
  uint32_t high, low;  // buffer levels in bytes: XOFF at or above high, XON at or below low
  bool paused;
  uint8_t xon_left;
  uint32_t paused_at, last_ms;
  uint32_t last_pause_ms;  // the pause that FLOW_SEND_XON just ended
};

// The marks for a buffer of cap bytes. What can still arrive after XOFF: the scope's main-loop pass before it sees the byte
// (10 ms of 46 kB/s, 0.5 KB), bytes the bridge's own TX had queued ahead of the XOFF (a 244-byte BLE write, 0.25 KB),
// and the stack's delay before the next check (10 ms at most, 0.5 KB): about 1.3 KB, so cap/8 with a floor of 3 KB leaves
// more than twice that, and the UART driver's 8 KB ring is behind it.
static inline void flow_init(struct flow *f, uint32_t cap) {
  uint32_t head = cap / 8U > FLOW_HEADROOM_MIN ? cap / 8U : FLOW_HEADROOM_MIN;
  f->high = cap - head;
  f->low = f->high / 4U > 1024U ? f->high / 4U : 1024U;
  f->paused = false;
  f->xon_left = 0;
  f->paused_at = f->last_ms = f->last_pause_ms = 0;
}

// level: bytes waiting in the buffer; now_ms: any monotonic clock. Returns what to send (FLOW_XOFF or FLOW_XON as one byte)
static inline enum flow_action flow_step(struct flow *f, uint32_t level, uint32_t now_ms) {
  if (!f->paused) {
    if (level >= f->high) {
      f->paused = true;
      f->xon_left = 0;
      f->paused_at = f->last_ms = now_ms;
      return FLOW_SEND_XOFF;
    }
    if (f->xon_left && now_ms - f->last_ms >= FLOW_REPEAT_MS) {
      f->xon_left--;
      f->last_ms = now_ms;
      return FLOW_REPEAT_XON;
    }
    return FLOW_NONE;
  }
  if (level <= f->low) {
    f->paused = false;
    f->xon_left = FLOW_XON_REPEATS;
    f->last_pause_ms = now_ms - f->paused_at;
    f->last_ms = now_ms;
    return FLOW_SEND_XON;
  }
  if (now_ms - f->last_ms >= FLOW_REPEAT_MS) {
    f->last_ms = now_ms;
    return FLOW_REPEAT_XOFF;
  }
  return FLOW_NONE;
}

static inline uint8_t flow_byte(enum flow_action a) {
  return a == FLOW_SEND_XOFF || a == FLOW_REPEAT_XOFF ? (uint8_t)FLOW_XOFF : a == FLOW_NONE ? 0 : (uint8_t)FLOW_XON;
}

// True while the check needs to run on a timer even with no data coming
static inline bool flow_busy(const struct flow *f) { return f->paused || f->xon_left; }
