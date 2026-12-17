// Simulation model of Anlogic's EG_PHY_PLL, the parts pll_125.v uses: feedback from the VCO, output 0 at the
// frequency the dividers give for the measured reference, lock 1 us after the reference starts and gone when it stops. Not Anlogic's code.
`timescale 1ns/1ps
module EG_PHY_PLL #(
    parameter FIN = "", parameter REFCLK_DIV = 1, parameter FBCLK_DIV = 1, parameter FEEDBK_MODE = "",
    parameter FEEDBK_PATH = "",
    parameter CLKC0_ENABLE = "", parameter CLKC0_DIV = 1, parameter CLKC0_CPHASE = 0, parameter CLKC0_FPHASE = 0,
    parameter STDBY_ENABLE = "", parameter PLLRST_ENA = "", parameter SYNC_ENABLE = "",
    parameter GMC_GAIN = 0, parameter ICP_CURRENT = 0, parameter KVCO = 0, parameter LPF_CAPACITOR = 0,
    parameter LPF_RESISTOR = 0
) (
    input refclk, fbclk, reset, stdby, load_reg, psclk, psdown, psstep, dclk, dcs, dwe,
    input [2:0] psclksel,
    input [7:0] di,
    input [5:0] daddr,
    output extlock, psdone,
    output [4:0] clkc
);
    real was, ref_ns, vco_ns;
    reg c0, locked;
    integer edges;
    initial begin
        was = 0;
        ref_ns = 0;
        vco_ns = 0;
        c0 = 0;
        locked = 0;
        edges = 0;
        if (FEEDBK_PATH != "VCO_PHASE_0") $fatal(1, "PLL model: only feedback from the VCO");
    end
    always @(posedge refclk) begin
        ref_ns = $realtime - was;
        was = $realtime;
        // Feedback: refclk / REFCLK_DIV = VCO / FBCLK_DIV
        vco_ns = ref_ns * REFCLK_DIV / FBCLK_DIV;
        edges = edges + 1;
        if (edges == 10) begin
            if (vco_ns < 0.833 || vco_ns > 3.334) $fatal(1, "PLL model: VCO outside 300-1200 MHz");
            locked = 1;
        end
    end
    always begin
        if (locked) #(vco_ns * CLKC0_DIV / 2.0) c0 = !c0;
        else @(posedge locked);
    end
    reg present;
    initial present = 0;
    always #50 present = locked && ($realtime - was < 3 * ref_ns);
    assign extlock = present && !reset;
    assign clkc = {4'b0000, c0};
    assign psdone = 1'b0;
endmodule
