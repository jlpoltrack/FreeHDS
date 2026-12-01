// power_ui.c with gen_ui.c: releasing the power key (held past the box's 250 ms) must only redraw the screen shown.
// On the generator screen it called gen_ui_enter(), which closed a number edit in progress (review C7).
#include <stdio.h>
#include <string.h>

#include "battery.h"
#include "gen.h"
#include "gen_ui.h"
#include "sysmenu.h"
#include "keys.h"
#include "lcd.h"
#include "meter_ui.h"
#include "modes.h"
#include "power_ui.h"
#include "powermgr.h"
#include "scope_ui.h"
#include "ui/gfx.h"
#include "ui_time.h"
#include "usb.h"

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

// What the screens call, as stubs: the generator's state is a few variables
static uint8_t frame[GFX_FRAME_BYTES];
static double freq = 1000;
static int freq_sets, scope_redraws, meter_redraws;
static enum app_mode mode = MODE_GEN;

uint8_t *lcd_frame(void) { return frame; }
void lcd_palette(const uint16_t *rgb565, int n) { (void)rgb565, (void)n; }
void lcd_flush(void) {}
void lcd_flush_begin(void) {}
bool lcd_flush_busy(void) { return false; }
void lcd_flush_wait(void) {}
void ui_time_begin(int screen) { (void)screen; }
void ui_time_end(int screen) { (void)screen; }
// sysmenu.c: the System menu, never opened here
bool sysmenu_get(uint16_t id, int32_t *v) { (void)id, (void)v; return false; }
bool sysmenu_set(uint16_t id, int32_t v) { (void)id, (void)v; return false; }
bool sysmenu_action(uint16_t id) { (void)id; return false; }
bool sysmenu_msg_shown(void) { return false; }
int sysmenu_msg_key(int key) { (void)key; return 0; }
void sysmenu_msg_draw(void) {}
bool usb_configured(void) { return false; }
int battery_percent(void) { return 80; }
bool battery_charging(void) { return false; }
bool powermgr_battery_low(void) { return false; }
enum app_mode modes_current(void) { return mode; }
void scope_ui_redraw(void) { scope_redraws++; }
void meter_ui_redraw(void) { meter_redraws++; }

bool gen_is_on(void) { return false; }
enum gen_shape gen_shape_now(void) { return GEN_SINE; }
double gen_freq(void) { return freq; }
long gen_amplitude_mv(void) { return 1000; }
long gen_offset_mv(void) { return 0; }
int gen_duty(void) { return 50; }
int gen_symmetry(void) { return 50; }
bool gen_levels_fixed(void) { return false; }
double gen_freq_clamp(double hz) { return hz; }
bool gen_set_freq(double hz) {
    freq = hz;
    freq_sets++;
    return true;
}
bool gen_set_amplitude(long mv) { return (void)mv, true; }
bool gen_set_offset(long mv) { return (void)mv, true; }
bool gen_set_duty(int d) { return (void)d, true; }
bool gen_set_symmetry(int s) { return (void)s, true; }
void gen_output(bool on) { (void)on; }
bool gen_load(enum gen_shape s, bool out) { return (void)s, (void)out, true; }

int main(void) {
    uint32_t t = 10000;
    gen_ui_enter();
    gen_ui_key(KEY_F2, t);  // the frequency's number editor
    int before = freq_sets;
    gen_ui_key(KEY_UP, t);
    CHECK(freq_sets == before + 1, "the editor is open: Up changes the frequency");

    // the power key held 0.5 s: the box shows (from 250 ms), the release redraws
    power_ui_poll(false, t, 1000);  // key up: the hold's clock starts at the press
    CHECK(!power_ui_poll(true, t, 1000), "the hold is not complete");
    t += 500;
    CHECK(!power_ui_poll(true, t, 1000) && power_ui_shown(), "the box is up");
    t += 20;
    CHECK(!power_ui_poll(false, t, 1000) && !power_ui_shown(), "released: the box is gone");
    CHECK(scope_redraws == 0 && meter_redraws == 0, "only the generator screen redraws");

    before = freq_sets;
    gen_ui_key(KEY_UP, t);
    CHECK(freq_sets == before + 1, "the edit is still open after the release (Up changed the frequency, did not move a row)");

    // the other screens still just redraw
    mode = MODE_SCOPE;
    CHECK(!power_ui_poll(true, t, 1000), "scope: pressed");
    t += 500;
    CHECK(!power_ui_poll(true, t, 1000), "scope: held");
    t += 20;
    power_ui_poll(false, t, 1000);
    CHECK(scope_redraws == 1 && meter_redraws == 0, "scope: one redraw");
    mode = MODE_METER;
    CHECK(!power_ui_poll(true, t + 100, 1000), "meter: pressed");
    t += 600;
    CHECK(!power_ui_poll(true, t, 1000), "meter: held");
    t += 20;
    power_ui_poll(false, t, 1000);
    CHECK(meter_redraws == 1, "meter: one redraw");

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
