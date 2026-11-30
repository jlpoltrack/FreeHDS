// Host test of the thermocouple mode: the MCU sensor's formula (battery.c), U15's DC mV frames to degC (tcmeter.c),
// cold-junction compensation, the open and wrong-range cases, the high-resolution filter and its relative zero.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "battery.h"
#include "meterfmt.h"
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

#define CHECK_STR(got, want)                                                          \
    do {                                                                              \
        checks++;                                                                     \
        if (strcmp((got), (want)) != 0) {                                             \
            failures++;                                                               \
            printf("%s:%d: \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want)); \
        }                                                                             \
    } while (0)

#define C25 1799.76  // ADC counts of the sensor at 25.000 degC

static bool within(double a, double b, double tol) { return fabs(a - b) <= tol; }

// A DC mV frame (function 1, 200 mV range): byte 4 0x22 = mV unit and /100, bit 0 negative
static void frame(uint8_t *raw, int counts) {
    int n = counts < 0 ? -counts : counts;
    uint8_t f[METER_FRAME_LEN] = {0x10, (uint8_t)(n >> 8), (uint8_t)n, (uint8_t)(counts < 0 ? 0x23 : 0x22), 0x01, 0x20,
                                  0x00, 0xAA, 0x55};
    memcpy(raw, f, sizeof f);
}

static struct meter_decoded dec(const uint8_t *raw) {
    struct meter_decoded d;
    meterfmt_decode(raw, &d);
    return d;
}

// Feeds a frame of COUNTS (0.01 mV) at NOW_MS and returns the converted reading; *OK is false when none is due
static struct meter_decoded feed(int counts, uint32_t now, bool *ok) {
    uint8_t raw[METER_FRAME_LEN];
    struct meter_decoded d, out;
    frame(raw, counts);
    d = dec(raw);
    *ok = tcmeter_convert(&d, now, &out);
    return out;
}

static uint32_t clk;  // the tests' own clock for the normal view: a frame every 1.2 s, each one due and unchanged ones settled

static struct meter_decoded feedn(int counts, bool *ok) { return feed(counts, clk += 1200, ok); }

// The sensor at COUNTS for long enough (140 s: 14 time constants) for the smoothing to settle
static void mcu(double counts) {
    for (int i = 0; i < 1400; i++) tcmeter_set_mcu(counts, clk += 100);
}

static void reset(void) {
    struct tcmeter_cfg zero;
    memset(&zero, 0, sizeof zero);
    tcmeter_set_cfg(&zero);
    tcmeter_set_mcu(-1, clk += 100);
    tcmeter_restart();
    tcmeter_take_changed();
}

static void test_mcu(void) {
    // 1.45 V at 25 degC and 4.1 mV a degree against 3.3 V: 1799.76 counts is 25.000, a count is 0.1965 degC
    CHECK(within(battery_temp_counts_to_c(C25), 25.0, 0.001));
    CHECK(within(battery_temp_counts_to_c(1800), 24.952, 0.001));
    CHECK(within(battery_temp_counts_to_c(1700), 44.603, 0.001));
    CHECK(within(battery_temp_counts_to_c(1900), 5.302, 0.001));
    CHECK(within(battery_temp_counts_to_c(1801) - battery_temp_counts_to_c(1800), -0.1965, 0.0005));
    CHECK(battery_temp_plausible(1800) && battery_temp_plausible(1350) && battery_temp_plausible(2150));
    CHECK(!battery_temp_plausible(1349) && !battery_temp_plausible(2151) && !battery_temp_plausible(-1) && !battery_temp_plausible(0));
    // the plausible window is about -44..113 degC
    CHECK(battery_temp_counts_to_c(BATTERY_TEMP_MIN_COUNTS) > 110 && battery_temp_counts_to_c(BATTERY_TEMP_MIN_COUNTS) < 120);
    CHECK(battery_temp_counts_to_c(BATTERY_TEMP_MAX_COUNTS) < -40 && battery_temp_counts_to_c(BATTERY_TEMP_MAX_COUNTS) > -50);
}

static void test_config(void) {
    reset();
    const struct tcmeter_cfg *c = tcmeter_cfg();
    CHECK(c->type == TC_K && c->cj_source == TC_CJ_MCU && !c->hires && c->mcu_offset_c100 == 0);  // zero = defaults
    CHECK(tcmeter_cj_fixed() == 25.0 && tcmeter_mcu_offset() == 0);
    CHECK(tcmeter_cfg_valid(c));

    struct tcmeter_cfg bad = *c;
    bad.type = TC_TYPES;
    CHECK(!tcmeter_cfg_valid(&bad));
    bad = *c;
    bad.cj_source = 2;
    CHECK(!tcmeter_cfg_valid(&bad));
    bad = *c;
    bad.hires = 2;
    CHECK(!tcmeter_cfg_valid(&bad));
    bad = *c;
    bad.unit = 2;
    CHECK(!tcmeter_cfg_valid(&bad));
    bad = *c;
    bad.mcu_offset_c100 = 5001;
    CHECK(!tcmeter_cfg_valid(&bad));
    bad = *c;
    bad.cj_fixed_d10 = 751;
    CHECK(!tcmeter_cfg_valid(&bad));
    bad.cj_fixed_d10 = 750;
    CHECK(tcmeter_cfg_valid(&bad));
    bad.cj_fixed_d10 = -750;
    CHECK(tcmeter_cfg_valid(&bad));

    CHECK(tcmeter_set_type(TC_E) && c->type == TC_E && !tcmeter_set_type(4) && !tcmeter_set_type(-1) && c->type == TC_E);
    CHECK(tcmeter_set_cj_fixed(30.04) && within(tcmeter_cj_fixed(), 30.0, 1e-9) && c->cj_fixed_d10 == 50);
    CHECK(tcmeter_set_cj_fixed(-50) && tcmeter_set_cj_fixed(100) && !tcmeter_set_cj_fixed(100.1) && !tcmeter_set_cj_fixed(-50.1));
    CHECK(!tcmeter_set_cj_fixed(nan("")));
    CHECK(tcmeter_set_mcu_offset(-1.234) && c->mcu_offset_c100 == -123 && !tcmeter_set_mcu_offset(50.01));
    CHECK(tcmeter_set_cj_source(TC_CJ_FIXED) && !tcmeter_set_cj_source(2));
    CHECK(tcmeter_set_hires(true) && c->hires == 1);

    // a record: copy it out, reset, put it back
    struct tcmeter_cfg saved = *c;
    reset();
    CHECK(c->type == TC_K && c->hires == 0);
    tcmeter_set_cfg(&saved);
    CHECK(c->type == TC_E && c->cj_source == TC_CJ_FIXED && c->hires == 1 && c->mcu_offset_c100 == -123 && c->cj_fixed_d10 == 750);
    CHECK(tcmeter_take_changed() && !tcmeter_take_changed());  // once
    tcmeter_set_cfg(&saved);                                    // the same record: nothing changed
    CHECK(!tcmeter_take_changed());
    reset();
}

static void test_convert(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);  // 25.0 degC: E(25) = 1.000 mV for type K
    // 3.10 mV + 1.0003 mV = 4.1003 mV: NIST 100 degC is 4.096 mV (40.6 uV a degree there)
    struct meter_decoded r = feedn(310, &ok);
    CHECK(ok && r.func == METER_TEMP && r.valid && !r.ol && r.decimals == 1);
    CHECK(within(r.value, 100.1, 0.05));
    CHECK_STR(r.text, "100.1");
    CHECK_STR(r.unit, "C");
    CHECK(r.scale == 1 && r.range_label[0] == 0);
    CHECK(tcmeter_status() == TC_OK);
    double want;
    CHECK(tc_temp_c(TC_K, 3.10 + tc_emf_mv(TC_K, 25.0), &want) && within(r.value, want, 1e-9));

    // zero volts reads the junction; negative volts read below it (a new reading replaces the mean of the last two)
    feedn(0, &ok);
    r = feedn(0, &ok);
    CHECK_STR(r.text, "25.0");
    feedn(-250, &ok);
    r = feedn(-250, &ok);  // -2.50 mV against a 25 degC junction: -1.50 mV of junction EMF, about -39 degC
    CHECK(r.value < -35 && r.value > -45 && tc_temp_c(TC_K, -2.5 + tc_emf_mv(TC_K, 25.0), &want) && within(r.value, want, 1e-9));
    CHECK(r.text[0] == '-');

    // the other types on the same frame: 5.00 mV above 25 degC
    int counts = 500;
    double prev = 0;
    for (int t = 0; t < TC_TYPES; t++) {
        tcmeter_set_type(t);
        feedn(counts, &ok);
        r = feedn(counts, &ok);
        double e = 5.0 + tc_emf_mv((enum tc_type)t, 25.0), expect;
        CHECK(tc_temp_c((enum tc_type)t, e, &expect) && within(r.value, expect, 1e-9));
        CHECK(r.value != prev);
        prev = r.value;
    }
    // J, T and E read hotter or cooler than K for the same voltage as their sensitivities differ
    tcmeter_set_type(TC_K);
    feedn(counts, &ok);
    double k = feedn(counts, &ok).value;
    tcmeter_set_type(TC_E);
    feedn(counts, &ok);
    CHECK(feedn(counts, &ok).value < k);  // E gives 60+ uV a degree

    // cold junction from the MCU sensor, with the user offset
    reset();
    mcu(C25);  // 25.0 degC
    feedn(0, &ok);
    r = feedn(0, &ok);
    CHECK(ok && within(r.value, 25.0, 0.01));
    tcmeter_set_mcu_offset(3.0);  // the user matched it to another meter: +3
    feedn(0, &ok);
    r = feedn(0, &ok);
    CHECK(within(r.value, 28.0, 0.01));
    double cj;
    CHECK(tcmeter_cj_c(&cj) && within(cj, 28.0, 0.01));
    mcu(1700);  // the sensor warmed to 44.603 + 3
    feedn(0, &ok);
    r = feedn(0, &ok);
    CHECK(within(r.value, 47.603, 0.01));
    // the same hot-junction voltage reads the same: junction changes cancel in the reading's physics
    mcu(C25);
    tcmeter_set_mcu_offset(0);
    feedn(400, &ok);
    double a = feedn(400, &ok).value;
    mcu(1700);
    feedn(400 - 82, &ok);
    double b = feedn(400 - 82, &ok).value;  // junction 19.6 degC warmer: 0.8 mV less shows the same
    CHECK(within(a, b, 0.6));

    // no sensor, no junction, no reading; a dead channel's counts are not believed either
    tcmeter_set_mcu(-1, clk += 100);
    r = feedn(100, &ok);
    CHECK(ok && !r.valid && tcmeter_status() == TC_NO_CJ);
    CHECK_STR(tcmeter_status_text(TC_NO_CJ), "NO CJ");
    tcmeter_set_mcu(900, clk += 100);
    r = feedn(100, &ok);
    CHECK(!r.valid && tcmeter_status() == TC_NO_CJ);
    tcmeter_set_cj_source(TC_CJ_FIXED);
    r = feedn(100, &ok);
    CHECK(r.valid && tcmeter_status() == TC_OK);

    // a junction outside -50..100 degC gives no value, not a wrong one (the offset can push the sensor there)
    reset();
    mcu(C25);
    tcmeter_set_mcu_offset(50.0);
    r = feedn(100, &ok);
    CHECK(r.valid && tcmeter_status() == TC_OK);  // 75 degC: inside
    tcmeter_set_mcu_offset(-50.0);
    mcu(1700);  // 44.6 - 50 = -5.4: still inside
    r = feedn(100, &ok);
    CHECK(r.valid);
    mcu(1400);  // about 105 degC on the sensor, -50 offset: inside; then +50 offset: 155 degC, outside
    tcmeter_set_mcu_offset(50.0);
    r = feedn(100, &ok);
    CHECK(!r.valid && tcmeter_status() == TC_NO_CJ && !tcmeter_cj_c(&cj));
}

// The sensor's smoothing: 10 s time constant, whatever the call rate
static void test_mcu_filter(void) {
    reset();
    double c;
    CHECK(!tcmeter_mcu_c(&c));
    mcu(C25);
    CHECK(tcmeter_mcu_c(&c) && within(c, 25.0, 0.01));
    uint32_t t0 = clk;
    for (int i = 1; i <= 100; i++) tcmeter_set_mcu(1700, t0 + 100U * i);  // 10 s at 44.6 degC, every 100 ms
    CHECK(tcmeter_mcu_c(&c));
    CHECK(within((c - 25.0) / (44.603 - 25.0), 0.632, 0.01));  // one time constant: 63 %
    clk = t0 + 10000;
    // the same step called every millisecond gives the same smoothing
    reset();
    mcu(C25);
    t0 = clk;
    for (uint32_t i = 1; i <= 10000; i++) tcmeter_set_mcu(1700, t0 + i);
    CHECK(tcmeter_mcu_c(&c) && within((c - 25.0) / (44.603 - 25.0), 0.632, 0.01));
    clk = t0 + 10000;
    // a long silence starts again at the new value; counts nobody believes stop it
    tcmeter_set_mcu(1900, clk += 60000);
    CHECK(tcmeter_mcu_c(&c) && within(c, 5.302, 0.001));
    tcmeter_set_mcu(100, clk += 100);
    CHECK(!tcmeter_mcu_c(&c));
    tcmeter_set_mcu(C25, clk += 100);
    CHECK(tcmeter_mcu_c(&c) && within(c, 25.0, 0.01));
    // the offset is not filtered
    tcmeter_set_mcu_offset(-22.1);
    CHECK(tcmeter_mcu_c(&c) && within(c, 2.9, 0.01));
    CHECK(within(tcmeter_mcu_counts(), C25, 1e-9));
}

// Normal view: the mean of the last two conversions, a new value once a second, not 30 times a second
static void test_normal(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);
    double e25 = tc_emf_mv(TC_K, 25.0), want;
    uint32_t t = 0;
    struct meter_decoded r = feed(1000, t, &ok);  // the first frame is shown at once
    CHECK(ok && tc_temp_c(TC_K, 10.0 + e25, &want) && within(r.value, want, 1e-9));
    int given = 1;
    for (int i = 1; i < 30; i++) {  // 30 frames a second repeat the one conversion
        feed(1000, t += 33, &ok);
        given += ok;
    }
    CHECK(given == 1);
    feed(1001, t = 500, &ok);  // U15's second conversion: not shown until the second is up
    CHECK(!ok);
    feed(1001, t = 999, &ok);
    CHECK(!ok);
    r = feed(1001, t = 1000, &ok);
    CHECK(ok && tc_temp_c(TC_K, 10.005 + e25, &want) && within(r.value, want, 1e-9));
    feed(1003, t = 1500, &ok);
    CHECK(!ok);
    r = feed(1003, t = 2000, &ok);
    CHECK(ok && tc_temp_c(TC_K, 10.02 + e25, &want) && within(r.value, want, 1e-9));  // mean of 1001 and 1003
    // the reading stays at 10.03 mV: from 1.1 s on both conversions are 1003, not one of them and the old 1001
    r = feed(1003, t = 3000, &ok);
    CHECK(ok && tc_temp_c(TC_K, 10.03 + e25, &want) && within(r.value, want, 1e-9));
    // a frame that differs only in sign is a new conversion
    feed(-203, t = 4000, &ok);
    r = feed(-203, t = 5200, &ok);
    CHECK(ok && tc_temp_c(TC_K, -2.03 + e25, &want) && within(r.value, want, 1e-9) && r.value < 0);

    // over range is shown at once, mid-second, and the next reading starts afresh
    r = feed(0xFFFF, t = 5300, &ok);
    CHECK(ok && r.ol && tcmeter_status() == TC_OL);
    r = feed(1000, t = 5400, &ok);
    CHECK(ok && !r.ol && tc_temp_c(TC_K, 10.0 + e25, &want) && within(r.value, want, 1e-9));
    // statistics get a point a second: 30 frames a second would fill n with repeats
    struct meter_session s;
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    tcmeter_restart();
    for (t = 10000; t < 20000; t += 33) {
        struct meter_decoded x = feed(1000 + (int)((t - 10000) / 2000), t, &ok);
        if (ok) meterfmt_session_feed(&s, &x);
    }
    CHECK(s.n >= 9 && s.n <= 11);
}

static void test_open_and_range(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);
    struct meter_decoded r = feedn(0xFFFF, &ok);  // OL: over range (not an open thermocouple, which reads about 0.1 mV)
    CHECK(ok && r.ol && r.valid && tcmeter_status() == TC_OL);
    CHECK_STR(r.text, "OL");
    CHECK_STR(tcmeter_status_text(TC_OL), "OVER RANGE");
    r = feedn(310, &ok);
    CHECK(!r.ol && tcmeter_status() == TC_OK && tcmeter_status_text(TC_OK)[0] == 0);

    // through a session: OL is left out of the statistics and :DMM:MEAS? reads 9.9e37
    struct meter_session s;
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    meterfmt_session_feed(&s, &r);
    CHECK(s.func == METER_TEMP && s.n == 1);
    uint8_t raw[METER_FRAME_LEN];
    frame(raw, 0);
    raw[1] = raw[2] = 0xFF;
    struct meter_decoded d = dec(raw), t;
    CHECK(tcmeter_convert(&d, clk += 1000, &t));
    meterfmt_session_feed(&s, &t);
    CHECK(s.ol && s.n == 1 && meterfmt_session_meas(&s) == 9.9e37);
    CHECK_STR(s.text, "OL");

    // beyond the type's range (a type T above 400 degC: 20.9 mV)
    tcmeter_set_type(TC_T);
    feedn(2200, &ok);
    r = feedn(2200, &ok);
    CHECK(r.ol && tcmeter_status() == TC_CURVE);
    CHECK_STR(tcmeter_status_text(TC_CURVE), "LIMIT");

    // a frame that isn't on the 200 mV range: three decimals (the 2 V scale) or the volts unit
    tcmeter_set_type(TC_K);
    uint8_t v[METER_FRAME_LEN] = {0x10, 0x00, 0x64, 0x12, 0x01, 0x20, 0x00, 0xAA, 0x55};  // mV unit, /10^3
    d = dec(v);
    CHECK(tcmeter_convert(&d, clk += 1000, &t) && !t.valid && tcmeter_status() == TC_RANGE);
    CHECK_STR(tcmeter_status_text(TC_RANGE), "NOT 200mV");
    uint8_t vv[METER_FRAME_LEN] = {0x10, 0x00, 0x64, 0x20, 0x01, 0x20, 0x00, 0xAA, 0x55};  // volts unit
    d = dec(vv);
    CHECK(tcmeter_convert(&d, clk += 1000, &t) && !t.valid && tcmeter_status() == TC_RANGE);
    // other functions' frames are none of its business; U15's own relative mode is not a reading
    uint8_t dcv[METER_FRAME_LEN] = {0x31, 0x00, 0x01, 0x0C, 0x01, 0x20, 0x00, 0xAA, 0x55};
    d = dec(dcv);
    CHECK(!tcmeter_convert(&d, clk += 1000, &t));
    frame(raw, 100);
    raw[6] |= 0x40;
    d = dec(raw);
    CHECK(tcmeter_convert(&d, clk += 1000, &t) && !t.valid);
}

