// The registers only the HDS2202S's image has, on top of the shared map (docs/gateware-registers.md "On the HDS2202S").
// Not in fh_regs.vh: that file goes into the other scopes' image, which this board's changes must leave as it is.
`ifndef LS_REGS_VH
`define LS_REGS_VH
`include "fh_regs.vh"
// Eight samples a clock (docs/hds2202s.md): bits 1:0 the rate, 0 as DIV says, 1-3 250, 500 and 1000 MSa/s with DIV 1;
// bit 2 the trigger's place counted in those samples (above 125 MSa/s always)
`define R_ACQ_FAST    8'h2C
// In place of 50-53 as the other scopes have them (adc_ls.v): the ADC's PLL and the core's clock, the lines, two serial ports
`define R_LS_CLOCK    8'h50     // bit 0 the ADC's PLL runs, 1 the core on its clock; reads 4 locked, 5 good, 6 taken, 7 steady, 15:8 slips
`define R_LS_CTL      8'h53     // bits 2:0 as stock's F9; reads bit 15 a serial word on its way
`define R_LS_LOW      8'h58     // the low half of a serial word
`define R_LS_ADC      8'h59     // and its high half: sent to the ADC, bit 8 CH1's half, 7:0 the ADC's register
`define R_LS_CHIP     8'h5A     // or to the sample clock's chip
// Averaging, ACQ_MODE bit 9: 0 leaves it out (gw_build.py and run.py --average 0), a trial
`ifndef LS_AVERAGE
`define LS_AVERAGE    1
`endif
// FEATURES here: bit 12 says it is the HDS2202S's image; no bit 9 (the sin(x)/x curve), bit 7 not without averaging.
// Without bit 14 it has no high resolution at all
`define LS_FEATURES   (((`FH_FEATURES | 16'h1000) & ~16'h0280) | (`LS_AVERAGE != 0 ? 16'h0080 : 16'h0000))
`endif
