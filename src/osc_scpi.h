// Stock's oscilloscope SCPI commands on image 3's scope.c, so Tools-Bench hds.py status and capture work.
#ifndef OSC_SCPI_H
#define OSC_SCPI_H

void osc_scpi_register(const char *version);  // after scpi_init(); version goes into the header's "IDN"

#endif
