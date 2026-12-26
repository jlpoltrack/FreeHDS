// selfcal_ui.c: the prompts, the way through the steps and the results, on a scope whose ADC halves interleave (both steps)
// and on the HDS2202S (the zero step alone).
#include <stdio.h>
#include <string.h>

#include "keys.h"
#include "scope.h"
#include "scope_ui.h"
#include "selfcal.h"
#include "selfcal_ui.h"
#include "ui/widgets.h"

static int failures, checks;
#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

static bool halves, done;
static const char *title, *text;
static const ui_key_t *keys;
static int started, resets;  // the step last started + 1
static struct ilv_cal trims;
static struct selfcal_report report;

bool scope_interleaves(void) { return halves; }
const struct ilv_cal *scope_ilv(void) { return &trims; }
const char *scope_range_name(int r) { return r ? "20mV" : "10mV"; }
unsigned scope_range_mv(int r) { return r ? 20 : 10; }
float scope_dac_per_count(int ch, int r) { return (void)ch, (void)r, 2.0f; }
void scope_ui_msg(const char *t, const char *s, const ui_key_t *k) { title = t, text = s, keys = k; }
void scope_ui_msg_close(void) { title = 0; }
void scope_ui_toast_clear(void) {}
void scope_ui_toast(const char *s, uint32_t now) { (void)s, (void)now; }
const struct selfcal_report *selfcal_report(void) { return &report; }
long selfcal_offset_uv(int dac, float dpc, unsigned mv) { return (long)((double)dac / (double)dpc * mv * 40); }
const char *selfcal_message(void) { return "why"; }
bool selfcal_start(enum selfcal_step s, uint32_t now) { return (void)now, started = (int)s + 1, true; }
enum selfcal_state selfcal_state(void) { return done ? SELFCAL_DONE : SELFCAL_FAILED; }
enum selfcal_step selfcal_step_now(void) { return (enum selfcal_step)(started - 1); }
void selfcal_reset_trims(void) { resets++; }

char *ui_fmt_fixed(char *buf, int32_t v, uint8_t decimals) { return sprintf(buf, "%ld/%d", (long)v, decimals), buf; }

static unsigned columns(void) {  // of the results' first line
    unsigned n = 1;
    for (const char *p = text; *p && *p != '\n'; p++) n += *p == '\t';
    return n;
}

static void both(void) {
    halves = true;
    selfcal_ui_ask();
    CHECK(strcmp(title, "Self calibration 1/2") == 0 && keys[1].live);
    selfcal_ui_key(KEY_F2, 0);
    CHECK(strcmp(title, "Self calibration 2/2") == 0);
    selfcal_ui_key(KEY_BACK, 0);
    selfcal_ui_ask();
    selfcal_ui_key(KEY_F1, 0);
    CHECK(started == SELFCAL_ZERO + 1 && !selfcal_ui_shown());
    done = true;
    selfcal_ui_finished(0);
    CHECK(strcmp(title, "Self calibration 2/2") == 0);
    selfcal_ui_key(KEY_F1, 0);
    CHECK(started == SELFCAL_IMAGE + 1);
    selfcal_ui_finished(0);
    CHECK(strcmp(title, "Trim results") == 0 && columns() == 5);
    selfcal_ui_key(KEY_F1, 0);
    selfcal_ui_reset_ask();
    CHECK(strstr(text, "image"));
    selfcal_ui_key(KEY_BACK, 0);
}

static void zero_alone(void) {
    halves = false, started = 0;
    selfcal_ui_ask();
    CHECK(strcmp(title, "Self calibration") == 0 && keys[0].live && !keys[1].live && keys[3].live);
    selfcal_ui_key(KEY_F2, 0);  // no key there: as any other, it quits
    CHECK(!title && !selfcal_ui_shown() && !started);
    selfcal_ui_ask();
    selfcal_ui_key(KEY_F1, 0);
    CHECK(started == SELFCAL_ZERO + 1);
    selfcal_ui_finished(0);
    CHECK(strcmp(title, "Trim results") == 0 && columns() == 3 && !strstr(text, "5A") && strstr(text, "\n10mV\t-70/1\t30/1\n"));
    selfcal_ui_key(KEY_F1, 0);
    CHECK(!title);
    done = false;
    selfcal_ui_ask();
    selfcal_ui_key(KEY_F1, 0);
    selfcal_ui_finished(0);
    CHECK(strcmp(title, "Self calibration stopped") == 0 && strcmp(text, "why") == 0);
    selfcal_ui_key(KEY_BACK, 0);
    selfcal_ui_reset_ask();
    CHECK(!strstr(text, "image") && strstr(text, "zero trims"));
    selfcal_ui_key(KEY_F1, 0);
    CHECK(resets == 1);
}

int main(void) {
    trims.r[0].zero[0] = -35, trims.r[0].zero[1] = 15;
    both();
    zero_alone();
    printf("test_selfcal_ui: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
