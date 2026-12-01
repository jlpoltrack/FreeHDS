// OpenOSC's desktop commands as zoyi_gui (fletto2, MIT) sends them, in OpenOSC's names and reply forms, on our scope: the
// system queries, run control, timebase, channels, trigger, acquisition telemetry and the waveform transfer (WAV:PRE?,
// WAV:DATA?, WAV:FRAM?, WAV:ENV?, WAV:MEAS?). Registered ahead of the Owon-form commands: where a header is the same,
// this form wins. What is and is not served: docs/scpi.md "OpenOSC's desktop commands".
#ifndef ZOYI_SCPI_H
#define ZOYI_SCPI_H

#include <stdint.h>

// INJECT_KEY: main.c's key injection field (AUToscale presses the AUTO key through it)
void zoyi_scpi_register(const char *version, volatile uint32_t *inject_key);

#endif
