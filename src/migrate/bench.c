// :DEBug:BENCH?, the migration image's measurement of the flash beyond the zero-wait area (docs/plan-layout.md 9, H1-H3):
// the same bitwise CRC-32 kernel run from a copy in the fast flash and from one beyond 0x08040000 (ld/app.ld.in puts
// `.slowbench` there), over RAM (code fetch cost); the fast kernel reading 8 KB of flash in each zone (byte reads); and
// a word-sum loop in the fast flash over the same (word reads). Cycles per byte or word, x1000, from DWT. Interrupts
// are off only during one timed call, which is kept near 40 ms by the byte count.
#include <stddef.h>
#include <stdint.h>

#include "board.h"
#include "deepread.h"
#include "gd32f303.h"
#include "hw.h"
#include "layout.h"
#include "migrate.h"
#include "scpi.h"

#define KERNEL(name, sect)                                                               \
    __attribute__((noinline, optimize("O2"), section(sect))) static uint32_t name(const uint8_t *p, size_t n) { \
        uint32_t c = ~0U;                                                                \
        while (n--) {                                                                    \
            c ^= *p++;                                                                   \
            for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320U & (0U - (c & 1U))); \
        }                                                                                \
        return ~c;                                                                       \
    }
KERNEL(kernel_fast, ".text.bench_fast")
KERNEL(kernel_slow, ".slowbench")

__attribute__((noinline, optimize("O2"), section(".text.bench_fast"))) static uint32_t sum_words(const uint8_t *p, size_t n) {
    const volatile uint32_t *w = (const volatile uint32_t *)(const void *)p;
    uint32_t s = 0;
    for (size_t i = 0; i < n / 4U; i++) s += w[i];
    return s;
}

#define SLOW_REGION SLOT_A_BASE       // beyond 0x08040000, whatever it holds
#define FAST_REGION STAGE0_BASE       // in the first 256 KB
#define FMC_WS_ADDR 0x40022000U
#define FMC_WSEN_ADDR 0x400220FCU
#define NMAX 8000U
#define TARGET_MS 40U

uint32_t migrate_cycles(void) { return DWT->CYCCNT; }
uint32_t migrate_cycles_per_us(void) { return rcu_ck_sys() / 1000000U; }

static uint32_t timed(uint32_t (*f)(const uint8_t *, size_t), const uint8_t *p, size_t n) {
    board_watchdog_feed();
    __asm volatile("cpsid i" ::: "memory");
    uint32_t c0 = DWT->CYCCNT;
    volatile uint32_t sink = f(p, n);
    uint32_t c = DWT->CYCCNT - c0;
    __asm volatile("cpsie i" ::: "memory");
    (void)sink;
    board_watchdog_feed();
    return c;
}

// Milli-cycles per unit (byte or word) at an n that keeps a call near TARGET_MS, the best of two; *USED the bytes
static uint32_t measure(uint32_t (*f)(const uint8_t *, size_t), const uint8_t *p, size_t unit, uint32_t *used) {
    uint32_t budget = rcu_ck_sys() / 1000U * TARGET_MS;
    size_t n = 256;
    uint32_t c = timed(f, p, n);
    while (n < NMAX && (uint64_t)c * 4U < budget) {
        n = n * 4U < NMAX ? n * 4U : NMAX;
        c = timed(f, p, n);
    }
    uint32_t c2 = timed(f, p, n);
    if (c2 < c) c = c2;
    *used = (uint32_t)n;
    return (uint32_t)((uint64_t)c * 1000U / (n / unit));
}

static void kv(scpi_out_t *out, const char *key, long v) {
    if (out->len) scpi_out_str(out, ",");
    scpi_out_str(out, key);
    scpi_out_str(out, "=");
    scpi_out_int(out, v);
}

static void kvx(scpi_out_t *out, const char *key, uint32_t v) {
    char h[9];
    for (int i = 0; i < 8; i++) h[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15U];
    h[8] = 0;
    if (out->len) scpi_out_str(out, ",");
    scpi_out_str(out, key);
    scpi_out_str(out, "=0x");
    scpi_out_str(out, h);
}

// :DEBug:BENCH? -> hclk (Hz), FMC_WS and FMC_WSEN (as read), the two kernels' addresses and the two regions, then
// <test>_<zone>=<milli-cycles per byte (words for w_)> with n_<test>_<zone> the bytes used, and crc_equal=1 when both
// kernels gave the same CRC. exec_*: kernel fetch from the zone, data in RAM; rd_*: the fast kernel reading flash in
// the zone; w_*: the fast word loop reading it. The record buffer is only read.
static int q_bench(const scpi_req_t *req, scpi_out_t *out) {
    (void)req;
    const uint8_t *ram = (const uint8_t *)deep_buffer(), *fast = (const uint8_t *)(uintptr_t)FAST_REGION,
                  *slow = (const uint8_t *)(uintptr_t)SLOW_REGION;
    uint32_t n;
    kv(out, "hclk", (long)rcu_ck_ahb());
    kvx(out, "fmc_ws", REG32(FMC_WS_ADDR));
    kvx(out, "fmc_wsen", REG32(FMC_WSEN_ADDR));
    kvx(out, "kernel_fast", (uint32_t)(uintptr_t)kernel_fast);
    kvx(out, "kernel_slow", (uint32_t)(uintptr_t)kernel_slow);
    kvx(out, "fast_region", FAST_REGION);
    kvx(out, "slow_region", SLOW_REGION);
    kv(out, "exec_fast", (long)measure(kernel_fast, ram, 1, &n));
    kv(out, "n_exec_fast", (long)n);
    kv(out, "exec_slow", (long)measure(kernel_slow, ram, 1, &n));
    kv(out, "n_exec_slow", (long)n);
    kv(out, "rd_fast", (long)measure(kernel_fast, fast, 1, &n));
    kv(out, "n_rd_fast", (long)n);
    kv(out, "rd_slow", (long)measure(kernel_fast, slow, 1, &n));
    kv(out, "n_rd_slow", (long)n);
    kv(out, "w_fast", (long)measure(sum_words, fast, 4, &n));
    kv(out, "n_w_fast", (long)n);
    kv(out, "w_slow", (long)measure(sum_words, slow, 4, &n));
    kv(out, "n_w_slow", (long)n);
    kv(out, "crc_equal", kernel_fast(ram, 64) == kernel_slow(ram, 64) ? 1 : 0);
    return SCPI_OK;
}

static const scpi_cmd_t cmds[] = {{":DEBug:BENCH", NULL, q_bench, NULL}};

void bench_register(void) { SCPI_REGISTER(cmds); }