// NIST's test point from OpenOSC's review of the same mode: at a 0 degC junction -6.441090 mV is about -260 degC
// degC or degF: the reading, the statistics and a relative delta (x1.8, no offset), the fixed junction
static void test_unit(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);
    CHECK(tcmeter_cfg()->unit == 0 && tcmeter_to_unit(25.0) == 25.0 && tcmeter_from_unit(25.0) == 25.0);
    CHECK(!tcmeter_set_unit(2) && !tcmeter_set_unit(-1) && tcmeter_cfg()->unit == 0);
    feedn(310, &ok);
    double c = feedn(310, &ok).value;
    tcmeter_take_changed();
    CHECK(tcmeter_set_unit(1) && tcmeter_take_changed() && tcmeter_cfg()->unit == 1);  // a change ends the statistics
    CHECK(within(tcmeter_to_unit(25.0), 77.0, 1e-9) && within(tcmeter_from_unit(77.0), 25.0, 1e-9));
    CHECK(within(tcmeter_to_unit(-40.0), -40.0, 1e-9) && within(tcmeter_delta_to_unit(10.0), 18.0, 1e-9));
    feedn(310, &ok);
    struct meter_decoded r = feedn(310, &ok);
    CHECK(r.valid && within(r.value, c * 1.8 + 32.0, 1e-9) && r.decimals == 1);
    CHECK_STR(r.unit, "F");
    CHECK_STR(r.text, "212.2");  // 100.097 degC
    // a negative temperature keeps its sign and the offset: -39 degC is -38.x degF
    feedn(-250, &ok);
    r = feedn(-250, &ok);
    CHECK(r.value < -30 && within(r.value, tcmeter_to_unit((r.value - 32.0) / 1.8), 1e-9) && r.text[0] == '-');
    // over range and limits in degF too
    r = feedn(0xFFFF, &ok);
    CHECK(r.ol && tcmeter_status() == TC_OL);
    // the fixed junction is entered in the unit: 86 degF is 30 degC, within the -50..100 degC window (-58..212 degF)
    CHECK(tcmeter_set_cj_fixed(tcmeter_from_unit(86.0)) && within(tcmeter_cj_fixed(), 30.0, 1e-9));
    CHECK(tcmeter_set_cj_fixed(tcmeter_from_unit(212.0)) && !tcmeter_set_cj_fixed(tcmeter_from_unit(212.2)));
    CHECK(tcmeter_set_cj_fixed(tcmeter_from_unit(-58.0)) && !tcmeter_set_cj_fixed(tcmeter_from_unit(-58.2)));
    CHECK(tcmeter_set_cj_fixed(tcmeter_from_unit(77.0)));

    // a relative delta in degF is 1.8 times the degC one, high resolution (two decimals)
    double delta[2];
    for (int unit = 0; unit < 2; unit++) {
        reset();
        tcmeter_set_cj_source(TC_CJ_FIXED);
        tcmeter_set_hires(true);
        tcmeter_set_unit(unit);
        struct meter_session s;
        meterfmt_session_reset(&s, METER_FUNC_COUNT);
        uint32_t t = 0;
        for (int i = 0; i < 40; i++) {
            r = feed(2000, t += 250, &ok);
            meterfmt_session_feed(&s, &r);
        }
        CHECK(meterfmt_session_rel(&s, true));
        for (int i = 0; i < 160; i++) {
            r = feed(2004, t += 250, &ok);
            meterfmt_session_feed(&s, &r);
        }
        delta[unit] = s.shown;
        CHECK(r.decimals == 2 && strlen(strchr(s.text, '.')) == 3);
        CHECK(meterfmt_session_meas(&s) == s.shown);
    }
    CHECK(within(delta[1], delta[0] * 1.8, 1e-9) && delta[0] > 0.9);
}

