// The record: 32K x 16 in all sixteen ERAM32K blocks, inferred one by one so that each uses its own output register:
// choosing among sixteen in the clock of the read itself missed 125 MHz. rdata follows raddr by two clocks and
// still has that choice in it: register it.
module record_mem #(parameter AW = 15) (
    input               clk,
    input               we,
    input      [AW-1:0] waddr,
    input      [15:0]   wdata,
    input      [AW-1:0] raddr,
    output     [15:0]   rdata
);
    localparam BW = AW - 4;
    wire [15:0] q [0:15];
    reg  [3:0]  bank1, bank2;
    always @(posedge clk) begin
        bank1 <= raddr[AW-1:BW];
        bank2 <= bank1;
    end
    assign rdata = q[bank2];
    genvar i;
    generate
        for (i = 0; i < 16; i = i + 1) begin : block
            record_block #(.AW(BW)) ram (.clk(clk), .we(we && waddr[AW-1:BW] == i), .waddr(waddr[BW-1:0]),
                                         .wdata(wdata), .raddr(raddr[BW-1:0]), .rdata(q[i]));
        end
    endgenerate
endmodule
