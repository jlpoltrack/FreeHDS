#include "log.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "board.h"
#include "hw.h"
#include "scpi.h"

#define RING_SIZE 2048U  // power of two; at 115200 a full dump takes about 180 ms
#define LINE_MAX 120U

static char ring[RING_SIZE];
static volatile uint32_t head, tail;  // free-running; head moves only in log_printf, tail only in the IRQ
static volatile uint32_t dropped;     // lines lost to a full ring, counted in log_printf
static uint32_t reported;             // the rest is IRQ-only state
static uint32_t dump_start, dump_end;
static enum { IDLE, BODY, TRAILER } state;
static char trailer[96];  // also holds *IDN?'s reply
static size_t trailer_len, trailer_pos;
static char rx[16];
static size_t rx_len;
static volatile uint32_t rx_lines;  // command lines received (activity for auto-off)
static volatile bool loader_asked;

uint32_t log_rx_lines(void) { return rx_lines; }
bool log_tx_busy(void) { return state != IDLE; }

bool log_take_loader_request(void) {
    bool asked = loader_asked;
    loader_asked = false;
    return asked;
}

// --- formatter ---------------------------------------------------------------------------------------------

struct out {
    char *p;
    size_t n, cap;
};

static void put(struct out *o, char c) {
    if ((unsigned char)c < 0x20 || (unsigned char)c >= 0x7F) c = '.';  // one printable line per call
    if (o->n < o->cap) o->p[o->n++] = c;
}

static void field(struct out *o, const char *s, int len, int width, bool left, char fill) {
    for (int i = len; !left && i < width; i++) put(o, fill);
    for (int i = 0; i < len; i++) put(o, s[i]);
    for (int i = len; left && i < width; i++) put(o, ' ');
}

static void number(struct out *o, uint32_t v, uint32_t base, bool upper, bool neg, int width, bool left,
                   char fill) {
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[12], s[12];
    int n = 0;
    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while (v);
    if (neg && fill == '0') {  // the sign goes before zero padding
        put(o, '-');
        width--;
    } else if (neg) {
        tmp[n++] = '-';
    }
    for (int i = 0; i < n; i++) s[i] = tmp[n - 1 - i];
    field(o, s, n, width, left, fill);
}

static size_t format(char *buf, size_t cap, const char *f, va_list ap) {
    struct out o = {buf, 0, cap};
    for (; *f; f++) {
        if (*f != '%') {
            put(&o, *f);
            continue;
        }
        bool left = false, is_long = false;
        char fill = ' ';
        int width = 0;
        for (f++; *f == '-' || *f == '0'; f++) {
            if (*f == '-') left = true;
            else fill = '0';
        }
        if (left) fill = ' ';
        for (; *f >= '0' && *f <= '9'; f++) width = width * 10 + (*f - '0');
        for (; *f == 'l'; f++) is_long = true;
        switch (*f) {
            case 'd':
            case 'i': {
                int32_t v = is_long ? (int32_t)va_arg(ap, long) : va_arg(ap, int);
                number(&o, v < 0 ? 0U - (uint32_t)v : (uint32_t)v, 10, false, v < 0, width, left, fill);
                break;
            }
            case 'u':
            case 'x':
            case 'X': {
                uint32_t v = is_long ? (uint32_t)va_arg(ap, unsigned long) : va_arg(ap, unsigned);
                number(&o, v, *f == 'u' ? 10 : 16, *f == 'X', false, width, left, fill);
                break;
            }
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                field(&o, s, (int)strlen(s), width, left, ' ');
                break;
            }
            case 'c': {
                char c = (char)va_arg(ap, int);
                field(&o, &c, 1, width, left, ' ');
                break;
            }
            case '\0':
                return o.n;
            default:  // '%' and anything unsupported
                put(&o, *f);
                break;
        }
    }
    return o.n;
}

static size_t format_to(char *buf, size_t cap, const char *f, ...) __attribute__((format(printf, 3, 4)));
static size_t format_to(char *buf, size_t cap, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    size_t n = format(buf, cap, f, ap);
    va_end(ap);
    return n;
}

// --- buffer and USART0 -------------------------------------------------------------------------------------

void log_printf(const char *fmt, ...) {
    char line[LINE_MAX + 2];
    size_t n = format_to(line, LINE_MAX, "%lu ", board_millis());
    va_list ap;
    va_start(ap, fmt);
    n += format(line + n, LINE_MAX - n, fmt, ap);
    va_end(ap);
    line[n++] = '\r';
    line[n++] = '\n';
    uint32_t h = head;
    if (RING_SIZE - (h - tail) < n) {
        dropped++;
        return;
    }
    for (size_t i = 0; i < n; i++) ring[(h + i) & (RING_SIZE - 1U)] = line[i];
    __DMB();  // the bytes before the index that publishes them
    head = h + n;
}

