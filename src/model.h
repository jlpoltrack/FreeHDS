// Which scope of the family this is, from the model string in the unit's record (+0x3C). Hardware-free.
// Two boards: the HDS25S's, whose FPGA image and ADC the HDS25, HDS242, HDS252 and HDS272 share, each with or without the S
// (generator); and the 200 MHz one, HDS2202 "_LS", with another ADC, a clock chip and another front end (docs/hds2202s.md).
// The 100 MHz models are neither (docs/models.md).
#ifndef MODEL_H
#define MODEL_H

#include <stdbool.h>
#include <stdint.h>

enum model_board { BOARD_HDS25, BOARD_LS200 };

struct model {
    char name[12];           // as in *IDN?: "HDS25S", "HDS242", "HDS2202S", ...
    enum model_board board;  // what drives the FPGA, the ADC and the front end goes by this, never by the name
    bool known;    // the string is one of ours; else the rest is the HDS25S's
    bool gen;      // the generator is fitted
};

// The installers apply the same rule before they write (MODEL_RE in tools/re/mcuflash.py and flasher/src/swd/gd32.ts)
void model_parse(const uint8_t *rec, struct model *m);

#endif
