// A real transform of 16384 values in place: 8192 complex ones (even values real, odd ones imaginary), decimation in
// frequency, one butterfly a clock with four multipliers, 16 bits with one exponent for all (block floating point). Then
// the split into the real signal's spectrum through the same multipliers: twice X[k] for k = 0 to 8192, one every second
// clock, times 2^-expo. 13 x 4,112 + 16,400 clocks. The memory's data comes three clocks after its address (fft_mem.v).
module fft_core (
    input                    clk,
    input                    rst,
    input                    start,
    input             [1:0]  big,            // of the values loaded: some past 2^14, some past 2^13
    output                   busy,
    output reg        [4:0]  expo,
    output reg        [1:0]  we,
    output reg        [11:0] waddr0, waddr1,
    output reg        [31:0] wdata0, wdata1,
    output reg        [11:0] raddr0, raddr1,
    input             [31:0] rdata0, rdata1,
    output reg               x_valid,
    output reg signed [18:0] x_re, x_im
);
    localparam IDLE = 2'd0, PASS = 2'd1, SPLIT = 2'd2, DRAIN = 2'd3;
    localparam PIPE = 14;                    // clocks from the counter to the memory's write port
    reg  [1:0]  state;
    reg  [3:0]  stage;                       // 0 to 12, 13 the split
    reg  [12:0] low;                         // the pass's partners are LOW + 1 apart
    reg  [14:0] n;
    reg  [3:0]  drain;
    reg  [1:0]  sh, seen;
    reg  [PIPE:1] v;
    wire        split = stage == 4'd13;
    wire        go = state == PASS || state == SPLIT;
    assign busy = state != IDLE;

    function [1:0] shift_for(input [1:0] b);
        shift_for = b[1] ? 2'd2 : {1'b0, b[0]};
    endfunction
    initial {state, stage, low, n, drain, sh, seen, v, expo} = 0;
    always @(posedge clk) begin
        v <= {v[PIPE-1:1], go};
        n <= go ? n + 15'd1 : 15'd0;
        case (state)
            IDLE: if (start) begin
                state <= PASS;
                stage <= 4'd0;
                low <= 13'h0FFF;
                sh <= shift_for(big);
                expo <= {3'd0, shift_for(big)};
            end
            PASS: if (n[11:0] == 12'hFFF) state <= DRAIN;
            SPLIT: if (n == 15'd16385) state <= DRAIN;
            default: if (drain == 4'd15) begin
                state <= split ? IDLE : stage == 4'd12 ? SPLIT : PASS;
                stage <= stage + 4'd1;
                low <= low >> 1;
                if (stage < 4'd12) begin
                    sh <= shift_for(seen);
                    expo <= expo + {3'd0, shift_for(seen)};
                end
            end
        endcase
        drain <= state == DRAIN ? drain + 4'd1 : 4'd0;
        if (rst) begin
            state <= IDLE;
            v <= 0;
        end
    end

    // The two indexes of butterfly T: a 0 and a 1 put in where the pass's partners differ
    function [12:0] first(input [11:0] t, input [11:0] lo);
        first = {t & ~lo, 1'b0} | {1'b0, t & lo};
    endfunction
    function [12:0] reversed(input [12:0] x);
        integer i;
        for (i = 0; i < 13; i = i + 1) reversed[i] = x[12 - i];
    endfunction

    // Read side. Clock 1: indexes; 2: addresses and the angle; 5: data; 6: in order
    reg  [12:0] a1, b1;
    reg  [13:0] k1, ang2;
    reg  [5:2]  odd;                         // the first index lies in bank 1
    wire [12:0] step1 = a1 & low;            // within the group: the angle, before the pass's factor
    wire [12:0] back = n[13:1] ^ {13{n[0]}}; // the split's second value is Z[-k], k's complement plus 1
    initial {a1, b1, k1, ang2, odd, raddr0, raddr1} = 0;
    always @(posedge clk) begin
        if (split) begin
            a1 <= reversed(back + {12'd0, n[0]});
            b1 <= reversed(back + {12'd0, n[0]});
        end else begin
            a1 <= first(n[11:0], low[11:0]);
            b1 <= first(n[11:0], low[11:0]) | (low + 13'd1);
        end
        k1 <= n[14:1];
        raddr0 <= ^a1 ? b1[12:1] : a1[12:1];
        raddr1 <= ^a1 ? a1[12:1] : b1[12:1];
        odd <= {odd[4:2], ^a1};
        ang2 <= split ? k1 : {step1, 1'b0} << stage;
    end
    wire signed [17:0] tc9, ts9;
    fft_twiddle turn (.clk(clk), .ang(ang2), .c(tc9), .s(ts9));

    reg signed [15:0] ar, ai, br, bi;        // clock 6: the butterfly's two; in the split A is the last value, B this one
    reg signed [16:0] sr7, si7, dr7, di7;
    reg signed [16:0] sr8, si8, dr8, di8;
    wire       [31:0] one = odd[5] ? rdata1 : rdata0, two = odd[5] ? rdata0 : rdata1;
    // Halved SH times, a half to the even neighbour
    function signed [16:0] scaled(input signed [16:0] x, input [1:0] by);
        scaled = by == 2'd0 ? x : by == 2'd1 ? {x[16], x[16:1]} + {16'd0, x[1] && x[0]}
                                             : {{2{x[16]}}, x[16:2]} + {16'd0, x[1] && (x[0] || x[2])};
    endfunction
    wire [1:0] by = split ? 2'd0 : sh;
    initial {ar, ai, br, bi, sr7, si7, dr7, di7, sr8, si8, dr8, di8} = 0;
    always @(posedge clk) begin
        if (split) begin
            {ar, ai} <= {br, bi};
            {br, bi} <= one;
            sr7 <= ar + br;                  // twice the even values' spectrum, then twice the odd ones'
            si7 <= ai - bi;
            dr7 <= ai + bi;
            di7 <= br - ar;
        end else begin
            {ar, ai} <= one;
            {br, bi} <= two;
            sr7 <= ar + br;
            si7 <= ai + bi;
            dr7 <= ar - br;
            di7 <= ai - bi;
        end
        sr8 <= scaled(sr7, by);
        si8 <= scaled(si7, by);
        dr8 <= scaled(dr7, by);
        di8 <= scaled(di7, by);
    end

    reg  [11:0] m;
    reg  [12:0] a13, b13;

    // Times cos - j sin. Clock 9 a plain register, 10 the multipliers' own, 11 products, 12 their sums, 13 rounded
    reg signed [17:0] dr9, di9, dr10, di10, tc10, ts10;
    reg signed [35:0] rc, is, ic, rs;
    reg signed [36:0] pr12, pi12;
    reg signed [18:0] pr13, pi13;
    reg signed [16:0] sr [9:13], si [9:13];
    wire signed [36:0] pr_r = pr12 + 37'sd65536, pi_r = pi12 + 37'sd65536;
    integer j;
    initial begin
        {dr9, di9, dr10, di10, tc10, ts10, rc, is, ic, rs, pr12, pi12, pr13, pi13} = 0;
        for (j = 9; j < 14; j = j + 1) {sr[j], si[j]} = 0;
    end
    always @(posedge clk) begin
        {dr9, di9} <= {dr8[16], dr8, di8[16], di8};
        {dr10, di10, tc10, ts10} <= {dr9, di9, tc9, ts9};
        rc <= dr10 * tc10;
        is <= di10 * ts10;
        ic <= di10 * tc10;
        rs <= dr10 * ts10;
        pr12 <= rc + is;
        pi12 <= ic - rs;
        pr13 <= pr_r[35:17];
        pi13 <= pi_r[35:17];
        {sr[9], si[9]} <= {sr8, si8};
        for (j = 10; j < 14; j = j + 1) {sr[j], si[j]} <= {sr[j-1], si[j-1]};
    end
    wire unused = &{1'b0, pr_r[36], pi_r[36], pr_r[16:0], pi_r[16:0], v[PIPE], low[12], b1[0], b13[0]};

    // Write side: the same addresses from a counter of its own, 12 clocks behind
    reg  [13:1] phase;                        // the split's second clock of two
    initial phase = 0;
    always @(posedge clk) phase <= {phase[12:1], n[0]};
    wire [31:0] sum = {sr[13][15:0], si[13][15:0]}, turned = {pr13[15:0], pi13[15:0]};
    wire        odd13 = ^a13;
    function [1:0] size(input [2:0] x);      // past 2^14, past 2^13, by the three highest bits
        size = {x[2] != x[1], x[2] != x[1] || x[2] != x[0]};
    endfunction
    initial {m, a13, b13, we, waddr0, waddr1, wdata0, wdata1, x_valid, x_re, x_im} = 0;
    always @(posedge clk) begin
        m <= !go && !v[12] ? 12'd0 : m + {11'd0, v[12]};
        a13 <= first(m, low[11:0]);
        b13 <= first(m, low[11:0]) | (low + 13'd1);
        we <= {2{v[13] && !split}};
        waddr0 <= odd13 ? b13[12:1] : a13[12:1];
        waddr1 <= odd13 ? a13[12:1] : b13[12:1];
        wdata0 <= odd13 ? turned : sum;
        wdata1 <= odd13 ? sum : turned;
        if (state == PASS && n == 15'd0) seen <= 2'd0;
        else if (we[0]) seen <= seen | size(wdata0[31:29]) | size(wdata0[15:13]) | size(wdata1[31:29]) | size(wdata1[15:13]);
        x_valid <= v[13] && split && phase[13];
        x_re <= {{2{sr[13][16]}}, sr[13]} + pr13;
        x_im <= {{2{si[13][16]}}, si[13]} + pi13;
    end
endmodule
