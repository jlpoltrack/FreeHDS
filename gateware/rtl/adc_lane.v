// One ADC half: raw code to a signed 8-bit sample with offset and gain correction. 4 clocks.
// offs: signed, 1/16 count; gain: unsigned, 0x4000 = 1.
module adc_lane #(parameter OFFSET_BINARY = 0) (
    input                    clk,
    input             [7:0]  raw,
    input      signed [11:0] offs,
    input             [15:0] gain,
    output reg signed [7:0]  q
);
    reg signed [7:0]  s1;
    reg signed [13:0] s2;
    reg signed [30:0] p;
    wire signed [30:0] r = (p + 31'sd131072) >>> 18;
    always @(posedge clk) begin
        s1 <= {raw[7] ^ (OFFSET_BINARY != 0), raw[6:0]};
        s2 <= $signed({{2{s1[7]}}, s1, 4'd0}) + $signed({{2{offs[11]}}, offs});
        p  <= s2 * $signed({1'b0, gain});
        q  <= r > 31'sd127 ? 8'sd127 : r < -31'sd128 ? -8'sd128 : r[7:0];
    end
endmodule
