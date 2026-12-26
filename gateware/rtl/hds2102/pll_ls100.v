// pll_sys.v with a second output: 500 MHz, which leaves the FPGA for the HDS2102's ADC. A file of its own, so that the
// HDS2202S's netlist stays as it is. Stock's image makes the same two clocks with this PLL.
module pll_ls100 (input clk_10m, output clk_125m, output clk_500m, output lock);
    wire [4:0] c;
    wire       done;
    assign clk_125m = c[0];
    assign clk_500m = c[1];
    EG_PHY_PLL #(
        .FIN("10.000"), .REFCLK_DIV(1), .FBCLK_DIV(100), .FEEDBK_MODE("NOCOMP"), .FEEDBK_PATH("VCO_PHASE_0"),
        .CLKC0_ENABLE("ENABLE"), .CLKC0_DIV(8), .CLKC0_CPHASE(7), .CLKC0_FPHASE(0),
        .CLKC1_ENABLE("ENABLE"), .CLKC1_DIV(2), .CLKC1_CPHASE(1), .CLKC1_FPHASE(0),
        .STDBY_ENABLE("DISABLE"), .PLLRST_ENA("ENABLE"), .SYNC_ENABLE("DISABLE"),
        .GMC_GAIN(0), .ICP_CURRENT(9), .KVCO(2), .LPF_CAPACITOR(2), .LPF_RESISTOR(8)
    ) pll (
        .refclk(clk_10m), .fbclk(1'b0), .reset(1'b0), .stdby(1'b0), .extlock(lock), .clkc(c),
        .psclk(1'b0), .psdown(1'b0), .psstep(1'b0), .psclksel(3'd0), .psdone(done), .load_reg(1'b0),
        .dclk(1'b0), .dcs(1'b0), .dwe(1'b0), .di(8'h00), .daddr(6'h00));
    wire unused = &{1'b0, c[4:2], done};
endmodule