static void test_cold_end(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);
    tcmeter_set_cj_fixed(0.0);
    feedn(-644, &ok);
    struct meter_decoded r = feedn(-644, &ok);  // -6.44 mV on the 0.01 mV scale
    CHECK(ok && r.valid && !r.ol && within(r.value, -260.0, 1.0));
    double c;
    CHECK(tc_temp_c(TC_K, -6.441090, &c) && within(c, -260.0, 0.01));
    // the junction window and the conversion's agree: -50 degC is accepted and converts, -50.1 is refused
    tcmeter_set_cj_fixed(-50.0);
    feedn(100, &ok);
    r = feedn(100, &ok);
    CHECK(r.valid && tcmeter_status() == TC_OK && tc_temp_c(TC_K, 1.0 + tc_emf_mv(TC_K, -50.0), &c) && within(r.value, c, 1e-9));
    CHECK(!tcmeter_set_cj_fixed(-50.1));
}

// The high-resolution view: smoothed, two decimals, junction held, relative on its own reading
static void test_hires(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);
    tcmeter_set_hires(true);
    struct meter_decoded r = feed(1000, 0, &ok);  // 10.00 mV, the first frame starts the filter
    CHECK(r.decimals == 2 && ok);
    CHECK(strchr(r.text, '.') && strlen(strchr(r.text, '.')) == 3);  // two decimals
    double base = r.value;
    // a 0.10 mV step (2.4 degC, under the restart threshold): after one time constant 63 % of it
    double c0 = r.value;
    uint32_t t = 0;
    for (int i = 0; i < 12; i++) r = feed(1010, t += 250, &ok);  // 12 frames of 250 ms = 3 s = one time constant
    double end;
    CHECK(tc_temp_c(TC_K, 10.10 + tc_emf_mv(TC_K, 25.0), &end));
    double frac = (r.value - c0) / (end - c0);
    CHECK(within(frac, 0.632, 0.01));
    for (int i = 0; i < 80; i++) r = feed(1010, t += 250, &ok);  // 20 s more
    CHECK(within(r.value, end, 0.005));
    CHECK(r.value > base);
    // every frame gives a value in this view, however often they come
    int given = 0;
    for (int i = 0; i < 30; i++) {
        feed(1010, t += 33, &ok);
        given += ok;
    }
    CHECK(given == 30);

    // quantised input: counts alternating 1000 and 1001 settle on the mean to far better than one count (0.25 degC)
    reset();
    tcmeter_set_cj_source(TC_CJ_FIXED);
    tcmeter_set_hires(true);
    t = 0;
    double mean_expect;
    CHECK(tc_temp_c(TC_K, 10.005 + tc_emf_mv(TC_K, 25.0), &mean_expect));
    for (int i = 0; i < 200; i++) r = feed(i & 1 ? 1001 : 1000, t += 250, &ok);
    CHECK(within(r.value, mean_expect, 0.04));
    double lo = 1e9, hi = -1e9;
    for (int i = 0; i < 40; i++) {
        r = feed(i & 1 ? 1001 : 1000, t += 250, &ok);
        if (r.value < lo) lo = r.value;
        if (r.value > hi) hi = r.value;
    }
    CHECK(hi - lo < 0.06);  // the raw readings differ by 0.25 degC: the ripple is a quarter of that or less

    // a jump of more than 0.25 mV follows at once; so does a pause longer than two time constants
    r = feed(1100, t += 250, &ok);
    CHECK(tc_temp_c(TC_K, 11.0 + tc_emf_mv(TC_K, 25.0), &mean_expect) && within(r.value, mean_expect, 1e-9));
    r = feed(1105, t += 250, &ok);
    CHECK(r.value > mean_expect && r.value < mean_expect + 0.2);  // 0.05 mV (1.2 degC) a frame later: smoothed
    r = feed(1105, t += 6001, &ok);
    CHECK(tc_temp_c(TC_K, 11.05 + tc_emf_mv(TC_K, 25.0), &mean_expect) && within(r.value, mean_expect, 1e-9));
    r = feed(0xFFFF, t += 250, &ok);  // over range: the filter starts again with the next reading
    r = feed(1000, t += 250, &ok);
    CHECK(tc_temp_c(TC_K, 10.0 + tc_emf_mv(TC_K, 25.0), &mean_expect) && within(r.value, mean_expect, 1e-9));
}

