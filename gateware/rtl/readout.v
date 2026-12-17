// The MCU's way into the record: RD_POS sets the place (0 is the record's oldest word), each RD_DATA read moves on by one.
// The next word is fetched ahead, so back-to-back reads find theirs ready.
`include "fh_regs.vh"
module readout #(parameter AW = 15) (
    input               clk,
    input               rst,
    input               wr,
    input      [7:0]    wa,
    input      [AW-1:0] wd,
    input      [7:0]    ra,
    input               rd_end,
    output reg [15:0]   rd,
    input      [AW-1:0] first,      // where the oldest word sits
    output reg [AW-1:0] raddr,
    input      [15:0]   rdata
);
    reg [AW-1:0] pos, ask;
    reg [15:0]   now, next;
    reg [3:0]    f0, f1;            // a fetch under way for now, for next
    wire set = wr && wa == `R_RD_POS;
    wire move = rd_end && ra == `R_RD_DATA;
    always @(posedge clk) begin
        // ask, raddr, the memory's two registers, then here
        f0 <= {f0[2:0], set};
        f1 <= {f1[2:0], f0[0] || move};
        if (set) begin
            pos <= wd;
            ask <= wd;
        end else if (move) begin
            pos <= pos + 1'b1;
            ask <= pos + {{(AW-2){1'b0}}, 2'd2};
            now <= next;
        end else if (f0[0]) ask <= ask + 1'b1;
        raddr <= first + ask;
        if (f0[3]) now <= rdata;
        if (f1[3]) next <= rdata;
        rd <= ra == `R_RD_DATA ? now : ra == `R_RD_POS ? {{(16-AW){1'b0}}, pos} : 16'd0;
        if (rst) begin
            f0  <= 4'd0;
            f1  <= 4'd0;
            pos <= {AW{1'b0}};
        end
    end
endmodule
