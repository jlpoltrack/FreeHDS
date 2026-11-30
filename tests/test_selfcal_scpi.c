// selfcal_scpi.c through scpi.c: the :SYSTem:TRIM commands, their replies and errors, with a flat 0 V model under selfcal.c.
#include <stdio.h>
#include <string.h>

#include "modes.h"
#include "scope.h"
#include "scope_ui.h"
#include "scpi.h"
#include "selfcal.h"
#include "selfcal_scpi.h"

static int failures, checks;

#define CHECK(cond, ...)                           \
    do {                                           \
        checks++;                                  \
        if (!(cond)) {                             \
            failures++;                            \
            printf("%s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                   \
            printf("\n");                          \
        }                                          \
    } while (0)

static enum app_mode mode = MODE_SCOPE;
static bool ui_busy;
static struct ilv_cal trims;
static int8_t flat[SELFCAL_N];

enum app_mode modes_current(void) { return mode; }
uint32_t board_millis(void) { return 5000; }
const struct ilv_cal *scope_ilv(void) { return &trims; }
uint32_t scope_unit_tag(void) { return 0x1A2B3C; }
float scope_dac_per_count(int ch, int range) {
    (void)ch;
    return range < 5 ? 1.86f * (float)(1 << range) : 3.7f;
}
unsigned scope_range_mv(int r) {
    static const unsigned mv[10] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000};
    return mv[r];
}
bool scope_ui_trim_start(enum selfcal_step step, uint32_t now) { return !ui_busy && selfcal_start(step, now); }

static bool o_begin(void *c, enum selfcal_step s, char *why, size_t cap) {
    (void)c;
    (void)s;
    (void)why;
    (void)cap;
    return true;
}
static void o_end(void *c) { (void)c; }
static unsigned o_mv(void *c, int r) {
    (void)c;
    return scope_range_mv(r);
}
static const char *o_name(void *c, int r) {
    (void)c;
    (void)r;
    return "r";
}
static bool o_range(void *c, int r) {
    (void)c;
    (void)r;
    return true;
}
static bool o_ready(void *c) {
    (void)c;
    return true;
}
static const int8_t *o_read(void *c, int ch) {
    (void)c;
    (void)ch;
    return flat;
}
static const struct ilv_cal *o_trims(void *c) {
    (void)c;
    return &trims;
}
static bool o_set(void *c, const struct ilv_cal *t) {
    (void)c;
    trims = *t;
    return true;
}
static float o_dpc(void *c, int ch, int r) {
    (void)c;
    return scope_dac_per_count(ch, r);
}
static bool o_gen(void *c, int mv) {
    (void)c;
    (void)mv;
    return true;
}
static const struct selfcal_ops OPS = {NULL, o_begin, o_end, o_mv, o_name, o_range, o_ready, o_read, o_trims, o_set, o_dpc, o_gen};

static char buf[512];
static scpi_out_t out = {.buf = buf, .cap = sizeof buf};
static char reply[1024];

static const char *run(const char *line) {
    static char lb[256];
    size_t n = strlen(line);
    memcpy(lb, line, n + 1);
    out.len = 0;
    out.overflow = false;
    reply[0] = 0;
    if (scpi_execute(lb, n, &out)) {
        size_t n = out.len;
        if (n && out.buf[n - 1] == '\n') n--;  // the transport's line end
        memcpy(reply, out.buf, n);
        reply[n] = 0;
    }
    return reply;
}

#define EXPECT(line, want)                                                                                \
    do {                                                                                                  \
        const char *got_ = run(line);                                                                     \
        checks++;                                                                                         \
        if (strcmp(got_, want) != 0) {                                                                    \
            failures++;                                                                                   \
            printf("%s:%d: %s -> \"%s\", want \"%s\"\n", __FILE__, __LINE__, line, got_, want);           \
        }                                                                                                 \
    } while (0)

static int last_error(void) {
    int e = scpi_error_pop();
    while (scpi_error_pop()) {
    }
    return e;
}

int main(void) {
    scpi_init("T", "0");
    selfcal_init(&OPS);
    selfcal_scpi_register();
    EXPECT(":SYSTem:TRIM:STATe?", "IDLE,NONE,0");
    EXPECT(":SYSTem:TRIM:MESSage?", "");
    run(":SYSTem:TRIM:RUN");
    CHECK(last_error() == SCPI_ERR_MISSING_PARAM, "RUN needs a step");
    run(":SYSTem:TRIM:RUN SIDEWAYS");
    CHECK(last_error() == SCPI_ERR_ILLEGAL_VALUE, "an unknown step");
    mode = MODE_METER;
    run(":SYSTem:TRIM:RUN ZERO");
    CHECK(last_error() == SCPI_ERR_EXEC && !selfcal_active(), "not off the scope screen");
    mode = MODE_SCOPE;
    ui_busy = true;
    run(":SYSTem:TRIM:RUN ZERO");
    CHECK(last_error() == SCPI_ERR_EXEC && !selfcal_active(), "not under a prompt");
    ui_busy = false;

    run(":syst:trim:run zero");  // short forms, any case
    CHECK(last_error() == 0 && selfcal_active(), "RUN ZERO starts");
    EXPECT(":SYSTem:TRIM:STATe?", "RUNNING,ZERO,0");
    run(":SYSTem:TRIM:RUN IMAGE");
    CHECK(last_error() == SCPI_ERR_EXEC, "one at a time");
    run(":SYSTem:TRIM:CLEar");
    CHECK(last_error() == SCPI_ERR_EXEC, "no clear while running");
    for (uint32_t t = 5000; selfcal_active() && t < 400000; t += 20) selfcal_poll(t);
    EXPECT(":SYSTem:TRIM:STATe?", "DONE,ZERO,1000");
    CHECK(strncmp(run(":SYSTem:TRIM:MESSage?"), "Zero offsets stored; largest reading left 0.", 44) == 0, "message: %s", reply);

    const char *r = run(":SYSTem:TRIM:RESults?");
    int entries = 1, commas = 0;
    for (const char *p = r; *p; p++) {
        entries += *p == ';';
        commas += *p == ',';
    }
    CHECK(entries == 10 && commas == 90, "ten entries of ten fields: %s", r);
    CHECK(strncmp(r, "0,0,0,0,0,", 10) == 0 && strstr(r, "32767,32767,1"), "a flat input: no trim, zero measured: %.80s", r);
    CHECK(strlen(r) < 400, "fits a 512-byte reply with room: %zu", strlen(r));

    trims.r[0].zero[0] = -14;  // the stored trims and what they remove, at 10 mV
    trims.r[3].d5a = 12;
    r = run(":SYSTem:TRIM:RESults?");
    CHECK(strncmp(r, "-14,0,0,-30,0,", 14) == 0 && strstr(r, ";0,0,12,0,0,"), "trims and offsets from the stored values: %.90s", r);

    run(":SYSTem:TRIM:RUN IMAGE");
    CHECK(last_error() == 0 && selfcal_active(), "RUN IMAGE");
    for (uint32_t t = 6000; t < 6400; t += 20) selfcal_poll(t);  // still at the first range's wait
    run(":SYSTem:TRIM:ABORt");
    EXPECT(":SYSTem:TRIM:STATe?", "CANCELLED,IMAGE,0");
    CHECK(trims.r[0].zero[0] == -14 && trims.r[3].d5a == 12, "abort keeps the trims");
    run(":SYSTem:TRIM:CLEar");
    CHECK(last_error() == 0 && trims.r[0].zero[0] == 0 && trims.r[3].d5a == 0, "CLEar");
    EXPECT(":SYSTem:TRIM:UNIT?", "1A2B3C");
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
