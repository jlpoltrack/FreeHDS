// One channel's measurements over a trace pass's points in view, published when the pass is shown, and the levels its
// next pass uses, from the last published set with points (docs/gateware-registers.md "Measurements").
module meas_chan (
    input                    clk,
    input                    rst,
    input                    clr,       // a pass begins; in step with the points, never with one
    input                    v,         // a point of this channel
    input      signed [15:0] lo,
    input      signed [15:0] hi,
    input             [15:0] idx,       // its place among the points in view
    input                    pub,       // the pass is shown: at least 5 clocks after its last point
    output            [399:0] words     // the published set, word 0 in bits 15:0
);
    localparam signed [15:0] MAX16 = 16'sh7FFF, MIN16 = -16'sh8000;
    localparam [1:0] UNK = 2'd0, LOW = 2'd1, HIGH = 2'd2;

    // Levels: from the last published MAX and MIN with points, four clocks on
    reg  signed [15:0] lv_max, lv_min, mid, p10, p90;
    reg  signed [17:0] upper, lower;
    reg         [16:0] dif;
    reg         [12:0] q, hy;
    reg         [24:0] dqa, dqb;        // x 205 in adders over two clocks (a multiplier each, else): 192 and 13
    wire        [24:0] dq = dqa + dqb;
    wire        [16:0] lv_sum = {lv_max[15], lv_max} + {lv_min[15], lv_min};
    // S1: compared, squared, summed
    reg                v1, c1, up1, dn1, h90, l10;
    reg  signed [16:0] s1;
    reg  signed [15:0] lo1, hi1;
    reg  signed [31:0] ql1, qh1;
    reg         [15:0] i1;
    // S2: extremes, count, sum; the comparator and the 10-90 % watch, their events for S3
    reg                v2, c2;
    reg  signed [15:0] mx, mn;
    reg         [31:0] n;
    reg  signed [47:0] sum;
    reg         [31:0] sq2;
    reg         [1:0]  cs;
    reg                have_r, have_f, arm_r, arm_f;
    reg         [15:0] last_r, last_f, st_r, st_f, i2;
    reg                e_rise, e_pw, e_nw, e_rt, e_ft;
    reg         [15:0] d_pw, d_nw, d_rt, d_ft;
    // S3: the sums of squares, edges, widths and times
    reg         [47:0] sumsq;
    reg         [15:0] r_cnt, r_first, r_last, pw_cnt, nw_cnt, rt_cnt, ft_cnt;
    reg         [31:0] pw_sum, nw_sum, rt_sum, ft_sum;
    // Published
    reg  signed [15:0] o_mx, o_mn;
    reg  signed [47:0] o_sum;
    reg         [47:0] o_sumsq;
    reg         [31:0] o_n, o_pw_sum, o_nw_sum, o_rt_sum, o_ft_sum;
    reg         [15:0] o_r_cnt, o_r_first, o_r_last, o_pw_cnt, o_nw_cnt, o_rt_cnt, o_ft_cnt;
    assign words = {o_ft_cnt, o_ft_sum, o_rt_cnt, o_rt_sum, o_nw_cnt, o_nw_sum, o_pw_cnt, o_pw_sum, o_r_last,
                    o_r_first, o_r_cnt, o_n, o_sumsq, o_sum, o_mn, o_mx};
    wire unused = &{1'b0, dq[24:23], dq[10:0], ql1[31], qh1[31], lv_sum[0]};
    initial begin
        {lv_max, lv_min, mid, p10, p90, dif, q, hy, upper, lower, dqa, dqb} = {80'd0, 17'd0, 26'd0, 36'd0, 50'd0};
        {v1, c1, up1, dn1, h90, l10, s1, lo1, hi1, ql1, qh1, i1} = {6'd0, 17'd0, 32'd0, 64'd0, 16'd0};
        {v2, c2, mx, mn, n, sum, sq2, cs} = {2'b00, MIN16, MAX16, 32'd0, 48'd0, 32'd0, UNK};
        {have_r, have_f, arm_r, arm_f, last_r, last_f, st_r, st_f, i2} = {4'd0, 80'd0};
        {e_rise, e_pw, e_nw, e_rt, e_ft, d_pw, d_nw, d_rt, d_ft} = {5'd0, 64'd0};
        {sumsq, r_cnt, r_first, r_last, pw_cnt, nw_cnt, rt_cnt, ft_cnt} = {48'd0, 112'd0};
        {pw_sum, nw_sum, rt_sum, ft_sum} = 128'd0;
        {o_mx, o_mn, o_sum, o_sumsq, o_n, o_pw_sum, o_nw_sum, o_rt_sum, o_ft_sum} = {32'd0, 96'd0, 160'd0};
        {o_r_cnt, o_r_first, o_r_last, o_pw_cnt, o_nw_cnt, o_rt_cnt, o_ft_cnt} = 112'd0;
    end
    function [15:0] inc(input [15:0] c);        // a count that stops at FFFF
        inc = c + {15'd0, c != 16'hFFFF};
    endfunction
    always @(posedge clk) begin
        // Levels: mid = (MAX + MIN) / 2, hysteresis the larger of 1/8 the range and 256, 10 % at 205 / 2048
        dif <= {lv_max[15], lv_max} - {lv_min[15], lv_min};
        mid <= lv_sum[16:1];
        hy  <= dif[16:11] == 6'd0 ? 13'd256 : dif[15:3];
        dqa <= {dif, 7'd0} + {1'b0, dif, 6'd0};
        dqb <= {4'd0, dif, 3'd0} + {5'd0, dif, 2'd0} + {7'd0, dif};
        q   <= dq[23:11];
        upper <= {{2{mid[15]}}, mid} + {5'd0, hy};
        lower <= {{2{mid[15]}}, mid} - {5'd0, hy};
        p10 <= lv_min + {3'd0, q};
        p90 <= lv_max - {3'd0, q};
        // S1
        {v1, c1, i1, lo1, hi1} <= {v, clr, idx, lo, hi};
        up1 <= $signed({{2{hi[15]}}, hi}) >= upper;
        dn1 <= $signed({{2{lo[15]}}, lo}) <= lower;
        h90 <= hi >= p90;
        l10 <= lo <= p10;
        s1  <= {lo[15], lo} + {hi[15], hi};
        ql1 <= lo * lo;
        qh1 <= hi * hi;
        // S2
        {v2, c2, i2} <= {v1, c1, i1};
        {e_rise, e_pw, e_nw, e_rt, e_ft} <= 5'd0;
        sq2 <= {1'b0, ql1[30:0]} + {1'b0, qh1[30:0]};
        if (v1) begin
            if (hi1 > mx) mx <= hi1;
            if (lo1 < mn) mn <= lo1;
            n   <= n + 32'd1;
            sum <= sum + {{31{s1[16]}}, s1};
            // a rise when high passes the upper level, a fall when low passes the lower; unknown until either
            if (cs == HIGH && dn1) begin
                {cs, last_f, have_f} <= {LOW, i1, 1'b1};
                {e_pw, d_pw} <= {have_r, i1 - last_r};
            end else if (cs == LOW && up1) begin
                {cs, last_r, have_r, e_rise} <= {HIGH, i1, 2'b11};
                {e_nw, d_nw} <= {have_f, i1 - last_f};
            end else if (cs == UNK) begin
                cs <= dn1 ? LOW : up1 ? HIGH : UNK;
            end
            // a rise time ends at high >= 90 %, then one starts again at low <= 10 % (the last such point counts)
            if (arm_r && h90) {e_rt, d_rt, arm_r} <= {1'b1, i1 - st_r, 1'b0};
            if (l10) {arm_r, st_r} <= {1'b1, i1};
            if (arm_f && l10) {e_ft, d_ft, arm_f} <= {1'b1, i1 - st_f, 1'b0};
            if (h90) {arm_f, st_f} <= {1'b1, i1};
        end
        if (c1) begin
            {mx, mn, n, sum} <= {MIN16, MAX16, 32'd0, 48'd0};
            {cs, have_r, have_f, arm_r, arm_f} <= {UNK, 4'd0};
        end
        // S3
        if (v2) sumsq <= sumsq + {16'd0, sq2};
        if (e_rise) begin
            r_cnt <= inc(r_cnt);
            if (r_cnt == 16'd0) r_first <= i2;
            r_last <= i2;
        end
        if (e_pw) {pw_sum, pw_cnt} <= {pw_sum + {16'd0, d_pw}, inc(pw_cnt)};
        if (e_nw) {nw_sum, nw_cnt} <= {nw_sum + {16'd0, d_nw}, inc(nw_cnt)};
        if (e_rt) {rt_sum, rt_cnt} <= {rt_sum + {16'd0, d_rt}, inc(rt_cnt)};
        if (e_ft) {ft_sum, ft_cnt} <= {ft_sum + {16'd0, d_ft}, inc(ft_cnt)};
        if (c2) begin
            {sumsq, r_cnt, r_first, r_last, pw_cnt, nw_cnt, rt_cnt, ft_cnt} <= 160'd0;
            {pw_sum, nw_sum, rt_sum, ft_sum} <= 128'd0;
        end
        // Publish
        if (pub) begin
            {o_mx, o_mn, o_sum, o_sumsq, o_n} <= {mx, mn, sum, sumsq, n};
            {o_r_cnt, o_r_first, o_r_last} <= {r_cnt, r_first, r_last};
            {o_pw_sum, o_pw_cnt, o_nw_sum, o_nw_cnt} <= {pw_sum, pw_cnt, nw_sum, nw_cnt};
            {o_rt_sum, o_rt_cnt, o_ft_sum, o_ft_cnt} <= {rt_sum, rt_cnt, ft_sum, ft_cnt};
            if (n != 32'd0) {lv_max, lv_min} <= {mx, mn};
        end
        if (rst) begin
            {v1, c1, v2, c2, e_rise, e_pw, e_nw, e_rt, e_ft} <= 9'd0;
            {lv_max, lv_min} <= 32'd0;
            {o_mx, o_mn, o_sum, o_sumsq, o_n, o_pw_sum, o_nw_sum, o_rt_sum, o_ft_sum} <= {32'd0, 96'd0, 160'd0};
            {o_r_cnt, o_r_first, o_r_last, o_pw_cnt, o_nw_cnt, o_rt_cnt, o_ft_cnt} <= 112'd0;
        end
    end
endmodule