size_t log_take(char *dst, size_t cap, uint32_t *lost) {
    uint32_t m = __get_PRIMASK();
    __disable_irq();
    size_t n = 0;
    if (state == IDLE) {  // a UART dump owns the ring until it ends
        uint32_t d = dropped;
        while (n < cap && tail != head) dst[n++] = ring[tail++ & (RING_SIZE - 1U)];
        *lost = d - reported;
        reported = d;
    } else {
        *lost = 0;
    }
    __set_PRIMASK(m);
    return n;
}

static void reply(const char *text, size_t len) {
    memcpy(trailer, text, len);
    trailer_len = len;
    trailer_pos = 0;
    state = TRAILER;
    USART_CTL0(USART0) |= USART_CTL0_TBEIE;
}

// ":SYSTem:LOADer" in its long or short form, any case (a line cut at sizeof rx matches nothing)
static bool is_loader_command(void) {
    if (rx_len == sizeof rx) return false;
    const char *p = rx, *end = rx + rx_len;
    if (p < end && *p == ':') p++;
    const char *colon = memchr(p, ':', (size_t)(end - p));
    return colon && scpi_mnemonic_match("SYSTem", 6, p, (size_t)(colon - p)) &&
           scpi_mnemonic_match("LOADer", 6, colon + 1, (size_t)(end - colon - 1));
}

static void command(void) {
    if (is_loader_command()) loader_asked = true;  // no reply, as over USB; main jumps to the loader
    if (state != IDLE) return;  // one reply at a time
    if (rx_len == 4 && memcmp(rx, "LOG?", 4) == 0) {
        dump_start = tail;
        dump_end = head;
        state = BODY;
        USART_CTL0(USART0) |= USART_CTL0_TBEIE;
    } else if (rx_len == 5 && memcmp(rx, "*IDN?", 5) == 0) {
        char idn[sizeof trailer];  // the same text as over USB: serial and version
        size_t n = scpi_idn(idn, sizeof idn - 2);
        idn[n++] = '\r';
        idn[n++] = '\n';
        reply(idn, n);
    }
}

static void transmit(void) {
    if (state == BODY) {
        if (tail != dump_end) {
            USART_DATA(USART0) = (uint8_t)ring[tail & (RING_SIZE - 1U)];
            tail = tail + 1;
            return;
        }
        uint32_t d = dropped;
        char end[sizeof trailer];
        size_t n = format_to(end, sizeof end - 2, "LOG END %lu %lu", dump_end - dump_start, d - reported);
        end[n++] = '\r';
        end[n++] = '\n';
        reported = d;
        reply(end, n);
    }
    if (state == TRAILER && trailer_pos < trailer_len) {
        USART_DATA(USART0) = (uint8_t)trailer[trailer_pos++];
        return;
    }
    state = IDLE;
    USART_CTL0(USART0) &= ~USART_CTL0_TBEIE;
}

void USART0_IRQHandler(void) {
    uint32_t stat = USART_STAT0(USART0);
    if (stat & (USART_STAT0_RBNE | USART_STAT0_ORERR)) {  // reading DATA after STAT0 clears both
        char c = (char)USART_DATA(USART0);
        if (c == '\n') {
            command();
            rx_len = 0;
            rx_lines++;
        } else if (c != '\r' && rx_len < sizeof rx) {
            rx[rx_len++] = c;  // a longer line stays at sizeof rx and matches nothing
        }
    }
    if ((USART_CTL0(USART0) & USART_CTL0_TBEIE) && (stat & USART_STAT0_TBE)) transmit();
}

void log_init(void) {
    RCU_APB2EN |= RCU_APB2_PA;
    RCU_APB2EN |= RCU_APB2_USART0;
    usart_init(USART0, 115200U);  // RCU reset first: drops whatever the bootloader left
    // TX idles high once the pin is the USART's: the bridge reads a low line as "scope off" and sleeps
    gpio_config(GPIOA, GPIO_PIN_9, GPIO_AF_PP | GPIO_50MHZ);
    gpio_config(GPIOA, GPIO_PIN_10, GPIO_IN_FLOATING);
    NVIC_SetPriority(USART0_IRQn, IRQ_PRIO);
    NVIC_EnableIRQ(USART0_IRQn);
}
