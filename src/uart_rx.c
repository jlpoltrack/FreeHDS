#include "uart_rx.h"

void uart_rx_init(struct uart_rx *r, const volatile uint8_t *buf, uint32_t size) {
    r->buf = buf;
    r->size = size;
    r->tail = 0;
    r->st = (struct uart_stats){0};
}

uint32_t uart_rx_poll(struct uart_rx *r, uint32_t cnt, bool tc, bool bad, bool over, uart_rx_sink sink) {
    uint32_t head = (r->size - (cnt > r->size ? r->size : cnt)) % r->size;  // the next byte the DMA will store
    bool behind = head < r->tail;                                          // it has wrapped past the end since the last pass
    uint32_t n = behind ? r->size - r->tail + head : head - r->tail;
    if (tc != behind) over = true;
    for (uint32_t i = 0; i < n; i++) {
        char c = (char)r->buf[r->tail];
        r->tail = r->tail + 1U == r->size ? 0U : r->tail + 1U;
        sink(c, bad && i == n - 1U);
    }
    ub_add(&r->st, n, bad, over);
    return n;
}
