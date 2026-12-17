// The MCU's window on the record: write a start index, then read words from one address, each read moving on by one.
`include "fh_regs.vh"
module readout (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    input             rd_end,
    output reg [15:0] rd,
    output reg        req,
    output reg [14:0] idx,
    input             valid,
    input      [15:0] q
);
    reg [15:0] data;
    always @(posedge clk) begin
        req <= 1'b0;
        if (wr && wa == `R_RD_ADDR) begin
            idx <= wd[14:0];
            req <= 1'b1;
        end else if (rd_end && ra == `R_RD_DATA) begin
            idx <= idx + 15'd1;
            req <= 1'b1;
        end
        if (valid) data <= q;
        rd <= ra == `R_RD_DATA ? data : ra == `R_RD_ADDR ? {1'b0, idx} : 16'd0;
        if (rst) begin
            idx <= 15'd0;
            req <= 1'b0;
        end
    end
endmodule
