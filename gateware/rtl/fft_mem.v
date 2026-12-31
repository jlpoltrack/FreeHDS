// The transform's 8K complex values in two banks of 4K x 32, eight ERAM32K: half of the record's memory. A value's bank is
// the parity of its index, so the two of any butterfly lie in different ones. rdata follows raddr by three clocks.
module fft_mem (
    input             clk,
    input      [1:0]  we,
    input      [11:0] waddr0, waddr1,
    input      [31:0] wdata0, wdata1,
    input      [11:0] raddr0, raddr1,
    output reg [31:0] rdata0, rdata1
);
    wire [31:0] q [0:3];
    reg  [1:0]  up1, up2;
    initial {up1, up2, rdata0, rdata1} = 0;
    always @(posedge clk) begin
        up1 <= {raddr1[11], raddr0[11]};
        up2 <= up1;
        rdata0 <= q[{1'b0, up2[0]}];
        rdata1 <= q[{1'b1, up2[1]}];
    end
    genvar b, h;
    generate
        for (b = 0; b < 4; b = b + 1) begin : bank
            wire [11:0] wa = b[1] ? waddr1 : waddr0, ra = b[1] ? raddr1 : raddr0;
            wire [31:0] wd = b[1] ? wdata1 : wdata0;
            for (h = 0; h < 2; h = h + 1) begin : half
                record_block ram (.clk(clk), .we(we[b / 2] && wa[11] == b[0]), .waddr(wa[10:0]), .wdata(wd[16 * h +: 16]),
                                  .raddr(ra[10:0]), .rdata(q[b][16 * h +: 16]));
            end
        end
    endgenerate
endmodule
