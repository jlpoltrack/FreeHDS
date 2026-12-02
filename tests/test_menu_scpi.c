// menu_scpi.c: menu settings over SCPI, against a fake menu store
#include <stdio.h>
#include <string.h>

#include "menu_scpi.h"
#include "scope_ui.h"
#include "scpi.h"
#include "ui/menu_scope.h"

static int checks, fails;
#define CHECK(c)                                                         \
    do {                                                                 \
        checks++;                                                        \
        if (!(c)) {                                                      \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            fails++;                                                     \
        }                                                                \
    } while (0)

static int32_t store[256];
static int sets;
int32_t scope_ui_setting(uint16_t id) { return store[id & 0xFF]; }
void scope_ui_set_setting(uint16_t id, int32_t v) {
    store[id & 0xFF] = v;
    sets++;
}

static char tb[512];
static const char *q(const char *line) {
    static char lb[SCPI_LINE_MAX + 1];
    scpi_out_t out = {.buf = tb, .cap = sizeof tb - 1};
    strcpy(lb, line);
    if (!scpi_execute(lb, strlen(lb), &out)) return "";
    while (out.len && tb[out.len - 1] == '\n') out.len--;
    tb[out.len] = 0;
    return tb;
}
static int err(void) { return scpi_error_pop(); }

int main(void) {
    scpi_init("TEST", "0");
    menu_scpi_register();

    q(":ACQ:TYPE PEAK");
    CHECK(store[UI_ACQ_MODE] == 1 && !strcmp(q(":ACQ:TYPE?"), "PEAK"));
    q(":ACQuire:TYPE normal");
    CHECK(store[UI_ACQ_MODE] == 0 && !strcmp(q(":ACQ:TYPE?"), "NORM"));
    q(":ACQ:TYPE AVER");  // averaging is not built
    CHECK(err() == SCPI_ERR_ILLEGAL_VALUE && store[UI_ACQ_MODE] == 0);

    q(":MEAS:SOUR CHAN2");
    CHECK(store[UI_MEAS_SOURCE] == 1 && !strcmp(q(":MEAS:SOUR?"), "CHAN2"));
    q(":MEAS:SOUR BOTH");
    CHECK(store[UI_MEAS_SOURCE] == 2 && !strcmp(q(":MEAS:SOUR?"), "BOTH"));
    q(":MEAS:SOUR CHAN2");
    q(":MEAS:SPAN REC");
    CHECK(store[UI_MEAS_SPAN] == 1 && !strcmp(q(":MEAS:SPAN?"), "REC"));
    q(":MEAS:DISP OFF");
    CHECK(store[UI_DISP_READOUTS] == 0 && !strcmp(q(":MEAS:DISP?"), "0"));
    q(":CURS:DISP ON");
    CHECK(store[UI_DISP_CURSORS] == 1);
    q(":DISP:GRID 0");
    CHECK(store[UI_DISP_GRID] == 0 && !strcmp(q(":DISPlay:GRID?"), "0"));
    q(":SYST:BEEP ON");
    CHECK(store[UI_SYS_BEEP] == 1 && !strcmp(q(":SYST:BEEP?"), "1"));

    q(":SYST:DISP:BRIG 7");
    CHECK(store[UI_SYS_BRIGHTNESS] == 7 && !strcmp(q(":SYST:DISP:BRIG?"), "7"));
    sets = 0;
    q(":SYST:DISP:BRIG 11");
    CHECK(err() == -222 && sets == 0);
    q(":SYST:DISP:BRIG 0");
    CHECK(err() == -222 && store[UI_SYS_BRIGHTNESS] == 7);
    q(":SYST:BEEP");
    CHECK(err() == SCPI_ERR_MISSING_PARAM);

    // the panel's items: exactly the ones named, in id order in the reply
    q(":MEAS:SHOW VRMS,freq,PDUT");
    CHECK(store[UI_MEAS_RMS] == 1 && store[UI_MEAS_FREQ] == 1 && store[UI_MEAS_DUTY] == 1 && store[UI_MEAS_PKPK] == 0);
    CHECK(!strcmp(q(":MEAS:SHOW?"), "FREQ,VRMS,PDUT"));
    q(":MEAS:SHOW NONE");
    CHECK(!strcmp(q(":MEAS:SHOW?"), "NONE") && store[UI_MEAS_RMS] == 0);
    store[UI_MEAS_COUNTER] = 1;
    sets = 0;
    q(":MEAS:SHOW VPP,BOGUS");  // a bad name changes nothing
    CHECK(err() == SCPI_ERR_ILLEGAL_VALUE && sets == 0 && !strcmp(q(":MEAS:SHOW?"), "COUN"));
    CHECK(err() == 0);

    printf("menu_scpi: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
