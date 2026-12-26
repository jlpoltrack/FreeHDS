// The HDS2102's four samples of each channel a clock made the eight ls_core takes: after each the mean of it and the next,
// rounded down. A mean lies on the line between its two, so nothing is seen that wasn't there, and every second of the eight
// is a sample: a record at 500 MSa/s and below holds no mean (docs/hds2102.md "Design"). A clock later than they came.
module ls_double (
    input          clk,
    input  [63:0]  in,          // {CH1's lane, CH2's}, four each, the oldest lowest, offset binary; not registered
    output [127:0] lines        // the same with eight each
);
    reg [63:0] s;
    initial s = 64'd0;
    always @(posedge clk) s <= in;
    genvar c, k;
    generate
        for (c = 0; c < 2; c = c + 1) begin : lane
            wire [39:0] five = {in[32 * c +: 8], s[32 * c +: 32]};      // the fourth's mean needs the next clock's first
            for (k = 0; k < 4; k = k + 1) begin : pair
                wire [8:0] sum = {1'b0, five[8 * k +: 8]} + {1'b0, five[8 * k + 8 +: 8]};
                assign lines[64 * c + 16 * k +: 16] = {sum[8:1], five[8 * k +: 8]};
                wire unused = &{1'b0, sum[0]};
            end
        end
    endgenerate
endmodule
