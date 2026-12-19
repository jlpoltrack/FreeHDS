// Pixel value to RGB565: 1 white and 2 black are fixed, 3-15 come from registers, 0 is the hole for the layer below.
`include "fh_regs.vh"
module palette (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,           // one clock after ra; 0 for other blocks' indexes
    input      [3:0]  value,
    output     [15:0] rgb,          // combinational
    input      [3:0]  value2,       // the screen read-back's
    output     [15:0] rgb2,
    output     [15:0] c_ch1,        // the FPGA layer's colours, as stock: C2, C3, CD, C7
    output     [15:0] c_ch2,
    output reg [15:0] c_dot,
    output     [15:0] c_edge,
    output     [15:0] c_ref         // CB, the MCU's violet: the reference slots
);
    reg [15:0] entry [0:15];           // 0-2 unused: a whole array keeps TD from tying off its reads
    wire [3:0] slot = wa[3:0] + 4'd3;
    wire [3:0] rslot = ra[3:0] + 4'd3;
    integer i;
    always @(posedge clk) begin
        rd <= ra >= `R_PALETTE && ra <= `R_PALETTE + 8'd12 ? entry[rslot] : ra == `R_PALETTE_DOTS ? c_dot : 16'd0;
        if (wr && wa == `R_PALETTE_DOTS) c_dot <= wd;
        if (wr && wa >= `R_PALETTE && wa <= `R_PALETTE + 8'd12) entry[slot] <= wd;
        if (rst) for (i = 0; i < 16; i = i + 1) entry[i] <= 16'h0000;
        if (rst) c_dot <= 16'h0000;
    end
    wire [15:0] stored = entry[value];
    assign {c_ch1, c_ch2, c_edge, c_ref} = {entry[5], entry[6], entry[10], entry[14]};
    initial c_dot = 16'h0000;
    assign rgb = value == 4'd1 ? 16'hFFFF : value < 4'd3 ? 16'h0000 : stored;
    wire [15:0] stored2 = entry[value2];
    assign rgb2 = value2 == 4'd1 ? 16'hFFFF : value2 < 4'd3 ? 16'h0000 : stored2;
endmodule
