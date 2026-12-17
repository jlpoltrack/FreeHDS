// Attenuator, gain and coupling lines, and the latching relays' coils. The coils are never on for longer than
// COIL_CLKS whatever the MCU does, and rest as long again before the next pulse.
`include "fh_regs.vh"
module front_end #(parameter COIL_CLKS = 50_000_000) (  // 400 ms, stock's pulse
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    output reg [15:0] lines,
    output reg [1:0]  coil
);
    reg [26:0] left;
    reg        rest;
    wire       idle = left == 27'd0 && !rest && coil == 2'd0;
    always @(posedge clk) begin
        if (wr && wa == `R_FE_STATIC) lines <= wd;
        if (left != 27'd0) left <= left - 27'd1;
        else if (coil != 2'd0) begin
            coil <= 2'd0;
            rest <= 1'b1;
            left <= COIL_CLKS[26:0];
        end else rest <= 1'b0;
        if (wr && wa == `R_FE_RELAY) begin
            if (wd[1:0] == 2'd0) begin                  // early end: still rests
                if (coil != 2'd0) begin
                    coil <= 2'd0;
                    rest <= 1'b1;
                    left <= COIL_CLKS[26:0];
                end
            end else if (idle) begin
                coil <= wd[1:0];
                left <= COIL_CLKS[26:0] - 27'd1;
            end
        end
        rd <= ra == `R_FE_STATIC ? lines : ra == `R_FE_RELAY ? {13'd0, !idle, coil} : 16'd0;
        if (rst) begin
            lines <= 16'd0;
            coil <= 2'd0;
            left <= 27'd0;
            rest <= 1'b0;
        end
    end
endmodule
