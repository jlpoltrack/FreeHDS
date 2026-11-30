// Host test of src/meterfmt.c and src/meter_scpi.c (with a fake meter.c below). Frames marked "measured" are
// the ones in Tools-Bench hds25s/docs/protocol.md; the rest are synthetic, built from stock's parser 080194E8.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "meter.h"
#include "meter_scpi.h"
#include "scpi.h"
#include "tcmeter.h"

static int failures, checks;

#define CHECK(cond)                                                     \
    do {                                                                \
        checks++;                                                       \
        if (!(cond)) {                                                  \
            failures++;                                                 \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

#define CHECK_STR(got, want)                                                                  \
    do {                                                                                      \
        checks++;                                                                             \
        if (strcmp((got), (want)) != 0) {                                                     \
            failures++;                                                                       \
            printf("%s:%d: \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want));         \
        }                                                                                     \
    } while (0)

static bool near(double a, double b) { return fabs(a - b) <= 1e-9 * (fabs(b) > 1 ? fabs(b) : 1); }

// Bytes 1-9 of a frame
#define FRAME(b1, b2, b3, b4, b5, b6, b7) {b1, b2, b3, b4, b5, b6, b7, 0xAA, 0x55}
static const uint8_t F_DCV_0001[] = FRAME(0x31, 0x00, 0x01, 0x0C, 0x01, 0x20, 0x00);   // measured: 0.0001 V
static const uint8_t F_DCV_2948[] = FRAME(0x32, 0x0B, 0x84, 0x14, 0x01, 0x20, 0x00);   // measured: 2.948 V
static const uint8_t F_DCV_M2948[] = FRAME(0x32, 0x0B, 0x84, 0x15, 0x01, 0x30, 0x00);  // measured: -2.948 V
static const uint8_t F_ACV_0064[] = FRAME(0x31, 0x00, 0x40, 0x0C, 0x02, 0x20, 0x00);   // measured: 0.0064 V AC
static const uint8_t F_OHM_OL[] = FRAME(0xB6, 0xFF, 0xFF, 0x28, 0x00, 0x20, 0x14);     // measured: OL, 100 MΩ
static const uint8_t F_CONT_OL[] = FRAME(0xB0, 0xFF, 0xFF, 0x20, 0x00, 0x20, 0x18);    // measured: continuity
static const uint8_t F_DIODE_OL[] = FRAME(0xB0, 0xFF, 0xFF, 0x0C, 0x00, 0x20, 0x02);   // measured: diode
static const uint8_t F_CAP_OL[] = FRAME(0xE0, 0xFF, 0xFF, 0x08, 0x00, 0xA0, 0x80);     // measured: 20 nF
static const uint8_t F_DCA_0[] = FRAME(0x51, 0x00, 0x00, 0x90, 0x01, 0x20, 0x00);      // measured: 10 A, zero
static const uint8_t F_DCV_1000[] = FRAME(0x34, 0x03, 0xE8, 0x20, 0x01, 0x00, 0x00);   // 1000 V range: 10.00
static const uint8_t F_ACV_750[] = FRAME(0x34, 0x00, 0x78, 0x20, 0x02, 0x00, 0x00);    // 750 V range: 1.20
static const uint8_t F_DCV_200[] = FRAME(0x33, 0x04, 0xD2, 0x10, 0x01, 0x00, 0x00);    // 200 V range: 1.234
static const uint8_t F_DCMV_012[] = FRAME(0x10, 0x00, 0x0C, 0x22, 0x01, 0x00, 0x00);   // 000.12 mV
static const uint8_t F_ACMV_760[] = FRAME(0x10, 0x02, 0xF8, 0x22, 0x02, 0x00, 0x00);   // 7.60 mV AC
static const uint8_t F_DCMA_069[] = FRAME(0x70, 0x00, 0x45, 0x20, 0x01, 0x00, 0x00);   // 000.69 mA
static const uint8_t F_KOHM[] = FRAME(0xB1, 0x26, 0x8B, 0x08, 0x00, 0x20, 0x11);       // 0.9867 kΩ
static const uint8_t F_OHM_SHORT[] = FRAME(0xB0, 0x00, 0x08, 0x20, 0x00, 0x20, 0x10);  // 0.08 Ω, leads shorted
static const uint8_t F_MOHM_20[] = FRAME(0xB5, 0x2E, 0x6C, 0x10, 0x00, 0x00, 0x14);    // 11.884 MΩ, manual
static const uint8_t F_DIODE[] = FRAME(0xB0, 0x2A, 0x1B, 0x08, 0x00, 0x20, 0x02);      // 1.0779 V
static const uint8_t F_MF[] = FRAME(0xE6, 0x10, 0xC9, 0x08, 0x00, 0x20, 0x80);         // 0.4297 mF
static const uint8_t F_MF_R7[] = FRAME(0xE7, 0x10, 0xC9, 0x08, 0x00, 0x20, 0x80);      // range 7: stock says 2mF
static const uint8_t F_UF[] = FRAME(0xE3, 0x04, 0xD2, 0x10, 0x00, 0x60, 0x80);         // 1.234 uF
static const uint8_t F_CAP_NOUNIT[] = FRAME(0xE0, 0x00, 0x10, 0x08, 0x00, 0xA0, 0x00);  // no byte 7 bit 7
static const uint8_t F_FN9[] = FRAME(0x90, 0x00, 0x10, 0x20, 0x01, 0x00, 0x00);        // µA: no function here
// AC V as frequency (command 05): the three frames dbscrN measured on an HDS2102S (hds2102s-custom-firmware.md)
static const uint8_t F_HZ_50[] = FRAME(0x30, 0x13, 0x85, 0x20, 0x04, 0x30, 0x00);    // 49.97 Hz
static const uint8_t F_HZ_2K[] = FRAME(0x30, 0x4E, 0x1D, 0x08, 0x04, 0x20, 0x01);    // 1.9997 kHz
static const uint8_t F_HZ_1M5[] = FRAME(0x30, 0x3A, 0x96, 0x08, 0x04, 0x30, 0x04);   // 1.4998 MHz
static const uint8_t F_HZ_OL[] = FRAME(0x30, 0xFF, 0xFF, 0x20, 0x04, 0x20, 0x00);    // synthetic: OL
static const uint8_t F_CHIPFLAG[] = FRAME(0x31, 0x00, 0x05, 0x0C, 0x01, 0x20, 0x40);   // byte 7 bit 6

static struct meter_decoded dec(const uint8_t *raw) {
    struct meter_decoded d;
    meterfmt_decode(raw, &d);
    return d;
}

static void test_decode(void) {
    struct meter_decoded d = dec(F_DCV_0001);
    CHECK(d.func == METER_DCV && d.valid && !d.ol && d.autorange && !d.ac);
    CHECK_STR(d.text, "0.0001");
    CHECK_STR(d.unit, "V");
    CHECK_STR(d.range_label, "2V");
    CHECK(near(d.value, 1e-4));

    d = dec(F_DCV_2948);
    CHECK_STR(d.text, "2.948");
    CHECK_STR(d.range_label, "20V");
    CHECK(near(d.value, 2.948));
    d = dec(F_DCV_M2948);
    CHECK_STR(d.text, "-2.948");
    CHECK(near(d.value, -2.948));
    CHECK(d.autorange);  // byte 6 0x30: heartbeat and auto
    CHECK(!dec(F_DCV_1000).autorange);

    d = dec(F_ACV_0064);
    CHECK(d.func == METER_ACV && d.ac);
    CHECK_STR(d.text, "0.0064");
    CHECK_STR(d.range_label, "2V");

    d = dec(F_DCV_200);
    CHECK_STR(d.range_label, "200V");
    CHECK_STR(d.text, "1.234");
    d = dec(F_DCV_1000);
    CHECK_STR(d.range_label, "1000V");
    CHECK_STR(d.text, "10.00");
    d = dec(F_ACV_750);
    CHECK_STR(d.range_label, "750V");
    CHECK_STR(d.text, "1.20");

    d = dec(F_DCMV_012);
    CHECK(d.func == METER_DCMV);
    CHECK_STR(d.unit, "mV");
    CHECK_STR(d.text, "0.12");
    CHECK_STR(d.range_label, "200mV");
    CHECK(near(d.value, 1.2e-4));
    d = dec(F_ACMV_760);
    CHECK(d.func == METER_ACMV);
    CHECK_STR(d.text, "7.60");
    CHECK(near(d.value, 7.6e-3));

    d = dec(F_DCA_0);
    CHECK(d.func == METER_DCA && !d.ol);
    CHECK_STR(d.unit, "A");
    CHECK_STR(d.range_label, "10A");
    CHECK_STR(d.text, "0.000");
    CHECK(d.value == 0);
    d = dec(F_DCMA_069);
    CHECK(d.func == METER_DCMA);
    CHECK_STR(d.unit, "mA");
    CHECK_STR(d.range_label, "200mA");
    CHECK(near(d.value, 6.9e-4));

    d = dec(F_OHM_OL);
    CHECK(d.func == METER_OHM && d.ol && d.valid);
    CHECK_STR(d.text, "OL");
    CHECK_STR(d.unit, "MOHM");
    CHECK_STR(d.range_label, "100M\xCE\xA9");
    d = dec(F_KOHM);
    CHECK_STR(d.unit, "kOHM");
    CHECK_STR(d.range_label, "2k\xCE\xA9");
    CHECK(near(d.value, 986.7));
    d = dec(F_OHM_SHORT);
    CHECK_STR(d.unit, "OHM");
    CHECK_STR(d.range_label, "200\xCE\xA9");
    CHECK(near(d.value, 0.08));
    d = dec(F_MOHM_20);
    CHECK_STR(d.range_label, "20M\xCE\xA9");
    CHECK(near(d.value, 11.884e6) && !d.autorange);

    d = dec(F_CONT_OL);
    CHECK(d.func == METER_CONT && d.ol);
    CHECK_STR(d.unit, "OHM");
    CHECK_STR(d.range_label, " ");
    d = dec(F_DIODE_OL);
    CHECK(d.func == METER_DIODE && d.ol);
    CHECK_STR(d.unit, "V");
    CHECK_STR(d.range_label, " ");
    d = dec(F_DIODE);
    CHECK(near(d.value, 1.0779));

    d = dec(F_CAP_OL);
    CHECK(d.func == METER_CAP && d.ol && d.autorange);
    CHECK_STR(d.unit, "nF");
    CHECK_STR(d.range_label, "20nF");
    d = dec(F_MF);
    CHECK_STR(d.unit, "mF");
    CHECK_STR(d.range_label, "2mF");
    CHECK(near(d.value, 4.297e-4));
    CHECK_STR(dec(F_MF_R7).range_label, "2mF");
    d = dec(F_UF);
    CHECK_STR(d.unit, "uF");
    CHECK_STR(d.range_label, "2uF");
    CHECK(near(d.value, 1.234e-6));
    d = dec(F_CAP_NOUNIT);
    CHECK(!d.valid);
    CHECK_STR(d.unit, "?");

    d = dec(F_FN9);
    CHECK(d.func == METER_FUNC_COUNT && !d.valid);
    CHECK_STR(d.unit, "uA");
    CHECK_STR(d.range_label, "");
    d = dec(F_CHIPFLAG);
    CHECK(d.func == METER_DCV && d.chip_flag && !d.valid);
}

static void test_tables(void) {
    CHECK(meterfmt_range_find(METER_DCV, "20V") == 2);
    CHECK(meterfmt_range_find(METER_DCV, "200mv") == 0);
    CHECK(meterfmt_range_find(METER_DCV, "750V") == -1);
    CHECK(meterfmt_range_find(METER_ACV, "750V") == 4);
    CHECK(meterfmt_range_find(METER_OHM, "2k\xCE\xA9") == 1);
    CHECK(meterfmt_range_find(METER_OHM, "100MOHM") == 6);
    CHECK(meterfmt_range_find(METER_OHM, "2kohm") == 1);
    CHECK(meterfmt_range_find(METER_DCA, "10A") == 2);
    CHECK(meterfmt_range_find(METER_DCA, "200mA") == 0);
    CHECK(meterfmt_range_find(METER_CAP, "20nF") == 1);  // the second of stock's two 20nF entries
    CHECK(meterfmt_range_find(METER_CAP, "2uF") == 3);
    char b[16];
    meterfmt_lcd_label("20M\xCE\xA9", b, sizeof b);
    CHECK_STR(b, "20MOHM");
    CHECK(meterfmt_range_label(METER_OHM, 7) == NULL);
    CHECK_STR(meterfmt_range_label(METER_ACMV, 3), "200mV");
}

static void test_numbers(void) {
    char b[24];
    meterfmt_fixed(b, sizeof b, -2.948, 3);
    CHECK_STR(b, "-2.948");
    meterfmt_fixed(b, sizeof b, 0.00012, 4);
    CHECK_STR(b, "0.0001");
    meterfmt_fixed(b, sizeof b, -0.00001, 4);
    CHECK_STR(b, "0.0000");
    meterfmt_fixed(b, sizeof b, 12.5, 0);
    CHECK_STR(b, "13");
    meterfmt_fixed(b, 4, 123.456, 2);  // cut to fit
    CHECK_STR(b, "123");
    meterfmt_eng(b, sizeof b, 986.7, BASE_OHM);
    CHECK_STR(b, "986.7 OHM");
    meterfmt_eng(b, sizeof b, 1234.5, BASE_OHM);
    CHECK_STR(b, "1.235 kOHM");
    meterfmt_eng(b, sizeof b, -0.02, BASE_V);
    CHECK_STR(b, "-20.00 mV");
    meterfmt_eng(b, sizeof b, 4.297e-4, BASE_F);
    CHECK_STR(b, "429.7 uF");
    meterfmt_eng(b, sizeof b, 0.99999, BASE_V);
    CHECK_STR(b, "1.000 V");
    meterfmt_eng(b, sizeof b, 0, BASE_A);
    CHECK_STR(b, "0.000 A");
    meterfmt_eng(b, sizeof b, nan(""), BASE_A);
    CHECK_STR(b, "----");
    meterfmt_eng(b, sizeof b, 2e7, BASE_OHM);
    CHECK_STR(b, "20.00 MOHM");
}

static void feed(struct meter_session *s, const uint8_t *raw) {
    struct meter_decoded d = dec(raw);
    meterfmt_session_feed(s, &d);
}

static void test_session(void) {
    struct meter_session s;
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    CHECK(!s.have);
    CHECK(!meterfmt_session_rel(&s, true));  // nothing to be relative to
    feed(&s, F_DCV_2948);
    CHECK(s.have && s.func == METER_DCV && s.n == 1);
    CHECK_STR(s.text, "2.948");
    feed(&s, F_DCV_M2948);
    feed(&s, F_DCV_0001);
    CHECK(s.n == 3 && near(s.min, -2.948) && near(s.max, 2.948) && near(meterfmt_session_avg(&s), 1e-4 / 3));
    CHECK(near(meterfmt_session_meas(&s), 1e-4));
    feed(&s, F_CHIPFLAG);  // not shown, as stock (080199CC)
    CHECK(s.n == 3);
    CHECK_STR(s.text, "0.0001");

    meterfmt_session_hold(&s, true);
    feed(&s, F_DCV_2948);
    CHECK_STR(s.text, "0.0001");
    CHECK(s.n == 3 && near(meterfmt_session_meas(&s), 1e-4));
    meterfmt_session_hold(&s, false);
    feed(&s, F_DCV_2948);
    CHECK_STR(s.text, "2.948");

    CHECK(meterfmt_session_rel(&s, true));
    CHECK(s.n == 0 && s.rel);
    CHECK_STR(s.text, "0.000");
    feed(&s, F_DCV_0001);  // 0.0001 - 2.948, shown at the frame's 4 decimals
    CHECK_STR(s.text, "-2.9479");
    CHECK(near(meterfmt_session_meas(&s), 1e-4 - 2.948));
    CHECK(s.n == 1 && near(s.min, 1e-4 - 2.948));
    CHECK(meterfmt_session_rel(&s, false));
    CHECK_STR(s.text, "0.0001");

    feed(&s, F_ACV_0064);  // another function: a new session
    CHECK(s.func == METER_ACV && s.n == 1 && !s.rel && !s.hold);

    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    feed(&s, F_OHM_OL);
    CHECK(s.ol && s.n == 0);
    CHECK_STR(s.text, "OL");
    CHECK(meterfmt_session_meas(&s) == 0);  // stock's OL in ohms
    CHECK(!meterfmt_session_rel(&s, true));
    feed(&s, F_KOHM);
    CHECK(s.n == 1 && near(meterfmt_session_meas(&s), 986.7));
    meterfmt_session_clear_stats(&s);
    CHECK(s.n == 0 && isnan(meterfmt_session_avg(&s)));

    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    feed(&s, F_DIODE_OL);
    CHECK(meterfmt_session_meas(&s) == 0);
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    uint8_t vol[METER_FRAME_LEN];
    memcpy(vol, F_DCV_2948, sizeof vol);
    vol[1] = vol[2] = 0xFF;
    feed(&s, vol);
    CHECK(s.ol && meterfmt_session_meas(&s) == 9.9e37);  // OL in volts: not 0, which is a reading there
}

static void test_freq(void) {
    struct meter_decoded d = dec(F_HZ_50);
    CHECK(d.func == METER_FREQ && d.freq && d.valid && d.ac && !d.ol && d.autorange);
    CHECK_STR(d.text, "49.97");
    CHECK_STR(d.unit, "Hz");
    CHECK_STR(d.range_label, "");
    CHECK(near(d.value, 49.97));
    d = dec(F_HZ_2K);
    CHECK(d.func == METER_FREQ && d.valid);
    CHECK_STR(d.text, "1.9997");
    CHECK_STR(d.unit, "kHz");
    CHECK(near(d.value, 1999.7));
    d = dec(F_HZ_1M5);
    CHECK_STR(d.text, "1.4998");
    CHECK_STR(d.unit, "MHz");
    CHECK(near(d.value, 1499800));
    d = dec(F_HZ_OL);
    CHECK(d.func == METER_FREQ && d.ol && d.valid);
    CHECK_STR(d.text, "OL");

    // Only volts frames carry it: the same bit elsewhere is not a frequency, and AC V frames are unchanged
    CHECK(meterfmt_frame_is_freq(F_HZ_50) && !meterfmt_frame_is_freq(F_ACV_0064) && !meterfmt_frame_is_freq(F_DCV_2948));
    CHECK(meterfmt_frame_sub(F_HZ_50) == 1 && meterfmt_frame_func(F_HZ_50) == METER_FREQ);
    uint8_t other[METER_FRAME_LEN];
    memcpy(other, F_HZ_50, sizeof other);
    other[0] = 0x10;  // millivolts function with the bit set
    CHECK(!meterfmt_frame_is_freq(other) && !dec(other).freq && dec(other).unit[0] != 'H');
    memcpy(other, F_OHM_OL, sizeof other);
    other[4] |= 0x04;
    CHECK(!dec(other).freq && dec(other).func == METER_OHM);

    CHECK_STR(meterfmt_func_name(METER_FREQ), "AC Hz");
    CHECK(meterfmt_func_base(METER_FREQ) == BASE_HZ && meterfmt_func_fn(METER_FREQ) == 0x3);
    CHECK(meterfmt_is_ac(METER_FREQ) && !meterfmt_is_volts(METER_FREQ) && !meterfmt_is_current(METER_FREQ));
    CHECK(meterfmt_range_label(METER_FREQ, 0) == NULL);
    CHECK(meterfmt_range_find(METER_FREQ, "2V") == -1);
    char b[24];
    meterfmt_eng(b, sizeof b, 1499800, BASE_HZ);
    CHECK_STR(b, "1.500 MHz");
    meterfmt_eng(b, sizeof b, 49.97, BASE_HZ);
    CHECK_STR(b, "49.97 Hz");

    // A session follows the function: V and Hz readings never share statistics
    struct meter_session s;
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    feed(&s, F_ACV_0064);
    feed(&s, F_HZ_50);
    CHECK(s.func == METER_FREQ && s.n == 1 && near(s.min, 49.97) && near(s.max, 49.97));
    CHECK_STR(s.text, "49.97");
    feed(&s, F_HZ_2K);
    CHECK(s.n == 2 && near(s.max, 1999.7));
    CHECK(near(meterfmt_session_meas(&s), 1999.7));
    feed(&s, F_ACV_0064);
    CHECK(s.func == METER_ACV && s.n == 1);
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    feed(&s, F_HZ_OL);
    CHECK(s.ol && s.n == 0 && meterfmt_session_meas(&s) == 0);
}

// --- fake meter.c ------------------------------------------------------------------------------------------

static enum meter_func target = METER_DCV;
static uint8_t frame[METER_FRAME_LEN];
static bool have_frame;
static struct meter_session session;
static char last_action[32];
static int seek_range = -1;

static void action(const char *s) { snprintf(last_action, sizeof last_action, "%s", s); }

bool meter_select(enum meter_func f, bool allow_current) {
    if (meterfmt_is_current(f) && !allow_current) return false;
    target = f;
    seek_range = -1;
    snprintf(last_action, sizeof last_action, "select %s", meterfmt_func_name(f));
    return true;
}
bool meter_range_step(void) {
    action("step");
    return target != METER_DCMV && target != METER_DIODE && target != METER_TEMP;
}
bool meter_autorange(void) {
    action("auto");
    return true;
}
bool meter_manual(void) {
    action("manual");
    return true;
}
bool meter_seek_range(uint8_t range) {
    seek_range = range;
    action("seek");
    return true;
}
bool meter_latest(struct meter_reading *r) {
    if (!have_frame) return false;
    memcpy(r->raw, frame, sizeof frame);
    r->seq = 1;
    meterfmt_decode(r->raw, &r->d);
    return true;
}
void meter_session(struct meter_session *s) { *s = session; }
void meter_hold(bool on) { meterfmt_session_hold(&session, on); }
bool meter_rel(bool on) { return meterfmt_session_rel(&session, on); }
void meter_clear_stats(void) { meterfmt_session_clear_stats(&session); }
enum meter_func meter_target(void) { return target; }

static uint32_t clock_ms;

static void receive(const uint8_t *raw) {
    memcpy(frame, raw, sizeof frame);
    have_frame = true;
    struct meter_decoded d = dec(raw), t;
    if (target == METER_TEMP) {  // as meter.c's update_session
        if (tcmeter_take_changed()) meterfmt_session_rel(&session, false);
        if (tcmeter_convert(&d, clock_ms += 1200, &t)) meterfmt_session_feed(&session, &t);
        return;
    }
    meterfmt_session_feed(&session, &d);
}

// --- SCPI ----------------------------------------------------------------------------------------------------

static char buf[512];
static scpi_out_t out = {.buf = buf, .cap = sizeof buf};
static char reply[600];

static const char *run(const char *line) {
    static char lb[SCPI_LINE_MAX + 1];  // scpi_execute parses in place
    size_t n = strlen(line);
    reply[0] = 0;
    if (n >= sizeof lb) return reply;
    memcpy(lb, line, n + 1);
    if (scpi_execute(lb, n, &out)) {
        memcpy(reply, out.buf, out.len);
        reply[out.len] = 0;
    }
    return reply;
}

#define EXPECT(line, want) CHECK_STR(run(line), want)
#define EXPECT_ERR(line, code)                    \
    do {                                          \
        run("*CLS");                              \
        run(line);                                \
        CHECK(scpi_error_pop() == (code));        \
    } while (0)

// Thermocouple mode over SCPI: selection, type, junction, view, readings, and the MCU sensor's debug commands
static void test_scpi_temp(void) {
    struct tcmeter_cfg zero;
    memset(&zero, 0, sizeof zero);
    tcmeter_set_cfg(&zero);
    target = METER_DCV;
    EXPECT_ERR(":DMM:CONFigure TEMPerature", 0);
    CHECK(target == METER_TEMP);
    EXPECT(":DMM:CONFigure?", "TEMPerature\n");
    EXPECT(":DMM?", "TEMPerature\n");
    EXPECT(":DMM:CONFigure:VOLTage?", "error\n");
    EXPECT_ERR(":DMM:CONF temp", 0);  // the short form, any case
    EXPECT(":DMM:TEMPerature:TYPE?", "K\n");
    EXPECT_ERR(":DMM:TEMPerature:TYPE j", 0);
    EXPECT(":DMM:TEMP:TYPE?", "J\n");
    EXPECT_ERR(":DMM:TEMPerature:TYPE N", SCPI_ERR_ILLEGAL_VALUE);
    EXPECT_ERR(":DMM:TEMPerature:TYPE", SCPI_ERR_MISSING_PARAM);
    EXPECT_ERR(":DMM:TEMPerature:TYPE K", 0);
    EXPECT(":DMM:TEMPerature:RESolution?", "NORMal\n");
    EXPECT(":DMM:TEMPerature:UNIT?", "C\n");
    EXPECT(":DMM:TEMPerature:CJ:SOURce?", "MCU\n");
    EXPECT(":DMM:TEMPerature:CJ?", "error\n");  // no sensor reading yet

    // the sensor: counts for 25.00 degC, and the offset that matches it to another meter
    tcmeter_set_mcu(1799.76, 1000);
    EXPECT(":DEBug:TEMP?", "25.0,1799.76\n");
    EXPECT(":DEBug:TEMP:OFFSet?", "0.00\n");
    EXPECT_ERR(":DEBug:TEMP:OFFSet -1.5", 0);
    EXPECT(":DEBug:TEMP:OFFSet?", "-1.50\n");
    EXPECT(":DEBug:TEMP?", "23.5,1799.76\n");
    EXPECT_ERR(":DEBug:TEMP:OFFSet 51", SCPI_ERR_ILLEGAL_VALUE);
    EXPECT_ERR(":DEBug:TEMP:OFFSet x", SCPI_ERR_DATA_TYPE);
    EXPECT_ERR(":DEBug:TEMP:OFFSet", SCPI_ERR_MISSING_PARAM);
    EXPECT_ERR(":DEBug:TEMP:OFFSet 0", 0);
    EXPECT(":DMM:TEMPerature:CJ?", "2.5000e+01\n");
    tcmeter_set_mcu(-1, 1100);
    EXPECT_ERR(":DEBug:TEMP?", SCPI_ERR_EXEC);

    // readings: 3.10 mV on type K against a fixed 25.0 degC junction is 100.1 degC
    EXPECT_ERR(":DMM:TEMPerature:CJ:SOURce FIXed", 0);
    EXPECT(":DMM:TEMPerature:CJ:SOURce?", "FIXed\n");
    EXPECT_ERR(":DMM:TEMPerature:CJ:FIXed 25", 0);
    EXPECT(":DMM:TEMPerature:CJ:FIXed?", "2.5000e+01\n");
    EXPECT_ERR(":DMM:TEMPerature:CJ:FIXed 120", SCPI_ERR_ILLEGAL_VALUE);
    EXPECT(":DMM:TEMPerature:CJ?", "2.5000e+01\n");
    static const uint8_t F_TC_310[] = FRAME(0x10, 0x01, 0x36, 0x22, 0x01, 0x20, 0x00);  // 3.10 mV on the 200 mV range
    static const uint8_t F_TC_OL[] = FRAME(0x10, 0xFF, 0xFF, 0x22, 0x01, 0x20, 0x00);
    receive(F_TC_310);
    receive(F_TC_310);
    EXPECT(":DMM:MEAS?", "1.0010e+02\n");
    EXPECT(":DMM:STATistics?", "1.0010e+02,1.0010e+02,1.0010e+02,2\n");
    EXPECT_ERR(":DMM:TEMPerature:CJ:FIXed 30", 0);  // a new junction ends the statistics
    receive(F_TC_310);
    EXPECT(":DMM:STATistics?", "1.0501e+02,1.0501e+02,1.0501e+02,1\n");  // 3.10 mV + E(30 degC) = 4.30 mV
    EXPECT_ERR(":DMM:TEMPerature:RESolution HIGH", 0);
    EXPECT(":DMM:TEMPerature:RESolution?", "HIGH\n");
    EXPECT_ERR(":DMM:TEMPerature:RESolution NORM", 0);
    EXPECT_ERR(":DMM:TEMPerature:RESolution fast", SCPI_ERR_ILLEGAL_VALUE);

    // degF: readings, statistics, the junction and its query follow the unit; the debug sensor stays in degC
    EXPECT_ERR(":DMM:TEMPerature:UNIT F", 0);
    EXPECT(":DMM:TEMPerature:UNIT?", "F\n");
    EXPECT_ERR(":DMM:TEMPerature:UNIT K", SCPI_ERR_ILLEGAL_VALUE);
    EXPECT_ERR(":DMM:TEMPerature:UNIT", SCPI_ERR_MISSING_PARAM);
    EXPECT(":DMM:TEMPerature:CJ:FIXed?", "8.6000e+01\n");  // 30 degC
    EXPECT(":DMM:TEMPerature:CJ?", "8.6000e+01\n");
    EXPECT_ERR(":DMM:TEMPerature:CJ:FIXed 77", 0);
    EXPECT(":DMM:TEMPerature:CJ?", "7.7000e+01\n");
    EXPECT_ERR(":DMM:TEMPerature:CJ:FIXed 213", SCPI_ERR_ILLEGAL_VALUE);  // 100.6 degC
    receive(F_TC_310);
    receive(F_TC_310);
    EXPECT(":DMM:MEAS?", "2.1217e+02\n");  // 100.097 degC
    EXPECT(":DMM:STATistics?", "2.1217e+02,2.1217e+02,2.1217e+02,2\n");
    tcmeter_set_mcu(1799.76, 5000);
    EXPECT(":DEBug:TEMP?", "25.0,1799.76\n");
    EXPECT_ERR(":DMM:TEMPerature:UNIT C", 0);
    receive(F_TC_OL);
    EXPECT(":DMM:MEAS?", "9.9000e+37\n");  // over range: overload as in volts
    EXPECT(":DMM:RANGE?", "200mV\n");
    EXPECT_ERR(":DMM:RANGE ON", SCPI_ERR_ILLEGAL_VALUE);  // held on the 200 mV range
    target = METER_DCV;
}

static void test_scpi(void) {
    scpi_init("0", "t");
    meter_scpi_register();
    meterfmt_session_reset(&session, METER_FUNC_COUNT);

    EXPECT(":DMM:MEAS?", "error\n");  // no frame yet
    EXPECT(":DMM:RANGE?", "error\n");
    receive(F_DCV_2948);
    EXPECT(":DMM:MEAS?", "2.9480e+00\n");
    EXPECT(":dmm:meas?", "2.9480e+00\n");
    EXPECT(":DMM:RANGE?", "20V\n");
    EXPECT(":DMM:AUTO?", "20V\n");
    EXPECT(":DMM:CONFigure?", "error\n");  // stock: error in volts; hds.py then asks VOLTage?
    EXPECT(":DMM?", "error\n");
    EXPECT(":DMM:CONFigure:VOLTage?", "DC\n");
    EXPECT(":DMM:CONFigure:CURRent?", "error\n");

    // SCPI may enter current (an explicit request, owner 2026-11-29): 10 A first, mA by range
    EXPECT_ERR(":DMM:CONFigure:CURRent DC", 0);
    CHECK(target == METER_DCA);
    target = METER_DCV;
    EXPECT_ERR(":DMM:RANGE 200mA", 0);
    CHECK(target == METER_DCMA);
    target = METER_DCV;
    EXPECT_ERR(":DMM:RANGE mA", 0);
    CHECK(target == METER_DCMA);
    target = METER_DCV;

    EXPECT_ERR(":DMM:CONFigure:VOLTage AC", 0);
    CHECK(target == METER_ACV);
    EXPECT(":DMM:CONFigure:VOLTage?", "AC\n");
    EXPECT_ERR(":DMM:RANGE mV", 0);
    CHECK(target == METER_ACMV);
    EXPECT_ERR(":DMM:CONFigure:VOLTage DC", 0);
    CHECK(target == METER_DCMV);  // stays in mV
    EXPECT_ERR(":DMM:RANGE V", 0);
    CHECK(target == METER_DCV);
    EXPECT_ERR(":DMM:RANGE 20V", 0);
    CHECK(target == METER_DCV && seek_range == 2);
    EXPECT_ERR(":DMM:RANGE 200mV", 0);
    CHECK(target == METER_DCMV);
    EXPECT_ERR(":DMM:RANGE 1000V", 0);
    CHECK(target == METER_DCV && seek_range == 4);
    EXPECT_ERR(":DMM:RANGE 750V", SCPI_ERR_ILLEGAL_VALUE);  // DC volts go to 1000 V
    EXPECT_ERR(":DMM:RANGE ON", 0);
    CHECK_STR(last_action, "step");
    EXPECT_ERR(":DMM:RANGE", SCPI_ERR_MISSING_PARAM);
    EXPECT_ERR(":DMM:AUTO ON", 0);
    CHECK_STR(last_action, "auto");
    EXPECT_ERR(":DMM:AUTO OFF", 0);
    CHECK_STR(last_action, "manual");
    EXPECT_ERR(":DMM:AUTO maybe", SCPI_ERR_DATA_TYPE);

    EXPECT_ERR(":DMM:CONFigure RESistance", 0);
    CHECK(target == METER_OHM);
    receive(F_OHM_OL);
    EXPECT(":DMM:CONFigure?", "RESistance\n");
    EXPECT(":DMM?", "RESistance\n");
    EXPECT(":DMM:CONFigure:VOLTage?", "error\n");
    EXPECT(":DMM:MEAS?", "0.0000e+00\n");  // OL as stock
    EXPECT(":DMM:RANGE?", "100M\xCE\xA9\n");
    EXPECT_ERR(":DMM:RANGE 2k\xCE\xA9", 0);
    CHECK(target == METER_OHM && seek_range == 1);
    EXPECT_ERR(":DMM:RANGE 20MOHM", 0);
    CHECK(seek_range == 5);
    receive(F_KOHM);
    EXPECT(":DMM:MEAS?", "9.8670e+02\n");
    EXPECT_ERR(":DMM:RANGE 2V", 0);  // a volts label switches to volts, as stock
    CHECK(target == METER_DCV && seek_range == 1);

    EXPECT_ERR(":DMM:CONF DIODe", 0);
    CHECK(target == METER_DIODE);
    receive(F_DIODE);
    EXPECT(":DMM:CONFigure?", "DIODe\n");
    EXPECT(":DMM:RANGE?", " \n");
    EXPECT(":DMM:MEAS?", "1.0779e+00\n");
    EXPECT_ERR(":DMM:CONFigure CONTinuity", 0);
    CHECK(target == METER_CONT);
    EXPECT_ERR(":DMM:CONFigure CAPacitance", 0);
    CHECK(target == METER_CAP);
    receive(F_MF);
    EXPECT(":DMM:CONFigure?", "CAPacitance\n");
    EXPECT(":DMM:MEAS?", "4.2970e-04\n");
    EXPECT(":DMM:RANGE?", "2mF\n");
    EXPECT_ERR(":DMM:CONFigure FREQuency", SCPI_ERR_ILLEGAL_VALUE);

    // Hold and relative, MCU-side
    EXPECT(":DMM:HOLD?", "OFF\n");
    EXPECT_ERR(":DMM:HOLD ON", 0);
    EXPECT(":DMM:HOLD?", "ON\n");
    receive(F_UF);
    EXPECT(":DMM:MEAS?", "4.2970e-04\n");
    EXPECT_ERR(":DMM:HOLD OFF", 0);
    receive(F_UF);
    EXPECT(":DMM:MEAS?", "1.2340e-06\n");
    EXPECT(":DMM:REL?", "OFF\n");
    EXPECT_ERR(":DMM:REL ON", 0);
    EXPECT(":DMM:REL?", "ON\n");
    EXPECT(":DMM:MEAS?", "0.0000e+00\n");
    receive(F_MF);
    EXPECT(":DMM:MEAS?", "4.2847e-04\n");
    EXPECT_ERR(":DMM:REL OFF", 0);
    receive(F_CAP_OL);
    EXPECT_ERR(":DMM:REL ON", SCPI_ERR_EXEC);  // nothing to be relative to

    // Statistics (ours)
    meterfmt_session_reset(&session, METER_FUNC_COUNT);
    receive(F_DCV_2948);
    receive(F_DCV_M2948);
    EXPECT(":DMM:STATistics?", "-2.9480e+00,2.9480e+00,0.0000e+00,2\n");
    EXPECT_ERR(":DMM:STATistics:CLEar", 0);
    EXPECT(":DMM:STAT?", "9.91e+37,9.91e+37,9.91e+37,0\n");

    // Current, once entered by the key
    target = METER_DCA;
    receive(F_DCA_0);
    EXPECT(":DMM:CONFigure:CURRent?", "DC\n");
    EXPECT(":DMM:MEAS?", "0.0000e+00\n");
    EXPECT(":DMM:RANGE?", "10A\n");
    EXPECT_ERR(":DMM:CONFigure:CURRent AC", 0);
    CHECK(target == METER_ACA);
    EXPECT_ERR(":DMM:RANGE 200mA", 0);
    CHECK(target == METER_ACMA);
    EXPECT_ERR(":DMM:RANGE A", 0);
    CHECK(target == METER_ACA);
    EXPECT_ERR(":DMM:RANGE 20V", 0);  // leaving current over SCPI is fine
    CHECK(target == METER_DCV);
    target = METER_DCMA;
    receive(F_DCMA_069);
    EXPECT(":DMM:MEAS?", "6.9000e-04\n");

    target = METER_DCMV;
    receive(F_DCMV_012);
    EXPECT(":DMM:MEAS?", "1.2000e-04\n");  // mV ranges reply in volts, as stock
    EXPECT(":DMM:RANGE?", "200mV\n");
    EXPECT(":MODe?", "error\n");  // main.c's hooks, not set here
    test_scpi_temp();
}

// The trend ring keeps the newest METER_TREND_N points, oldest first from .first
static void test_temp_func(void) {
    CHECK_STR(meterfmt_func_name(METER_TEMP), "TEMP");
    CHECK(meterfmt_func_base(METER_TEMP) == BASE_C && meterfmt_func_fn(METER_TEMP) == 0x1 && meterfmt_func_sub(METER_TEMP) == 0);
    CHECK(!meterfmt_is_current(METER_TEMP) && !meterfmt_is_volts(METER_TEMP) && !meterfmt_is_ac(METER_TEMP));
    CHECK(METER_TEMP < METER_FUNC_COUNT);
    // U15's DC mV frames are DC mV: the thermocouple function is only ever the target, never what a frame decodes to
    CHECK(meterfmt_frame_func(F_DCMV_012) == METER_DCMV && dec(F_DCMV_012).func == METER_DCMV);
    CHECK_STR(meterfmt_range_label(METER_TEMP, 0), "200mV");
    char b[24];
    meterfmt_eng(b, sizeof b, 21.5, BASE_C);
    CHECK_STR(b, "21.50 C");
}

static void test_trend(void) {
    static struct meter_trend t;
    meterfmt_trend_reset(&t);
    uint32_t seq = t.seq;
    for (int i = 0; i < 5; i++) meterfmt_trend_push(&t, (float)i);
    CHECK(t.n == 5 && t.first == 0 && t.v[4] == 4.0f && t.seq == seq + 5);
    for (int i = 5; i < METER_TREND_N + 7; i++) meterfmt_trend_push(&t, (float)i);
    CHECK(t.n == METER_TREND_N && t.first == 7);
    CHECK(t.v[t.first] == 7.0f && t.v[(t.first + METER_TREND_N - 1) % METER_TREND_N] == METER_TREND_N + 6);
    meterfmt_trend_reset(&t);
    CHECK(t.n == 0 && t.first == 0);
}

int main(void) {
    test_decode();
    test_tables();
    test_freq();
    test_temp_func();
    test_numbers();
    test_session();
    test_trend();
    test_scpi();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
