// The split's 2 X[k] (k = 0 to 8192, a clock or more between them) windowed and as a level: Hann's window is
// 2 X[k] - X[k-1] - X[k+1] of the spectrum, so it takes neither a table nor a multiplier and keeps a sine's peak. LEVEL is
// 32 log2 of the power, 0.094 dB a step, the transform's exponent included; one a bin, k = 0 to 8191 in order. A power
// under 16, below the transform's own rounding, counts as 0.
module fft_level (
    input                    clk,
    input                    first,          // before the first X
    input                    hann,
    input             [4:0]  expo,
    input                    x_valid,
    input      signed [18:0] x_re, x_im,
    output reg               valid,
    output reg        [11:0] level
);
    reg signed [18:0] r1, i1, r2, i2;        // X[k], X[k-1]
    reg signed [19:0] nr, ni;                // the neighbours' sum
    reg signed [20:0] yr, yi;
    reg        [1:0]  have;                  // X's taken, up to 2
    reg        [12:1] v;
    // Clipped to 18 bits (two are dropped)
    function signed [17:0] fit(input signed [18:0] y);
        fit = y[18] != y[17] ? {y[18], {17{~y[18]}}} : y[17:0];
    endfunction
    reg signed [17:0] fr, fi, m;
    reg signed [35:0] sq;
    reg        [35:0] p5, p6;
    initial {r1, i1, r2, i2, nr, ni, yr, yi, have, v, fr, fi, m, sq, p5, p6} = 0;
    always @(posedge clk) begin
        v <= {v[11:1], x_valid && have != 2'd0 && !first};
        if (first) have <= 2'd0;
        else if (x_valid) begin
            have <= have == 2'd0 ? 2'd1 : 2'd2;
            {r1, i1, r2, i2} <= {x_re, x_im, r1, i1};
            // X[-1] is X[1]'s conjugate
            nr <= !hann ? 20'sd0 : have == 2'd1 ? $signed({x_re, 1'b0}) : r2 + x_re;
            ni <= !hann || have == 2'd1 ? 20'sd0 : i2 + x_im;
        end
        yr <= $signed({r2, 1'b0}) - nr;       // clock 2; r2 is X[k] by now
        yi <= $signed({i2, 1'b0}) - ni;
        if (v[2]) {fr, fi} <= {fit(yr[20:2]), fit(yi[20:2])};
        m <= v[3] ? fr : fi;                 // one multiplier: the real part's square, then the other's
        sq <= m * m;
        p5 <= sq;                            // 6: real; 7: imaginary
        p6 <= p5 + sq;                       // 7
    end

    // The leading one's place and the five bits after it
    reg [35:0] a, b, c;
    reg [5:0]  ea, eb, ec;
    wire [35:0] a4 = |a[35:28] ? a : {a[27:0], 8'd0};
    reg  [35:0] n1;
    reg  [4:0]  frac;
    reg  [5:0]  whole;
    reg         zero, zero2;
    reg  [5:0]  whole2;
    function [4:0] curve(input [4:0] x);     // 32 log2(1 + x / 32), at each step's middle
        case (x)
            5'd0: curve = 5'd1;   5'd1: curve = 5'd2;   5'd2: curve = 5'd3;   5'd3: curve = 5'd5;
            5'd4: curve = 5'd6;   5'd5: curve = 5'd7;   5'd6: curve = 5'd9;   5'd7: curve = 5'd10;
            5'd8: curve = 5'd11;  5'd9: curve = 5'd12;  5'd10: curve = 5'd13; 5'd11: curve = 5'd14;
            5'd12: curve = 5'd15; 5'd13: curve = 5'd16; 5'd14: curve = 5'd17; 5'd15: curve = 5'd18;
            5'd16: curve = 5'd19; 5'd17: curve = 5'd20; 5'd18: curve = 5'd21; 5'd19: curve = 5'd22;
            5'd20: curve = 5'd23; 5'd21: curve = 5'd24; 5'd22: curve = 5'd25; 5'd23: curve = 5'd25;
            5'd24: curve = 5'd26; 5'd25: curve = 5'd27; 5'd26: curve = 5'd28; 5'd27: curve = 5'd29;
            5'd28: curve = 5'd29; 5'd29: curve = 5'd30; 5'd30: curve = 5'd31; default: curve = 5'd31;
        endcase
    endfunction
    initial {a, b, c, ea, eb, ec, n1, frac, whole, whole2, zero, zero2, valid, level} = 0;
    always @(posedge clk) begin
        a <= |p6[35:20] ? p6 : {p6[19:0], 16'd0};                                   // 8
        ea <= |p6[35:20] ? 6'd35 : 6'd19;
        b <= a4;                                                                    // 9
        eb <= |a[35:28] ? ea : ea - 6'd8;
        c <= |b[35:32] ? b : {b[31:0], 4'd0};                                       // 10
        ec <= |b[35:32] ? eb : eb - 6'd4;
        n1 <= c[35] ? c : c[34] ? {c[34:0], 1'd0} : c[33] ? {c[33:0], 2'd0} : {c[32:0], 3'd0};     // 11
        whole <= ec - (c[35] ? 6'd0 : c[34] ? 6'd1 : c[33] ? 6'd2 : 6'd3);
        zero <= c[35:32] == 4'd0;
        frac <= curve(n1[34:30]);                                                   // 12
        whole2 <= whole;
        zero2 <= zero;
        valid <= v[12];                                                             // 13
        level <= (zero2 ? 12'd0 : {1'b0, whole2, frac}) + {1'b0, expo, 6'd0};
    end
    wire unused = &{1'b0, yr[1:0], yi[1:0], n1[35], n1[29:0]};
endmodule
