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

// At stock's indexes, with stock's meaning: Owon's bootloader and FreeHDS's resident loader use them on any gateware
`define R_LCD_DATA    8'h01
`define R_LCD_WRITE   8'h02
`define R_READY       8'h49
`define R_PALETTE     8'hC0  // C0-CC: pixel values 3-15

`define FH_REBOOT_KEY 16'hB007
`define FH_UNLOCK_HIGH 8'h5A  // the unlock key's high byte; the low one is the map's version

`endif
