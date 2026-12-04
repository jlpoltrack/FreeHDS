// Host test of src/gen_scpi.c (OpenOSC's SOURce and OUTPut forms) against a fake gen.c below.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gen.h"
#include "gen_scpi.h"
#include "scpi.h"

static int failures, checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            failures++;                                                     \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

// --- fake gen.c ---------------------------------------------------------------------------------------------

static enum gen_shape shape = GEN_SINE;
static bool on;
static int duty = 50, sym = 100;
static double freq = 1000;
static long amp_mv = 1000, off_mv;
static long uart_baud;

bool gen_select_shape(enum gen_shape s) {
    shape = s;
    return true;
}
enum gen_shape gen_shape_now(void) { return shape; }
bool gen_set_symmetry(int pct) {
    if (pct < 0 || pct > 100) return false;
    sym = pct;
    return true;
}
int gen_symmetry(void) { return sym; }
static unsigned load;
bool gen_set_load(unsigned ohm) {
    if (ohm != 0 && ohm != 50) return false;
    load = ohm;
    return true;
}
unsigned gen_load_ohm(void) { return load; }
static int arb;
bool gen_set_arb(int w) {
    if (w < 0 || w > 13) return false;
    arb = w;
    return true;
}
int gen_arb(void) { return arb; }
bool gen_uart(const char *text, long baud) {
    uart_baud = baud;
    return text[0] && baud >= 300;
}
bool gen_set_duty(int pct) {
    if (pct < 1 || pct > 99) return false;
    duty = pct;
    return true;
}
int gen_duty(void) { return duty; }
bool gen_set_freq(double hz) {
    if (hz <= 0 || hz > 25e6) return false;
    freq = hz;
    return true;
}
bool gen_set_amplitude(long mv) {
    if (mv < 10 || mv > 5000) return false;
    amp_mv = mv;
    return true;
}
bool gen_set_offset(long mv) {
    off_mv = mv;
    return true;
}
void gen_output(bool o) { on = o; }
bool gen_is_on(void) { return on; }
double gen_freq(void) { return freq; }
long gen_amplitude_mv(void) { return amp_mv; }
long gen_offset_mv(void) { return off_mv; }

// --- SCPI ----------------------------------------------------------------------------------------------------

static char buf[256];
static scpi_out_t out = {.buf = buf, .cap = sizeof buf};
static char reply[300];

static const char *run(const char *line) {
    static char lb[SCPI_LINE_MAX + 1];
    size_t n = strlen(line);
    reply[0] = 0;
    memcpy(lb, line, n + 1);
    if (scpi_execute(lb, n, &out)) {
        memcpy(reply, out.buf, out.len);
        reply[out.len] = 0;
    }
    return reply;
}

static bool expect(const char *line, const char *want) {
    const char *got = run(line);
    if (strcmp(got, want) == 0) return true;
    printf("  %s: \"%s\", want \"%s\"\n", line, got, want);
    return false;
}

static int err_of(const char *line) {
    run("*CLS");
    run(line);
    return scpi_error_pop();
}

