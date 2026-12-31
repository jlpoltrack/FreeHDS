// Cosine and sine of ANG / 16384 of a turn, in 1/131072, seven clocks after it: the table's value at the middle of eight
// steps, and a straight line from there by the other function (within 1.5 of 1/131072). Adders, not multipliers: TD would
// pack the table's output into them and miss 125 MHz.
module fft_twiddle (
    input                    clk,
    input             [13:0] ang,
    output reg signed [17:0] c,
    output reg signed [17:0] s
);
    reg  [8:0]  i1;
    reg  [2:0]  d1, d2, d3, d4;
    reg  [1:0]  q1, q2, q3, q4, q5, q6;
    wire [16:0] s2, c2;
    fft_sine sine   (.clk(clk), .i(i1),  .s(s2));
    fft_sine cosine (.clk(clk), .i(~i1), .s(c2));

    // 201 / 2^19 is a step's angle: a value's slope a step, in eighths, is the nine highest bits
    function [17:0] slope(input [9:0] v);
        slope = ({8'd0, v} + {5'd0, v, 3'd0}) + ({2'd0, v, 6'd0} + {1'd0, v, 7'd0});
    endfunction
    // Times the distance from the middle, -4 to 3 steps
    function signed [12:0] line(input [8:0] e, input [2:0] d);
        reg signed [12:0] p;
        begin
            p = $signed({4'd0, e & {9{d[0]}}} + {3'd0, e & {9{d[1]}}, 1'd0}) - $signed({2'd0, e & {9{~d[2]}}, 2'd0} - 13'd4);
            line = p >>> 3;
        end
    endfunction

    reg        [16:0] s3, c3, s4, c4, s5, c5;
    reg        [8:0]  es, ec, ps, pc;
    reg signed [12:0] ls, lc;
    reg signed [17:0] s6, c6;
    initial {i1, d1, d2, d3, d4, q1, q2, q3, q4, q5, q6, s3, c3, s4, c4, s5, c5, es, ec, ps, pc, ls, lc, s6, c6, c, s} = 0;
    always @(posedge clk) begin
        {q1, i1, d1} <= ang;
        {q2, d2} <= {q1, d1};
        {q3, d3, s3, c3} <= {q2, d2, s2, c2};
        {q4, d4, s4, c4} <= {q3, d3, s3, c3};
        {es, ps} <= slope(s3[16:7]);
        {ec, pc} <= slope(c3[16:7]);
        {q5, s5, c5} <= {q4, s4, c4};
        ls <= line(ec, d4);
        lc <= line(es, d4);
        q6 <= q5;
        s6 <= $signed({1'b0, s5}) + {{5{ls[12]}}, ls};
        c6 <= $signed({1'b0, c5}) - {{5{lc[12]}}, lc};
        case (q6)
            2'd0: {c, s} <= {c6, s6};
            2'd1: {c, s} <= {-s6, c6};
            2'd2: {c, s} <= {-c6, -s6};
            default: {c, s} <= {s6, -c6};
        endcase
    end
    wire unused = &{1'b0, ps, pc};
endmodule
