// Which scope backend drives the FPGA: chosen once at boot from its ID registers (docs/gateware-firmware.md)
#include "scope_hw.h"

#include "fpga.h"
#include "log.h"

const struct scope_hw *scope_hw = &scope_hw_stock;

bool scope_hw_ours(uint16_t id0, uint16_t id1) { return id0 == 0x4648U && id1 == 0x4453U; }

// Ours has no backend yet (scope_hw_fh.c, step 3): stock's writes leave it alone, as it ignores them while locked
const struct scope_hw *scope_hw_pick(uint16_t id0, uint16_t id1) {
    (void)id0;
    (void)id1;
    return &scope_hw_stock;
}

void scope_hw_choose(void) {
    uint16_t id0 = fpga_read(SCOPE_HW_ID0), id1 = fpga_read(SCOPE_HW_ID1);
    scope_hw = scope_hw_pick(id0, id1);
    if (scope_hw_ours(id0, id1)) log_printf("FreeHDS gateware: no scope driver for it in this build, stock's used");
}
