// trigger.v's counterpart for the HDS2202S (docs/gateware-registers.md "Triggers"): one lane, never two interleaved. The
// kinds watch one sample a clock, the oldest of its eight; with eight, plain edges all of them (trig_edge8.v), and the
// trigger's place is told among them (trig_fine.v). fire comes 5 clocks after its sample; back 10 clocks after accept.
module ls_trigger (
    input                   clk,
    input                   clear,      // forget what the signal did before
    input             [1:0] edge_sel,
    input                   src,        // the lane to watch
    input                   gen_src,    // watch gen_high instead, as a signal of 64 and -64
    input                   gen_high,
    input             [2:0] kind,
    input             [1:0] cond,
    input             [4:0] ac,         // 0: DC; else the AC coupling's shift, 1-24
    input signed      [7:0] level,
    input signed      [7:0] level2,
    input             [7:0] hyst,       // 0 counts as 1
    input            [31:0] t1,
    input            [31:0] t2,
    input            [31:0] hold,
    input            [15:0] count,
    input signed      [7:0] s_a,
    input signed      [7:0] s_b,
    input                   eight,      // look at all eight samples of a clock (1 GSa/s)
    input            [63:0] w_1,        // the watched lane's, a clock after s_a; in fire's clock those of its clock, and
    input            [63:0] w_5,        // of the clock before
    input            [63:0] w_6,
    output                  fine_busy,
    output                  fine_done,  // one clock: fine is the last trigger's
    output signed    [11:0] fine,       // its place past the clock's first sample, 1/256 sample
    output reg              fire,
    input                   accept,
    output reg        [7:0] back,
    output                  busy
);
    // 1: the lane
    reg signed [7:0] a1, in;
    always @(posedge clk) begin
        a1 <= gen_src ? {!gen_high, 7'h40} : src ? s_b : s_a;
        in <= src ? s_b : s_a;              // the filter's input, formed at a1's clock for timing
    end

    // 2: AC coupling, minus a running mean kept with 24 bits of fraction; its step uses the last clock's distance. From
    // a start the step is 1/2, and halves each time the samples since double, until it is 2^-AC
    reg signed [33:0] acc, d;
    reg        [24:0] age, pm1;                 // samples since the start; when age reaches pm1, the step halves
    reg        [4:0]  g, gc;                   // gc: g + 1, at most 24
    reg        [1:0]  she, she_h;              // she_n's low bits, a clock on, for d's low half and its high one: 0 at a clear,
                                               // where it is all the same, so that they stay two (timing)
    reg signed [7:0]  ya;
    wire signed [33:0] in_hi = {{2{in[7]}}, in, 24'd0};
    wire signed [9:0] mean = acc[33:24];
    // d is kept shifted by she's top bits, from the value she takes with it: one shift is split over two clocks
    wire        [4:0] she_n = gc > ac ? ac : gc;    // the step's shift, AC 25-31 as 24. At a clear d is 0 whatever it is
    wire signed [33:0] d_n = in_hi - acc;
    wire signed [33:0] d_h = d >>> she_h, d_l = d >>> she, d_s = {d_h[33:17], d_l[16:0]};
    wire unused_d = &{1'b0, d_h[16:0], d_l[33:17]};
    function signed [7:0] clip(input signed [10:0] x);
        clip = x > 11'sd127 ? 8'sd127 : x < -11'sd128 ? -8'sd128 : x[7:0];
    endfunction
    always @(posedge clk) begin
        d   <= d_n >>> {she_n[4:2], 2'd0};
        acc <= acc + d_s;
        she <= she_n[1:0];
        she_h <= clear ? 2'd0 : she_n[1:0];
        if (age != 25'h1FFFFFF) age <= age + 25'd1;
        if (age == pm1 && g != 5'd24) begin
            pm1 <= {pm1[23:0], 1'b1};
            g   <= g + 5'd1;
            gc  <= g == 5'd23 ? 5'd24 : g + 5'd2;
        end
        ya  <= ac == 5'd0 ? a1 : clip({{3{a1[7]}}, a1} - {mean[9], mean});
        if (clear) begin
            acc <= in_hi;
            d   <= 34'sd0;
            age <= 25'd1;
            pm1 <= 25'd1;
            g   <= 5'd0;
            gc  <= 5'd1;
        end
    end

    // 3: comparisons with both levels; limits past the ADC's range can't be reached
    wire signed [9:0] gap = hyst == 8'd0 ? 10'sd1 : $signed({2'b00, hyst});
    wire signed [9:0] l1 = {{2{level[7]}}, level}, l2 = {{2{level2[7]}}, level2};
    reg signed  [9:0] lo1, hi1, lo2, hi2;
    reg signed  [7:0] ya3;
    reg [3:0] ca1, ca2;           // {>= level, <= level, at or below its low limit, at or above its high one}
    function [3:0] compare(input signed [7:0] y, input signed [9:0] l, input signed [9:0] lo, input signed [9:0] hi);
        reg signed [9:0] x;
        begin
            x = $signed({{2{y[7]}}, y});
            compare = {x >= l, x <= l, x <= lo, x >= hi};
        end
    endfunction
    always @(posedge clk) begin
        lo1 <= l1 - gap;
        hi1 <= l1 + gap;
        lo2 <= l2 - gap;
        hi2 <= l2 + gap;
        ya3 <= ya;
        ca1 <= compare(ya, l1, lo1, hi1);
        ca2 <= compare(ya, l2, lo2, hi2);
    end

    // 4: crossings. up: was far enough below, so the next crossing upwards counts; dn the same downwards
    reg  up1, dn1, up2, dn2;
    function [5:0] order(input u, input r1, input f1, input r2, input f2);
        order = u ? {r1, f1, r2, f2, r1, f1} : {r1, f1, r1, f1, r2, f2};
    endfunction
    wire up1a = ca1[1] || (up1 && !ca1[3]), dn1a = ca1[0] || (dn1 && !ca1[2]);
    wire up2a = ca2[1] || (up2 && !ca2[3]), dn2a = ca2[0] || (dn2 && !ca2[2]);
    reg        upper2;
    // {rise 1, fall 1, rise upper, fall upper, rise lower, fall lower} at the sample: registered in the sequencer
    wire       u2 = upper2;                 // level 2 is the upper one: they change clocks before the end of clear
    wire       rise8, fall8, down8;
    wire [2:0] lane8;
    reg        edge8;                       // the plain edge, on every sample; the settings come 8 clocks before the end of clear
    initial edge8 = 1'b0;
    always @(posedge clk) edge8 <= eight && kind == 3'd0 && ac == 5'd0 && !gen_src;
    trig_edge8 all8 (.clk(clk), .clear(clear), .s(w_1), .level(level), .lo(lo1), .hi(hi1), .rok(edge_sel != 2'd1),
                     .fok(edge_sel != 2'd0), .rise(rise8), .fall(fall8), .lane(lane8), .down(down8));
    wire [5:0] ea_n = edge8 ? {rise8, fall8, 4'd0} :                                            // but none at a clear
                      order(u2, up1 && ca1[3], dn1 && ca1[2], up2 && ca2[3], dn2 && ca2[2]);
    reg signed [7:0] ya4, p4;         // p4: the sample before ya4
    always @(posedge clk) begin
        up1 <= !clear && up1a;
        dn1 <= !clear && dn1a;
        up2 <= !clear && up2a;
        dn2 <= !clear && dn2a;
        ya4 <= ya3;
        p4  <= ya4;
    end

    // 5: the sequencer. el and elh count samples from the mark and the hold's mark to this one; what they reach is found a
    // clock ahead, so only the steps lie between one clock's flags and the next's. trig_step.v's sample b never has one
    localparam [31:0] FAR = 32'hFFFF_FFFF;
    reg  [31:0] elr, elhr;                          // as el and elh, before last clock's marks
    reg         ma_r, fa_r;                         // last clock's mark and hold mark
    reg  [31:0] t1i, t2i, hi_;                      // T - 1, at least 0
    reg         le1, le2, leh;                      // T at most 1
    reg  [2:0]  ga;                                 // {T1, T2, HOLD} reached
    reg  [4:0]  st;
    reg  [15:0] c, nm1, nm2;
    reg         z1, z2, n1, n2;
    reg  [15:0] cn;                                 // N, 0 counting as 1
    reg  [2:0]  f, f_one, f_top, f_clr;             // c == {cn, nm1, nm2}, now; for c 1, FFFF, at a clear
    reg  [15:0] p1n, p1a, p1b;                      // cn, nm1, nm2 less 1: c + 1 equals them
    initial begin                                   // every register starts at 0, as TD would not otherwise
        {a1, in, acc, d, age, pm1, g, she, she_h, ya} = 151'd0;
        gc = 5'd1;
        {lo1, hi1, lo2, hi2, ya3, ca1, ca2, up1, dn1, up2, dn2, ya4, p4} = 76'd0;
        {t1i, t2i, hi_, le1, le2, leh, nm1, nm2, z1, z2, upper2, n1, n2, cn} = 152'd0;
        {f, f_one, f_top, f_clr, p1n, p1a, p1b} = 60'd0;
    end
    wire [4:0]  st_a, st_b;
    wire        cand_a, cand_b, mk_a, mk_b, edge_a, idle_a, edge_b, idle_b;
    wire        t1_0 = t1 == 32'd0, t1_1 = t1 <= 32'd1;
    wire [1:0]  lev_a, lev_b;
    wire        unused_b = &{1'b0, st_b, cand_b, mk_b, edge_b, idle_b, lev_b};
    initial begin
        elr = FAR;
        elhr = FAR;
        {ma_r, fa_r} = 2'd0;
        ga = 3'h7;
        st = 5'd0;
        c = 16'd0;
    end
    always @(posedge clk) begin
        t1i <= t1_0 ? 32'd0 : t1 - 32'd1;
        t2i <= t2 == 32'd0 ? 32'd0 : t2 - 32'd1;
        hi_ <= hold == 32'd0 ? 32'd0 : hold - 32'd1;
        {le1, le2, leh} <= {t1_1, t2 <= 32'd1, hold <= 32'd1};
        {z1, z2} <= {t1_0, t2 == 32'd0};
        upper2 <= level2 > level;
        n1  <= count <= 16'd1;
        cn  <= count == 16'd0 ? 16'd1 : count;
        n2  <= count == 16'd2;
        nm1 <= count - 16'd1;
        nm2 <= count - 16'd2;
        {p1n, p1a, p1b} <= {cn - 16'd1, nm1 - 16'd1, nm2 - 16'd1};
        f_one <= {cn == 16'd1, nm1 == 16'd1, nm2 == 16'd1};
        f_top <= {cn == 16'hFFFF, nm1 == 16'hFFFF, nm2 == 16'hFFFF};
        f_clr <= z1 ? {1'b1, cn == nm1, cn == nm2} : f_top;
    end
    reg  [2:0]  kind_q;                         // its own, beside it: the settings come clocks before the end of clear
    initial kind_q = 3'd0;
    always @(posedge clk) kind_q <= kind;
    trig_step seq (.clk(clk), .clear(clear), .ea_n(ea_n), .eb_n(6'd0), .rok_n(edge_sel != 2'd1),
                   .fok_n(edge_sel != 2'd0), .z1_n(t1_0), .o1_n(t1_1), .kind(kind_q), .cond(cond), .ga(ga[2:1]),
                   .gb(2'b00), .f(f), .n1(n1), .n2(n2), .z1(z1), .z2(z2), .o1(le1), .o2(le2), .st(st),
                   .st_a(st_a), .st_b(st_b), .cand_a(cand_a), .cand_b(cand_b), .mk_a(mk_a), .mk_b(mk_b),
                   .edge_a(edge_a), .idle_a(idle_a), .edge_b(edge_b), .idle_b(idle_b), .lev_a(lev_a), .lev_b(lev_b));
    wire [31:0] el = ma_r ? 32'd1 : elr, elh = fa_r ? 32'd1 : elhr;
    // full, without the adder's chain: only elr and elhr can be near FAR (timing, 2026-12-18)
    wire        el_sat = !ma_r && &elr, elh_sat = !fa_r && &elhr;
    // Near FFFF is a clock late: up from below it takes c longer than that to the end, and what c starts again from ends in 0 to 2
    reg         c_top;
    initial c_top = 1'b0;
    always @(posedge clk) c_top <= &c[15:3];
    wire        c1_o = c_top && &c[2:0];
    wire [15:0] c1s = c1_o ? 16'hFFFF : c + 16'd1;
    wire [2:0]  f1s = c1_o ? f_top : {c == p1n, c == p1a, c == p1b};    // f for c1s
    wire        fire_a = cand_a && ga[0];           // holdoff, last
    // the time so far against each: with last clock's mark in it against the settings alone, known ahead, so the marks come last
    reg  [2:0]  one_ge;
    initial one_ge = 3'd0;
    always @(posedge clk) one_ge <= {t1i <= 32'd1, t2i <= 32'd1, hi_ <= 32'd1};
    wire [1:0]  el_ge = ma_r ? one_ge[2:1] : {elr >= t1i, elr >= t2i};
    wire        h_ge = fa_r ? one_ge[0] : elhr >= hi_;

    reg signed [7:0] prev, cur;
    reg        [1:0] lv;                     // the level that fired; at, the level, follows it combinationally
    wire signed [7:0] at = lv == 2'd0 ? level : lv == 2'd1 ? (upper2 ? level2 : level) :
                           lv == 2'd2 ? (upper2 ? level : level2) : 8'sd0;
    reg              frac;
    always @(posedge clk) begin
        st   <= st_a;
        elr  <= el_sat ? FAR : el + 32'd1;
        elhr <= elh_sat ? FAR : elh + 32'd1;
        {ma_r, fa_r} <= {mk_a, fire_a};
        ga   <= {mk_a ? {le1, le2} : el_ge, fire_a ? leh : h_ge};
        c    <= !edge_a ? c : idle_a ? 16'd1 : c1s;
        f    <= !edge_a ? f : idle_a ? f_one : f1s;
        fire <= !clear && fire_a;
        prev <= p4;
        cur  <= ya4;
        lv   <= lev_a;
        frac <= lev_a != 2'd3;
        if (clear) begin            // as if a crossing had just been seen: the Nth edge's T1 counts from the start
            st   <= 5'd1;
            c    <= z1 ? cn : 16'hFFFF;
            f    <= f_clr;
            elr  <= FAR;
            elhr <= FAR;
            {ma_r, fa_r} <= 2'b10;
            ga   <= {le1, le2, 1'b1};
        end
    end

    // back = 256 x (cur - at) / (cur - prev), by long division; the first is always the smaller
    reg  [3:0] bits;
    reg  [7:0] num;
    initial {back, bits} = 12'd0;              // FRAC reads 0 before the first start
    reg  [8:0] den;
    wire       down = cur < prev;
    wire [8:0] over = down ? {at[7], at} - {cur[7], cur} : {cur[7], cur} - {at[7], at};
    wire [8:0] step = down ? {prev[7], prev} - {cur[7], cur} : {cur[7], cur} - {prev[7], prev};
    wire [9:0] dif = {1'b0, num, 1'b0} - {1'b0, den};     // one subtraction: its borrow is the bit (timing)
    wire       one = !dif[9];
    wire [7:0] rest = one ? dif[7:0] : {num[6:0], 1'b0};
    reg  [7:0] over1;
    reg  [8:0] step1;
    reg        begins, real1;
    initial {fire, prev, cur, lv, frac, num, den, over1, step1, begins, real1} = 56'd0;
    assign busy = begins || bits != 4'd0;
    always @(posedge clk) begin
        over1  <= over[7:0];
        step1  <= step;
        real1  <= fire && frac;
        begins <= accept && !clear;
        if (begins) begin
            num  <= over1;
            den  <= step1;
            bits <= real1 ? 4'd8 : 4'd0;
            back <= 8'd0;
        end else if (bits != 4'd0) begin
            bits <= bits - 4'd1;
            num  <= rest;
            back <= {back[6:0], one};
        end
        if (clear) begin
            bits <= 4'd0;
            back <= 8'd0;
        end
    end
    trig_fine place8 (.clk(clk), .rst(clear), .go(accept && eight && !clear), .real_trg(fire), .level_ok(frac), .gen(gen_src),
                      .wide(edge8), .lane(lane8), .down_w(down8), .prev(prev), .cur(cur), .at(at), .now(w_5), .last(w_6),
                      .busy(fine_busy), .done(fine_done), .place(fine));
    wire unused = &{1'b0, over[8], dif[8]};
endmodule