static void test_hires_junction(void) {
    reset();
    bool ok;
    tcmeter_set_hires(true);
    mcu(C25);  // 25.0 degC
    uint32_t t = clk;
    struct meter_decoded r = feed(500, t, &ok);
    double first = r.value, cj;
    CHECK(tcmeter_cj_c(&cj) && within(cj, 25.0, 0.01));
    mcu(1760);  // the MCU warms by 8 degC over the next minutes
    t = clk;
    for (int i = 0; i < 100; i++) r = feed(500, t += 250, &ok);
    CHECK(within(r.value, first, 1e-6));  // the junction is held: no trend
    CHECK(tcmeter_cj_c(&cj) && within(cj, 25.0, 0.01));
    // the normal view follows the sensor: the same voltage reads higher as the junction warms
    tcmeter_set_hires(false);
    feedn(500, &ok);
    r = feedn(500, &ok);
    CHECK(tcmeter_cj_c(&cj) && within(cj, battery_temp_counts_to_c(1760), 0.01));
    CHECK(r.value > first + 7.0);
    // the latch is taken again when the view is chosen again, and a restart (new function) takes it afresh
    tcmeter_set_hires(true);
    t = clk;
    r = feed(500, t += 250, &ok);
    CHECK(tcmeter_cj_c(&cj) && within(cj, battery_temp_counts_to_c(1760), 0.01));
    mcu(C25);
    tcmeter_restart();
    t = clk;
    r = feed(500, t += 250, &ok);
    CHECK(tcmeter_cj_c(&cj) && within(cj, 25.0, 0.01));
    // with no sensor the latch waits for one
    reset();
    tcmeter_set_hires(true);
    t = clk;
    r = feed(500, t, &ok);
    CHECK(!r.valid && tcmeter_status() == TC_NO_CJ && !tcmeter_cj_c(&cj));
    mcu(C25);
    r = feed(500, t += 250, &ok);
    CHECK(r.valid && tcmeter_cj_c(&cj));
}

