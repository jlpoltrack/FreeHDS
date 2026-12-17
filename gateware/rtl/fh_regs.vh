// Register map of the FreeHDS gateware: index i is at 0x60000000 + (i << 17) on the MCU's bus, 16 bits wide.
// The text form, with fields and units, is docs/gateware-registers.md: change both together.
`ifndef FH_REGS_VH
`define FH_REGS_VH

// Same index and meaning as stock's: Owon's bootloader and FreeHDS's loader draw with these on any gateware
`define R_LCD_DATA    8'h01
`define R_LCD_WRITE   8'h02
`define R_LAYERS      8'h03
`define R_READY       8'h49
`define R_BUZZER      8'hAB
`define R_BACKLIGHT   8'hAD
`define R_PALETTE     8'hC0  // C0-CC
`define R_PANEL       8'hFC

// System
`define R_ID0         8'h00
`define R_ID1         8'h04
`define R_VERSION     8'h05
`define R_BUILD0      8'h06
`define R_BUILD1      8'h07
`define R_STATUS      8'h08
`define R_SCRATCH     8'h09
`define R_UNLOCK      8'h0A
`define R_REBOOT_ADDR 8'h0B
`define R_REBOOT_KEY  8'h0C

// Acquisition (settings take effect at the next R_ACQ_CMD start)
`define R_ACQ_CMD     8'h10
`define R_ACQ_MODE    8'h11
`define R_ACQ_DIV0    8'h12
`define R_ACQ_DIV1    8'h13
`define R_ACQ_PRE     8'h14
`define R_ACQ_POST    8'h15
`define R_ACQ_AUTO0   8'h16
`define R_ACQ_AUTO1   8'h17
`define R_ACQ_HOLD0   8'h18
`define R_ACQ_HOLD1   8'h19
`define R_ACQ_STATUS  8'h1A
`define R_ACQ_TRIGPOS 8'h1B
`define R_ACQ_FRAC    8'h1C
`define R_ACQ_SEG     8'h1D
`define R_ACQ_COUNT   8'h1E
`define R_ACQ_LEN     8'h1F
`define R_ACQ_TIME0   8'h20
`define R_ACQ_TIME1   8'h21
`define R_ACQ_TIME2   8'h22

// Trigger (live: no start needed)
`define R_TRG_MODE    8'h30
`define R_TRG_L1HI    8'h31
`define R_TRG_L1LO    8'h32
`define R_TRG_L2HI    8'h33
`define R_TRG_L2LO    8'h34
`define R_TRG_TMIN0   8'h35
`define R_TRG_TMIN1   8'h36
`define R_TRG_TMAX0   8'h37
`define R_TRG_TMAX1   8'h38
`define R_TRG_COUNT   8'h39

// Front end
`define R_FE_STATIC   8'h50
`define R_FE_RELAY    8'h51
`define R_ADC_OFFS_A  8'h58
`define R_ADC_OFFS_B  8'h59
`define R_ADC_GAIN_A  8'h5A
`define R_ADC_GAIN_B  8'h5B
`define R_ADC_LIVE    8'h5C

// Readout
`define R_RD_ADDR     8'h70
`define R_RD_DATA     8'h71

// Frequency counters
`define R_CNT_GATE0   8'h80
`define R_CNT_GATE1   8'h81
`define R_CNT1_HI     8'h82
`define R_CNT1_LO     8'h83
`define R_CNT2_HI     8'h84
`define R_CNT2_LO     8'h85
`define R_CNT_SEL     8'h86
`define R_CNT_SEQ     8'h87
`define R_CNT_EDGES0  8'h88
`define R_CNT_EDGES1  8'h89
`define R_CNT_CLKS0   8'h8A
`define R_CNT_CLKS1   8'h8B

// Generator (90-97 take effect together at R_GEN_APPLY)
`define R_GEN_MODE    8'h90
`define R_GEN_STEP0   8'h91
`define R_GEN_STEP1   8'h92
`define R_GEN_STEP2   8'h93
`define R_GEN_DUTY    8'h94
`define R_GEN_AMPL    8'h95
`define R_GEN_OFFS    8'h96
`define R_GEN_BURST   8'h97
`define R_GEN_MSTEP0  8'h98
`define R_GEN_MSTEP1  8'h99
`define R_GEN_MDEPTH  8'h9A
`define R_GEN_APPLY   8'h9B
`define R_GEN_ENABLE  8'h9C
`define R_GEN_TADDR   8'h9D
`define R_GEN_TDATA   8'h9E

// Trace display
`define R_DSP_START0  8'hD0
`define R_DSP_START1  8'hD1
`define R_DSP_STEP0   8'hD2
`define R_DSP_STEP1   8'hD3
`define R_DSP_CTRL    8'hD4
`define R_DSP_COL1    8'hD5
`define R_DSP_COL2    8'hD6
`define R_DSP_COLG    8'hD7
`define R_DSP_REDRAW  8'hD8
`define R_DSP_STATUS  8'hD9
`define R_DSP_SEL     8'hDA
`define R_DSP_MINMAX  8'hDB
`define R_DSP_SUM0    8'hDC
`define R_DSP_SUM1    8'hDD
`define R_DSP_CNT0    8'hDE
`define R_DSP_CNT1    8'hDF

`define FH_UNLOCK_KEY 16'h4648
`define FH_REBOOT_KEY 16'hB007

`endif
