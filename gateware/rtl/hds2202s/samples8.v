// What peak detect needs of the eight samples a clock brings: the smallest and largest of each lane. x takes lane A, or with
// src lane B, whose own go to b. Four clocks from the samples to the results.
module samples8 (
    input                    clk,
    input                    src,
    input             [63:0] s_a,       // the clock's oldest sample in bits 7:0
    input             [63:0] s_b,
    output reg signed [7:0]  xmin,
    output reg signed [7:0]  xmax,
    output reg signed [7:0]  bmin,
    output reg signed [7:0]  bmax
);
    (* mem2reg *) reg         [63:0] s [0:1];                             // 1: the lanes
    (* mem2reg *) reg signed  [7:0]  lo1 [0:7], hi1 [0:7], lo2 [0:3], hi2 [0:3];  // 2, 3: of two, of four; four of each lane, x first
    integer            l, i;
    wire signed [7:0]  p [0:7], q [0:7];                    // each pair's older and newer sample
    genvar             g;
    generate
        for (g = 0; g < 8; g = g + 1) begin : pair
            assign p[g] = s[g / 4][16 * (g % 4) +: 8];
            assign q[g] = s[g / 4][16 * (g % 4) + 8 +: 8];
        end
    endgenerate
    initial begin
        {s[0], s[1]} = 128'd0;
        for (i = 0; i < 8; i = i + 1) {lo1[i], hi1[i]} = 16'd0;
        for (i = 0; i < 4; i = i + 1) {lo2[i], hi2[i]} = 16'd0;
        {xmin, xmax, bmin, bmax} = 32'd0;
    end
    always @(posedge clk) begin
        s[0] <= src ? s_b : s_a;
        s[1] <= s_b;
        for (l = 0; l < 8; l = l + 1) {lo1[l], hi1[l]} <= p[l] < q[l] ? {p[l], q[l]} : {q[l], p[l]};
        for (i = 0; i < 4; i = i + 1) begin
            lo2[i] <= lo1[2 * i] < lo1[2 * i + 1] ? lo1[2 * i] : lo1[2 * i + 1];
            hi2[i] <= hi1[2 * i] > hi1[2 * i + 1] ? hi1[2 * i] : hi1[2 * i + 1];
        end
        xmin <= lo2[0] < lo2[1] ? lo2[0] : lo2[1];
        xmax <= hi2[0] > hi2[1] ? hi2[0] : hi2[1];
        bmin <= lo2[2] < lo2[3] ? lo2[2] : lo2[3];
        bmax <= hi2[2] > hi2[3] ? hi2[2] : hi2[3];
    end
endmodule
