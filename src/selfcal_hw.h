// Self calibration on the real scope, generator and record read (selfcal.h's ops).
#ifndef SELFCAL_HW_H
#define SELFCAL_HW_H

#include <stdbool.h>

void selfcal_hw_init(void);  // hands selfcal.c its ops; once, after scope_init and gen_init

// The generator was lost (gwfault_hw.c): one a step has borrowed stays off after it too. True if its output was on before
bool selfcal_hw_gen_lost(void);

#endif
