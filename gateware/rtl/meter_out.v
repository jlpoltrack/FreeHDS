// The meter's two lines as stock V6.1.0 drives them: T14 from METER's bit 1, held as stock's pad register holds it;
// T13 a free-running 54 kHz from the first clock, under no register (docs/gateware-registers.md "The meter's lines").
`include "fh_regs.vh"
module meter_out (
    input             clk,
    input             wr,
    input      [7:0]  wa,
    input      [1:0]  wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    output reg        pin_func,     // T14: METER bit 1
    output reg        pin_wave      // T13: 1,204 clocks high, then 1,111 low, as stock's traced counter
);
    localparam [11:0] HIGH = 12'd1204, PERIOD = 12'd2315;
    reg [11:0] n;
    reg        on;                  // METER bit 0: kept and read back, but on no ball, as in stock V6.1.0
    initial begin
        n = 12'd0;
        {on, pin_func, pin_wave} = 3'b000;
    end
    // No reset but configuration, as stock's: meter.c knows nothing of ours, so its copy of METER stays true
    always @(posedge clk) begin
        n <= n == PERIOD - 12'd1 ? 12'd0 : n + 12'd1;
        pin_wave <= n < HIGH;
        if (wr && wa == `R_METER) {pin_func, on} <= wd;
        rd <= ra == `R_METER ? {14'd0, pin_func, on} : 16'd0;
    end
endmodule
