// The samples' digital part of the vertical scale, as stock's gateware does it for each half of the ADC: plus an
// offset, clipped to +-CLIP, times TRIM / 1024 rounded down; with GND the position instead. Five clocks, the same for
// both halves. From reset on it passes samples unchanged.
`include "ls_regs.vh"
// PLAIN: no offset and no clip, as stock's image for the HDS2202S has none (their registers then do nothing). EIGHT: a clock
// brings eight samples of each half; else all eight are one, scaled once.
module ls_vertical #(parameter PLAIN = 0, parameter EIGHT = 0) (
    input                    clk,
    input                    rst,
    input                    wr,
    input             [7:0]  wa,
    input             [15:0] wd,
    input             [7:0]  ra,
    output reg        [15:0] rd,
    input             [1:0]  gnd,
    input             [63:0] in_a,      // eight samples a clock of each half, the oldest in bits 7:0
    input             [63:0] in_b,
    output            [63:0] out_a,
    output            [63:0] out_b
);
    reg signed [11:0] trim_a, trim_b;
    reg        [15:0] offset, clip, pos;    // half B in the high byte
    initial begin
        trim_a = 12'sd1024;
        trim_b = 12'sd1024;
        offset = 16'd0;
        clip   = 16'h8080;
        pos    = 16'd0;
    end
    always @(posedge clk) begin
        if (wr) case (wa)
            `R_VRT_TRIM_A: trim_a <= wd[11:0];
            `R_VRT_TRIM_B: trim_b <= wd[11:0];
            `R_VRT_OFFSET: offset <= wd;
            `R_VRT_CLIP:   clip   <= wd;
            `R_VRT_POS:    pos    <= wd;
            default: ;
        endcase
        case (ra)
            `R_VRT_TRIM_A: rd <= {{4{trim_a[11]}}, trim_a};
            `R_VRT_TRIM_B: rd <= {{4{trim_b[11]}}, trim_b};
            `R_VRT_OFFSET: rd <= offset;
            `R_VRT_CLIP:   rd <= clip;
            `R_VRT_POS:    rd <= pos;
            default:       rd <= 16'd0;
        endcase
        if (rst) begin
            trim_a <= 12'sd1024;
            trim_b <= 12'sd1024;
            offset <= 16'd0;
            clip   <= 16'h8080;
            pos    <= 16'd0;
        end
    end
    // Each multiplier's own trim, a clock after the last one's: the multipliers stand in a column as high as the chip, one register
    // for all was 2 ns late, and TD makes one of equal ones. A new trim is in all of them 8 clocks on
    localparam        N = EIGHT != 0 ? 8 : 1;
    reg signed [11:0] own_a [0:N-1], own_b [0:N-1];
    integer           j;
    initial for (j = 0; j < N; j = j + 1) {own_a[j], own_b[j]} = {2{12'sd1024}};
    always @(posedge clk) begin
        for (j = N - 1; j > 0; j = j - 1) {own_a[j], own_b[j]} <= {own_a[j - 1], own_b[j - 1]};
        {own_a[0], own_b[0]} <= {trim_a, trim_b};
    end
    genvar i;
    generate
        for (i = 0; i < N; i = i + 1) begin : at
            ls_vertical_half #(.PLAIN(PLAIN)) half_a (.clk(clk), .in(in_a[8 * i +: 8]), .offset(offset[7:0]), .clip(clip[7:0]), .trim(own_a[i]),
                                  .gnd(gnd[0]), .pos(pos[7:0]), .out(out_a[8 * i +: 8]));
            ls_vertical_half #(.PLAIN(PLAIN)) half_b (.clk(clk), .in(in_b[8 * i +: 8]), .offset(offset[15:8]), .clip(clip[15:8]), .trim(own_b[i]),
                                  .gnd(gnd[1]), .pos(pos[15:8]), .out(out_b[8 * i +: 8]));
        end
        if (EIGHT == 0) begin : one
            assign out_a[63:8] = {7{out_a[7:0]}};
            assign out_b[63:8] = {7{out_b[7:0]}};
            wire unused = &{1'b0, in_a[63:8], in_b[63:8]};
        end
    endgenerate
endmodule