int main(void) {
    scpi_init("0", "t");
    gen_scpi_register();

    // shapes: OpenOSC's words; a shape leaves the output alone
    CHECK(expect("SOUR:FUNC?", "SIN\n"));
    CHECK(err_of("SOUR:FUNC SQU") == 0 && shape == GEN_SQUARE && !on);
    CHECK(expect("SOUR:FUNC?", "SQU\n"));
    CHECK(err_of("SOUR:FUNC PULS") == 0 && shape == GEN_PULSE);
    CHECK(expect("SOUR:FUNC?", "PULS\n"));
    CHECK(err_of("SOURce:FUNCtion SINusoid") == 0 && shape == GEN_SINE);
    CHECK(err_of("SOUR:FUNC RAMP") == 0 && shape == GEN_RAMP);
    CHECK(err_of("SOUR:FUNC TRI") == -241);  // OpenOSC's, not built here
    CHECK(err_of("SOUR:FUNC ARB") == 0 && shape == GEN_ARB);  // the library shape
    CHECK(expect("SOUR:FUNC?", "ARB\n"));
    CHECK(expect("SOUR:ARB:WAVE?", "STAIRUP\n"));
    CHECK(err_of("SOUR:ARB:WAVE sinc") == 0 && arb == 6);
    CHECK(expect("SOURce:ARBitrary:WAVE?", "SINC\n"));
    CHECK(err_of("SOUR:ARB:WAVE BESSELY") == 0 && arb == 13);
    CHECK(err_of("SOUR:ARB:WAVE NOISE") == SCPI_ERR_ILLEGAL_VALUE && arb == 13);
    CHECK(err_of("SOUR:ARB:WAVE") == SCPI_ERR_MISSING_PARAM);
    CHECK(err_of("SOUR:FUNC RAMP") == 0 && shape == GEN_RAMP);
    CHECK(err_of("SOUR:FUNC NOISE") == SCPI_ERR_ILLEGAL_VALUE);
    CHECK(err_of("SOUR:FUNC") == SCPI_ERR_MISSING_PARAM);

    // frequency, amplitude (Vpp), offset; out of range -222
    CHECK(err_of("SOUR:FREQ 2500") == 0 && freq == 2500);
    CHECK(expect("SOUR:FREQ?", "2.500000e+03\n"));
    CHECK(err_of("SOUR:FREQ 2kHz") == 0 && freq == 2000);
    CHECK(err_of("SOUR:FREQ 2MHz") == 0 && freq == 2e6);  // SCPI: MHZ is mega, not milli
    CHECK(err_of("SOUR:FREQ 30000000") == -222);
    CHECK(err_of("SOUR:FREQ x") == SCPI_ERR_DATA_TYPE);
    CHECK(err_of("SOUR:VOLT 2") == 0 && amp_mv == 2000);
    CHECK(err_of("SOUR:VOLT 500mV") == 0 && amp_mv == 500);
    CHECK(expect("SOUR:VOLT?", "5.000000e-01\n"));
    CHECK(err_of("SOUR:VOLT 9") == -222);
    CHECK(err_of("SOUR:VOLT:OFFS -0.25") == 0 && off_mv == -250);
    CHECK(expect("SOUR:VOLT:OFFS?", "-2.500000e-01\n"));

    // the load the figures are at: 50 ohm or High-Z (INFinity); another number -222
    CHECK(expect("OUTP:LOAD?", "INF\n"));
    CHECK(err_of("OUTP:LOAD 50") == 0 && load == 50);
    CHECK(expect("OUTP:LOAD?", "50\n"));
    CHECK(err_of("OUTPut:LOAD INFinity") == 0 && load == 0);
    CHECK(err_of("OUTP:LOAD 75") == -222 && load == 0);
    CHECK(err_of("OUTP:LOAD x") == SCPI_ERR_DATA_TYPE);
    CHECK(err_of("OUTP:LOAD") == SCPI_ERR_MISSING_PARAM);

    // duty (pulse), symmetry (ramp), the UART source
    CHECK(err_of("SOUR:PULS:DCYC 25") == 0 && duty == 25);
    CHECK(expect("SOUR:PULS:DCYC?", "25\n"));
    CHECK(err_of("SOUR:PULS:DCYC 100") == -222);
    CHECK(err_of("SOUR:RAMP:SYMM 50") == 0 && sym == 50);
    CHECK(expect("SOUR:RAMP:SYMM?", "50\n"));
    CHECK(err_of("SOUR:UART 9600,\"hi\"") == 0 && uart_baud == 9600);
    CHECK(err_of("SOUR:UART 9600") == SCPI_ERR_MISSING_PARAM);

    // the output, and its power-up state (always off here)
    CHECK(expect("OUTP?", "0\n"));
    CHECK(err_of("OUTP ON") == 0 && on);
    CHECK(expect("OUTP?", "1\n"));
    CHECK(err_of("OUTPut 0") == 0 && !on);
    CHECK(err_of("OUTP maybe") == SCPI_ERR_DATA_TYPE);
    CHECK(expect("OUTP:STAR?", "OFF\n"));
    CHECK(err_of("OUTP:STAR OFF") == 0);
    CHECK(err_of("OUTP:STAR REST") == -241);

    // the ZT703S's level and drive nodes: not this model's, NAN and -241 as OpenOSC on its other model (zoyi_gui asks)
    static const char *const zt[] = {"SOUR:LEV:PROF?", "SOUR:LEV:LOW?", "SOUR:LEV:HIGH?", "SOUR:LEV:PATH?", "SOUR:SQU:DRIV?"};
    for (unsigned i = 0; i < sizeof zt / sizeof zt[0]; i++) {
        run("*CLS");
        CHECK(expect(zt[i], "NAN\n") && scpi_error_pop() == -241);
    }
    CHECK(err_of("SOUR:LEV:PROF DED") == -241 && err_of("SOUR:SQU:DRIV PWM") == -241);

    // the Owon forms are gone
    CHECK(expect(":FUNC?", "error\n"));
    CHECK(err_of(":CHAN ON") == SCPI_ERR_UNDEFINED_HEADER && !on);

    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
