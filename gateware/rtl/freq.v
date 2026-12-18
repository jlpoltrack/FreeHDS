// A reciprocal frequency counter on one lane's live samples: a comparator with hysteresis between two levels, and in
// each gate the rising edges after the first and the clocks from the first to the last, published at the gate's end.
module freq (
    input                    clk,
    input                    rst,
    input      signed [7:0]  s,
    input      signed [17:0] upper,     // in 16-bit point values: a sample counts 256
    input      signed [17:0] lower,
    input                    gate_end,  // one clock: the gate ends, and the next begins in this clock
    output reg        [15:0] seq,
    output reg        [31:0] edges,
    output reg        [33:0] clocks
);
    localparam [1:0] UNK = 2'd0, LOW = 2'd1, HIGH = 2'd2;
    reg  signed [7:0]  s1;
    reg                up, dn, seen;
    reg         [1:0]  cs;
    reg         [31:0] cnt;
    reg         [33:0] span, cap;           // clocks since the gate's first rise; at the last
    wire               rise = cs == LOW && up;
    initial {s1, up, dn, seen, cs, cnt, span, cap, seq, edges, clocks} = {8'd0, 3'd0, UNK, 32'd0, 68'd0, 16'd0, 66'd0};
    always @(posedge clk) begin
        s1 <= s;
        up <= $signed({{2{s1[7]}}, s1, 8'd0}) >= upper;
        dn <= $signed({{2{s1[7]}}, s1, 8'd0}) <= lower;
        cs <= cs == HIGH ? (dn ? LOW : HIGH) : cs == LOW ? (up ? HIGH : LOW) : dn ? LOW : up ? HIGH : UNK;
        span <= rise && (!seen || gate_end) ? 34'd1 : span + 34'd1;
        if (gate_end) begin
            {seq, edges, clocks} <= {seq + 16'd1, cnt, cap};
            {seen, cnt, cap} <= {rise, 66'd0};
        end else if (rise) begin
            if (seen) {cnt, cap} <= {cnt + 32'd1, span};
            seen <= 1'b1;
        end
        if (rst) {cs, seen, seq, edges, clocks} <= {UNK, 1'b0, 16'd0, 66'd0};
    end
endmodule
