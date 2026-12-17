// 10 MHz to 125 MHz. VCO 1000 MHz (DS300: 300-1200), fed back inside the PLL (its phase against the input is of no
// interest here), so the phase detector runs at 10 MHz, the least DS300 allows. The loop filter values are those TD's
// generator gave for another 125 MHz PLL: check them with TD's PLL wizard before the first load.
module pll_125 (
    input  clk_10m,
    output clk_125m,
    output lock
);
    wire [4:0] c;
    wire       ps;
    EG_LOGIC_BUFG buf_clk (.i(c[0]), .o(clk_125m));
    EG_PHY_PLL #(
        .FIN("10.000"), .REFCLK_DIV(1), .FBCLK_DIV(100),
        .FEEDBK_MODE("NOCOMP"), .FEEDBK_PATH("VCO_PHASE_0"),
        .CLKC0_ENABLE("ENABLE"), .CLKC0_DIV(8), .CLKC0_CPHASE(7), .CLKC0_FPHASE(0),
        .STDBY_ENABLE("DISABLE"), .PLLRST_ENA("ENABLE"), .SYNC_ENABLE("DISABLE"),
        .GMC_GAIN(2), .ICP_CURRENT(9), .KVCO(2), .LPF_CAPACITOR(1), .LPF_RESISTOR(8)
    ) pll (
        .refclk(clk_10m), .fbclk(1'b0), .reset(1'b0), .stdby(1'b0), .extlock(lock), .clkc(c), .load_reg(1'b0),
        .psclk(1'b0), .psdown(1'b0), .psstep(1'b0), .psclksel(3'b000), .psdone(ps),
        .dclk(1'b0), .dcs(1'b0), .dwe(1'b0), .di(8'h00), .daddr(6'h00));  // do, a SystemVerilog keyword, stays open
    wire unused = &{1'b0, c[4:1], ps};
endmodule