// Relative in the high-resolution view reads the change since it was pressed, with two decimals
static void test_relative(void) {
    reset();
    bool ok;
    tcmeter_set_cj_source(TC_CJ_FIXED);
    tcmeter_set_hires(true);
    struct meter_session s;
    meterfmt_session_reset(&s, METER_FUNC_COUNT);
    uint32_t t = 0;
    struct meter_decoded r;
    for (int i = 0; i < 40; i++) {
        r = feed(2000, t += 250, &ok);
        meterfmt_session_feed(&s, &r);
    }
    CHECK(s.func == METER_TEMP && s.n == 40 && !s.rel);
    double zero = s.shown;
    CHECK(meterfmt_session_rel(&s, true));
    CHECK(s.rel && s.n == 0 && s.rel_ref == zero);
    CHECK_STR(s.text, "0.00");
    // a 0.04 mV rise (about 1 degC), taken up by the filter over several time constants
    for (int i = 0; i < 160; i++) {
        r = feed(2004, t += 250, &ok);
        meterfmt_session_feed(&s, &r);
    }
    double want;
    CHECK(tc_temp_c(TC_K, 20.04 + tc_emf_mv(TC_K, 25.0), &want));
    CHECK(within(s.shown, want - zero, 0.01));
    CHECK(within(s.shown, 0.98, 0.05));
    char expect[16];
    meterfmt_fixed(expect, sizeof expect, s.shown, 2);
    CHECK_STR(s.text, expect);
    CHECK(s.min <= s.max && s.min >= 0 && s.max <= s.shown + 1e-9 && s.n == 160);  // Min, Max and Avg are in the same unit
    CHECK(within(meterfmt_session_avg(&s), (s.min + s.max) / 2, 0.5));
    CHECK(meterfmt_session_meas(&s) == s.shown);
    // and back to the absolute reading
    CHECK(meterfmt_session_rel(&s, false));
    CHECK(within(s.shown, want, 1e-3));
}

int main(void) {
    test_mcu();
    test_mcu_filter();
    test_config();
    test_convert();
    test_normal();
    test_open_and_range();
    test_cold_end();
    test_unit();
    test_hires();
    test_hires_junction();
    test_relative();
    printf("tcmeter: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
