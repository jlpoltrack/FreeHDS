// vertical.v's counterpart for the HDS2202S: eight samples of each half a clock, times TRIM / 1024 rounded down; with GND the
// position instead. Stock has neither an offset nor a clip here, so VRT_OFFSET and VRT_CLIP aren't there (they read 0) and
// vertical_half.v's are tied off. Five clocks. From reset on it passes samples unchanged.
`include "ls_regs.vh"
module ls_vertical (
    input                    clk,
    input                    rst,
    input                    wr,
    input             [7:0]  wa,
    input             [15:0] wd,
    input             [7:0]  ra,
    output reg        [15:0] rd,
    input             [1:0]  gnd,
    input             [63:0] in_a,      // the clock's oldest sample in bits 7:0
    input             [63:0] in_b,
    output            [63:0] out_a,
    output            [63:0] out_b
);
    reg signed [11:0] trim_a, trim_b;
    reg        [15:0] pos;                  // half B in the high byte
    initial {trim_a, trim_b, pos, rd} = {12'sd1024, 12'sd1024, 32'd0};
    always @(posedge clk) begin
        if (wr) case (wa)
            `R_VRT_TRIM_A: trim_a <= wd[11:0];
            `R_VRT_TRIM_B: trim_b <= wd[11:0];
            `R_VRT_POS:    pos    <= wd;
            default: ;
        endcase
        case (ra)
            `R_VRT_TRIM_A: rd <= {{4{trim_a[11]}}, trim_a};
            `R_VRT_TRIM_B: rd <= {{4{trim_b[11]}}, trim_b};
            `R_VRT_POS:    rd <= pos;
            default:       rd <= 16'd0;
        endcase
        if (rst) {trim_a, trim_b, pos} <= {12'sd1024, 12'sd1024, 16'd0};
    end
    genvar i;
    generate
        for (i = 0; i < 8; i = i + 1) begin : at
            vertical_half half_a (.clk(clk), .in(in_a[8 * i +: 8]), .offset(8'd0), .clip(8'hFF), .trim(trim_a),
                                  .gnd(gnd[0]), .pos(pos[7:0]), .out(out_a[8 * i +: 8]));
            vertical_half half_b (.clk(clk), .in(in_b[8 * i +: 8]), .offset(8'd0), .clip(8'hFF), .trim(trim_b),
                                  .gnd(gnd[1]), .pos(pos[15:8]), .out(out_b[8 * i +: 8]));
        end
    endgenerate
endmodule
