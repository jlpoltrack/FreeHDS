// Register indexes of the FreeHDS gateware. Index i is at 0x60000000 + (i << 17) on the MCU's bus, 16 bits wide.
// Fields and the reserved ranges: docs/gateware-registers.md; change both together.
`ifndef FH_REGS_VH
`define FH_REGS_VH

// System
`define R_ID0         8'h00
`define R_ID1         8'h04
`define R_VERSION     8'h05
`define R_BUILD0      8'h06
`define R_BUILD1      8'h07
`define R_STATUS      8'h08
`define R_SCRATCH     8'h09
`define R_REBOOT_ADDR 8'h0A
`define R_REBOOT_KEY  8'h0B
`define R_UNLOCK      8'h0C
`define R_OPEN        8'h0D

// At stock's indexes, with stock's meaning: Owon's bootloader and FreeHDS's resident loader use them on any gateware
`define R_LCD_DATA    8'h01
`define R_LCD_WRITE   8'h02
`define R_LAYERS      8'h03
`define R_READY       8'h49
`define R_SHOT_LOAD   8'hA0   // the screen read back, as stock's: 1 starts at SHOT_ADDR, pixels made as read
`define R_SHOT_ADDR0  8'hA1   // the band's first pixel (0 the top left), low half
`define R_SHOT_ADDR1  8'hA2
`define R_SHOT_DATA   8'hA3   // the band's next pixel, RGB565 as the panel shows it
`define R_SHOT_READY  8'hA4
`define R_SHOT_ON     8'hA5
`define R_METER       8'hAA   // bit 0 lets the 54 kHz onto T13 (*likely* U15's power); bit 1 on T14, the function line
`define R_BUZZER      8'hAB
`define R_BACKLIGHT   8'hAD
`define R_PALETTE     8'hC0  // C0-CC: pixel values 3-15
`define R_PALETTE_DOTS 8'hCD // the graticule's dots and centre axes
`define R_TRACE_CTRL  8'hD0   // a write applies D1-D7 at the next pass
`define R_TRACE_START0 8'hD1  // the view: START, 1/256 point, low half
`define R_TRACE_STEP  8'hD2
`define R_TRACE_START1 8'hD3
`define R_TRACE_GAIN_A 8'hD4
`define R_TRACE_GAIN_B 8'hD5
`define R_TRACE_POS_A 8'hD6
`define R_TRACE_POS_B 8'hD7
`define R_TRACE_STEP_FINE 8'hD8   // the step's 8 bits below TRACE_STEP's
`define R_REF_SHOW    8'hD9   // bits 1:0: the two reference slots shown
`define R_REF_IDX     8'hDA   // bits 8:0 the column, bit 9 the slot: where REF_DATA writes next
`define R_REF_DATA    8'hDB   // {top row, bottom row} of that column; then the next column
`define R_PANEL_RESET 8'hF8
`define R_PANEL_SETUP 8'hFC

// The capture: settings are taken over at ACQ_CMD's start
`define R_ACQ_CMD     8'h10
`define R_ACQ_MODE    8'h11
`define R_ACQ_DIV0    8'h12
`define R_ACQ_DIV1    8'h13
`define R_ACQ_PRE     8'h14
`define R_ACQ_POST    8'h15
`define R_ACQ_WAIT0   8'h16
`define R_ACQ_WAIT1   8'h17
`define R_ACQ_SHIFT   8'h18
`define R_ACQ_STATUS  8'h1A
`define R_ACQ_FRAC    8'h1B
`define R_ACQ_SUB0    8'h1C
`define R_ACQ_SUB1    8'h1D
`define R_ACQ_COUNT0  8'h1E
`define R_ACQ_COUNT1  8'h1F
`define R_ACQ_DELAY0  8'h20   // words from the trigger's on before POST counts, 24 bits
`define R_ACQ_DELAY1  8'h21
`define R_TRG_MODE    8'h30
`define R_TRG_LEVEL   8'h31
`define R_TRG_HYST    8'h32
`define R_TRG_LEVEL2  8'h33
`define R_TRG_COND    8'h34
`define R_TRG_T1_0    8'h35
`define R_TRG_T1_1    8'h36
`define R_TRG_T2_0    8'h37
`define R_TRG_T2_1    8'h38
`define R_TRG_HOLD0   8'h39
`define R_TRG_HOLD1   8'h3A
`define R_TRG_COUNT   8'h3B
`define R_RD_POS      8'h70
`define R_RD_DATA     8'h71

// The ADC
`define R_ADC_CLOCK   8'h50     // on, late, the edges, the routing balls, A a clock later
`define R_ADC_DATA    8'h51
`define R_ADC_LIVE    8'h52
`define R_ADC_PHASE   8'h53

// The front end's lines, and the samples' offset, clip and gain
`define R_FE_ATT      8'h60
`define R_FE_LINES    8'h61
`define R_FE_POS1     8'h62
`define R_FE_POS2     8'h63
`define R_VRT_TRIM_A  8'h64
`define R_VRT_TRIM_B  8'h65
`define R_VRT_OFFSET  8'h66
`define R_VRT_CLIP    8'h67
`define R_VRT_POS     8'h68

// The generator, at stock's indexes with stock's meaning (src/gen.c), but GEN_DUTY and engine 4
`define R_GEN_RANGE   8'h54   // PWM of 12,500 clocks
`define R_GEN_OFFSET  8'h56   // PWM of 12,500 clocks
`define R_GEN_AMP     8'h5B   // the samples' factor, 65536 for one
`define R_GEN_STEP0   8'h80   // 80-82: phase step, taken with 82
`define R_GEN_STEP1   8'h81
`define R_GEN_STEP2   8'h82
`define R_GEN_TABLE_RST 8'h83 // a write starts the table over; reads the position
`define R_GEN_TABLE   8'h84
`define R_GEN_HIGH0   8'h85   // 85-87: square, clocks held high less 1, taken with 87
`define R_GEN_HIGH1   8'h86
`define R_GEN_HIGH2   8'h87
`define R_GEN_LOW0    8'h88   // 88-8A: and low, taken with 8A
`define R_GEN_LOW1    8'h89
`define R_GEN_LOW2    8'h8A
`define R_GEN_ENGINE  8'h8B
`define R_GEN_DUTY    8'h8F   // ours: engine 4's share of the period high
`define R_GEN_ON      8'h90
`define R_GEN_OFF     8'hB8

// Measurements of each shown trace pass, the counters, the 600 screen points
`define R_MEAS_SEQ    8'h91   // counts the published sets
`define R_MEAS_IDX    8'h92   // the word MEAS_DATA gives next
`define R_MEAS_DATA   8'h93   // that word; then the index moves on
`define R_POINTS_IDX  8'h94   // bits 8:0 the column, bit 9 the channel
`define R_POINTS_DATA 8'h95   // {highest, lowest} top byte; then the next column
`define R_FREQ_GATE   8'h96   // the counters' gate in ms, 0 counting as 1
`define R_FREQ_LEVEL  8'h97   // the counters' levels, signed counts: CH1's (lane A) in 7:0, lane B's in 15:8

`define FH_REBOOT_KEY 16'hB007
`define FH_UNLOCK_HIGH 8'h5A  // the unlock key's high byte; the low one is the map's version

`endif
