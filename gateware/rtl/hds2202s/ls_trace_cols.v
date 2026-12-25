// The traces' columns: at go, the view and the shown record are taken, and 300 entries written into the column store's
// back bank. Positions count record points, 1/256 a point; the step 1/65536 (docs/gateware-registers.md "Traces").
// With sinc trace_sinc's curve takes the points' place: 1,201 values, four a column, so START 0 and a step of 4.
module ls_trace_cols #(
    parameter AW = 15,
    parameter WIDE = 1,                 // 0: no record of 16-bit values: a sample's low byte is 0 all the way
    parameter SINC = 1                  // 0: no curve, sinc does nothing
) (
    input               clk,
    input               rst,
    input               go,             // a frame begins: start a pass, unless one is running
    input               keep,           // a record is shown: without it no pass starts, and one running ends unshown
    input      [AW-1:0] r_mask,         // the shown record's region
    input      [AW-1:0] r_base,
    input               w_begin,        // a capture begins writing this region: a pass whose record is there ends unshown
    input      [AW-1:0] w_mask,
    input      [AW-1:0] w_base,
    input signed [28:0] start,          // the edge before column 0
    input signed [10:0] place,          // added to start in the clock after go: a live record's trigger
    input      [23:0]   step,           // points a column, 8.16; 0 counting as 1
    input               sinc,           // the band-limited curve, where a column is a point or less; never peak, nor wrap
    input      [15:0]   gain_a,         // 8.8: an 8-bit sample times gain_a / 256 is its height in rows
    input      [15:0]   gain_b,
    input signed [15:0] pos_a,          // rows the trace is raised
    input signed [15:0] pos_b,
    input      [AW-1:0] first,          // the record: where its oldest word sits, its words, its format
    input      [AW:0]   len,
    input               wrap,           // roll, the ring written through (len the ring's): its points repeat
    input               one,            // one channel or interleaved: the captured channel's samples only
    input               hires,          // a word is a 16-bit sum
    input               peak,           // a point is a minimum and a maximum
    input               src,            // the captured channel of one, 1 for B
    output reg          req,            // to record_port
    output reg [AW-1:0] addr,
    input               gnt,
    input               val,
    input      [15:0]   rdata,
    output reg          we,             // both channels' entries at once: {top row, bottom row}, FF00 none
    output reg [8:0]    wa,
    output reg [15:0]   wd_a,
    output reg [15:0]   wd_b,
    output reg          busy,
    output reg [AW-1:0] p_mask,         // the region the pass reads, for record_port
    output reg [AW-1:0] p_base,
    output reg          done,           // one clock: the pass is in, the bank may be shown
    output              done_n,         // the same a clock ahead
    output reg          hit,            // a capture writes where this pass reads: the pass ends in the next clock
    output              t_go,           // one clock: a pass begins
    output              t_take,         // a point in view (columns 0-299, in the record): h_* below
    output              t_ea,           // which channels it has, each {low, high}
    output              t_eb,
    output     [15:0]   t_al,
    output     [15:0]   t_ah,
    output     [15:0]   t_bl,
    output     [15:0]   t_bh,
    output              s_we,           // each column's span, both channels: {top byte of the highest, of the lowest},
    output     [8:0]    s_col,          // 807F for none
    output     [15:0]   s_a,
    output     [15:0]   s_b
);
    localparam [8:0] COLS = 9'd300;
    localparam signed [17:0] ROW0 = 18'sd119, TOP = 18'sd20, BOTTOM = 18'sd219;
    localparam signed [15:0] MAX16 = WIDE != 0 ? 16'sh7FFF : 16'sh7F00, MIN16 = -16'sh8000;

    // The view and the record, as taken at go
    reg  signed [36:0] e;               // the right edge of the column the engine works on, 1/65536 point
    reg  [23:0] stp;
    reg  [15:0] g_a, g_b;
    reg  signed [15:0] p_a, p_b;
    reg  [AW-1:0] fst;
    reg  [AW:0] lw;
    reg         f_half, f_two, f_one, f_peak, f_hires, f_src;   // two points a word, two words a point; the format
    reg         f_wrap;                 // no ends: START's point modulo 2^(AW+1), whole rings; read on past the ring
    reg         f_sinc;                 // the engine's points are the curve's values
    reg  [16:0] npts;                   // points the engine sees: the record's, or the curve's
    reg  [16:0] nraw;                   // the record's beside the curve
    wire [16:0] n_rec = SINC != 0 ? nraw : npts;
    reg  [6:1]  prep;                   // one bit a step, from 6 down to 1: a pass begins at 6 with little, as its start comes late (timing)
    reg         steady;                 // busy and past them, a clock on; no word is in before that
    reg  signed [10:0] plus;            // START's place
    reg  signed [20:0] npts_1, npts_2;  // points less one, less two: known as the engine starts
    reg  signed [20:0] kl;              // the first point fetched
    wire [16:0] lw17 = {{(16 - AW){1'b0}}, lw};
    wire [16:0] n_all = f_wrap ? 17'h1FFFF : f_half ? {lw17[15:0], 1'b0} : f_two ? {1'b0, lw17[16:1]} : lw17;
    reg         s_go;                   // the curve starts: at START's place, with the step
    reg  signed [36:0] s_at;
    reg  [23:0] s_stp;
    wire        s_room, s_v, s_ok;      // it takes a point; it has a value, one in the record
    wire signed [15:0] s_qa, s_qb;

    // Fetch: words in order into an 8-word queue, never more asked than it can take
    reg  [15:0] fq [0:7];
    reg  [2:0]  fw, fr;
    reg  [3:0]  fcnt;
    reg  [2:0]  fly;
    reg  [AW:0] left;                   // words still to ask
    wire        push = val && busy;
    wire        pop1, pop2;             // the assembler takes one word, or two
    wire [2:0]  fly_n = fly + {2'd0, gnt} - {2'd0, val};
    wire [AW:0] left_n = left - {{AW{1'b0}}, gnt};

    // Assembler: the head point, each channel's {low, high} as 16-bit values (an 8-bit sample on top)
    reg         hv, hsub;               // a point waits; the byte of a two-point word next
    reg  [16:0] hleft;                  // points still to make
    reg  signed [15:0] h_al, h_ah, h_bl, h_bh;
    reg         h_ea, h_eb;
    wire [15:0] w0 = fq[fr], w1 = fq[fr + 3'd1];
    wire [15:0] lo8 = {w0[7:0], 8'd0}, hi8 = {w0[15:8], 8'd0};
    wire        hpop;                   // the engine takes the head
    // Looked up a clock ahead (timing): the words for a point are in; points are still to make, exactly one is. hleft is
    // set clocks before the first word comes
    reg         can, h_any, h_one;
    wire        load = (f_sinc ? s_room : !hv || hpop) && can && h_any && steady;
    assign pop1 = load && !f_two && (!f_half || hsub || h_one);
    assign pop2 = load && f_two;
    // The curve takes each point as the assembler has it, and its values the head's place: twelve clocks apart, so the
    // engine has always taken the last one (three apart outside the record; curve_watch.v checks it)
    generate if (SINC != 0) begin : with_curve
        wire [15:0] w8 = hsub ? hi8 : lo8;      // one channel's sample
        trace_sinc curve (.clk(clk), .rst(rst), .stop(!busy), .start(s_go), .at(s_at), .step(s_stp), .points(nraw), .from(kl),
                          .room(s_room), .we(load && f_sinc), .a(f_hires ? w0 : f_one ? w8 : lo8),
                          .b(f_hires ? (f_two ? w1 : w0) : f_one ? w8 : hi8), .v(s_v), .ok(s_ok), .qa(s_qa), .qb(s_qb));
    end else begin : no_curve
        wire unused_curve = &{1'b0, sinc, s_go, s_at, s_stp, nraw};
        assign {s_room, s_v, s_ok, s_qa, s_qb} = 35'd0;
    end endgenerate
    // The queue's count with a load in this clock and without: the load comes last (timing)
    wire [1:0]  takes = f_two ? 2'd2 : {1'b0, !f_half || hsub || h_one};
    wire [3:0]  fcnt_s = fcnt + {3'd0, push}, fcnt_l = fcnt_s - {2'd0, takes};
    // Whether the words for a point are in after this clock, with a load in it and without: the load comes last (timing)
    wire        in1 = push || fcnt != 4'd0;
    wire        in2 = fcnt >= 4'd2 || (push && fcnt == 4'd1);
    wire        in4 = fcnt >= 4'd4 || (push && fcnt == 4'd3);
    wire        can_l = f_two ? in4 : !f_half || hsub || h_one ? in2 : in1;
    wire        can_s = f_two ? in2 : in1;

    // Engine: one point into the column, or one column out, a clock
    reg         run, pre;               // pre: the column before column 0, of which only its right edge is used
    reg  [8:0]  col;
    reg  signed [20:0] k;               // the point in c_*
    reg  signed [15:0] c_al, c_ah, c_bl, c_bh;
    reg         c_ok, c_ea, c_eb;
    reg  signed [15:0] m_al, m_ah, m_bl, m_bh;      // the points inside the column: lowest and highest
    reg         m_a, m_b;
    reg         taken;                  // c_* came in the clock before and goes into them now (timing); never in a clock with va
    wire signed [20:0] t = e[36:16];    // the point at or before the edge, and how far past it (1/256)
    wire        [7:0]  f = e[15:8];
    reg  signed [20:0] k1;              // k + 1 (but not where nothing asks, k_neg or k_end), and e + stp: what k and e become
                                        // next, kept beside them
    reg  signed [36:0] en;
    wire signed [20:0] tn = en[36:16];
    wire signed [20:0] n21 = {4'd0, npts};
    wire signed [21:0] tn_d = {tn[20], tn} - {npts_1[20], npts_1};    // below 0: tn < npts_1, by the carry chain (timing)
    wire signed [21:0] k1_d = {k1[20], k1} - {t[20], t}, k_d = {k[20], k} - {tn[20], tn};    // the same: k1 < t, k < tn
    wire        unused_tn = &{1'b0, tn_d[20:0], k1_d[20:0], k_d[20:0]};
    reg         k_neg, k_end;           // k + 1 lies before the record, past it
    reg         kn_0, ke_0;             // the same for a pass's first k, t - 1 (it wraps from the lowest t), a clock ahead (timing)
    reg         kn_t, ke_t;             // e's point t lies before the record; at its last or past it
    reg  [1:0]  kn_1;                   // t's upper and lower half all ones, both at -1, which isn't before the record's -1 (timing)
    reg         need;                   // k < t, decided a clock ahead: k and e never move in the same clock
    reg         f_on;                   // f isn't 0, kept beside e
    wire        hold = f_on && c_ok && !k_end && !hv;    // the edge lies before a point not yet in
    wire        emit = run && !need && !hold;
    wire        kstep = run && need && (k_neg || k_end || hv);
    assign hpop = run && need && !k_neg && !k_end && hv;
    wire signed [20:0] k_to = k_neg ? (t < 21'sd0 ? t : -21'sd1) : k_end ? t : k1;    // where k goes when need
    // before the record it is asked for only once k is -1; past it never again
    wire signed [20:0] k1_to = k_neg ? 21'sd0 : k1 + 21'sd1;
    // k_neg and k_end for k_to, from each choice in parallel: no adder before the compares. k_neg is k < -1, so
    // without it k + 1 is never before the record; without k_end k + 1 is in it, so the next is past it only from the last
    // point but one: an equality
    wire        kn_to = (k_neg || k_end) && kn_t && kn_1 != 2'b11;
    wire        ke_to = k_neg ? (t < 21'sd0 ? ke_t : npts == 17'd0) : k_end ? ke_t : k == npts_2;

    // After the engine: A the column, B differences, C products, I the edge's value, D the span, Q its copy for the
    // multipliers' input registers, E heights, R each column's pen rows, G the pen joined with the two columns before
    reg         va, sa, vb, sb, vc, sc, vi, si, vd, vq, ve, vp, vr;
    reg  signed [15:0] a_al, a_ah, a_bl, a_bh, a_nal, a_nah, a_nbl, a_nbh;
    reg         a_ia, a_ib;
    reg  [7:0]  a_f, b_fa, b_fb;        // B's one for each channel, 0 without its edge value: two registers near two pairs of multipliers (timing)
    reg  signed [16:0] b_dal, b_dah, b_dbl, b_dbh;
    reg  signed [15:0] b_al, b_ah, b_bl, b_bh, b_xal, b_xah, b_xbl, b_xbh, c_ual, c_uah, c_ubl, c_ubh;
    reg  signed [15:0] c_xal, c_xah, c_xbl, c_xbh;
    reg         b_ia, b_ib, b_xa, b_xb, c_ia, c_ib, c_xa, c_xb;
    reg  signed [25:0] c_ral, c_rah, c_rbl, c_rbh;
    // From B on, a lowest value missing is MAX16 and a highest MIN16, so D compares without its flags
    reg  signed [15:0] i_al, i_ah, i_bl, i_bh;      // the edge's value
    reg         i_ia, i_ib, i_xa, i_xb;
    reg  signed [15:0] z_al, z_ah, z_bl, z_bh;      // the last edge's
    reg  signed [15:0] w_al, w_ah, w_bl, w_bh;      // the inside's and the last edge's together, for D
    wire signed [15:0] zn_al = vi ? i_al : z_al, zn_ah = vi ? i_ah : z_ah;     // z at the next clock
    wire signed [15:0] zn_bl = vi ? i_bl : z_bl, zn_bh = vi ? i_bh : z_bh;
    reg         z_a, z_b;
    reg  signed [15:0] d_al, d_ah, d_bl, d_bh;      // D: the span
    reg         d_a, d_b;
    reg  signed [15:0] q_al, q_ah, q_bl, q_bh;      // Q: the span again, nothing but a multiplier behind it
    reg         q_a, q_b;
    reg  signed [32:0] e_al, e_ah, e_bl, e_bh;      // E: heights, 1/65536 row
    reg         e_a, e_b;
    reg  signed [17:0] s_al, s_ah, s_bl, s_bh;      // P: raised by the position (timing)
    reg         s_ina, s_inb;
    reg  [7:0]  r_ta, r_ba, r_tb, r_bb;             // R: the pen's rows, a row wider within 20-219; FF, 00 for none
    reg         r_a, r_b;
    reg  [7:0]  n_ta, n_ba, n_tb, n_bb, g_ta, g_ba, g_tb, g_bb;     // G: the column before; the two before, joined (j_)
    reg         n_a, n_b, j_a, j_b;
    reg  [8:0]  ocol, dcol;             // the column in G, in D
    // the products' ends no value reaches
    wire        unused = &{1'b0, c_ral[25:24], c_ral[7:0], c_rah[25:24], c_rah[7:0], c_rbl[25:24], c_rbl[7:0],
                           c_rbh[25:24], c_rbh[7:0], e_al[15:0], e_ah[15:0], e_bl[15:0], e_bh[15:0]};
    integer     i;
    initial begin
        {e, stp, g_a, g_b, p_a, p_b, fst, lw} = {37'd0, 88'd0, {(2 * AW + 1){1'b0}}};
        {f_half, f_two, f_one, f_peak, f_hires, f_src, f_wrap, npts, prep, steady, kl} = {7'd0, 17'd0, 7'd0, 21'd0};
        {f_sinc, nraw, s_go, s_at, s_stp} = {18'd0, 62'd0};
        for (i = 0; i < 8; i = i + 1) fq[i] = 16'd0;
        {fw, fr, fcnt, fly, left} = {13'd0, {(AW + 1){1'b0}}};
        {can, h_any, h_one, f_on} = 4'b0000;
        {hv, hsub, hleft, h_al, h_ah, h_bl, h_bh, h_ea, h_eb} = {2'd0, 17'd0, 64'd0, 2'd0};
        {run, pre, col, k, c_al, c_ah, c_bl, c_bh, c_ok, c_ea, c_eb} = {2'd0, 9'd0, 21'd0, 64'd0, 3'd0};
        {k_neg, k_end, need, k1, en, kn_t, ke_t, kn_1, hit} = {3'd0, 21'd1, 37'd0, 5'd0};
        {kn_0, ke_0} = 2'b00;
        {m_al, m_ah, m_bl, m_bh, m_a, m_b, taken} = {64'd0, 3'd0};
        {va, sa, vb, sb, vc, sc, vi, si, vd, vq, ve, vp, vr} = 13'd0;
        {i_al, i_ah, i_bl, i_bh, i_ia, i_ib, i_xa, i_xb} = {64'd0, 4'd0};
        {s_al, s_ah, s_bl, s_bh, s_ina, s_inb, npts_1, npts_2, plus} = 127'd0;
        {r_ta, r_ba, r_tb, r_bb, r_a, r_b} = {32'd0, 2'd0};
        {a_al, a_ah, a_bl, a_bh, a_nal, a_nah, a_nbl, a_nbh} = 128'd0;
        {a_ia, a_ib, a_f, b_fa, b_fb} = {2'd0, 24'd0};
        {b_dal, b_dah, b_dbl, b_dbh, b_al, b_ah, b_bl, b_bh, b_xal, b_xah, b_xbl, b_xbh} = {68'd0, 128'd0};
        {c_ual, c_uah, c_ubl, c_ubh, c_xal, c_xah, c_xbl, c_xbh} = 128'd0;
        {b_ia, b_ib, b_xa, b_xb, c_ia, c_ib, c_xa, c_xb, c_ral, c_rah, c_rbl, c_rbh} = {8'd0, 104'd0};
        {z_al, z_ah, z_bl, z_bh, z_a, z_b, d_al, d_ah, d_bl, d_bh, d_a, d_b} = {64'd0, 2'd0, 64'd0, 2'd0};
        {w_al, w_ah, w_bl, w_bh} = 64'd0;
        {q_al, q_ah, q_bl, q_bh, q_a, q_b, e_al, e_ah, e_bl, e_bh, e_a, e_b} = {64'd0, 2'd0, 132'd0, 2'd0};
        {n_ta, n_ba, n_tb, n_bb, g_ta, g_ba, g_tb, g_bb} = 64'd0;
        {n_a, n_b, j_a, j_b, ocol, dcol} = {4'd0, 18'd0};
        {req, addr, we, wa, wd_a, wd_b, busy, done} = {1'b0, {AW{1'b0}}, 1'b0, 9'd0, 32'd0, 2'b00};
        {p_mask, p_base} = {{AW{1'b1}}, {AW{1'b0}}};
    end
    // x - y, below 0 where x < y: subtracted, the carry is quicker than a compare's gates (timing)
    function signed [16:0] less(input signed [15:0] x, input signed [15:0] y);
        less = {x[15], x} - {y[15], y};
    endfunction
    function signed [15:0] smin(input signed [15:0] x, input signed [15:0] y);
        smin = less(x, y) < 17'sd0 ? x : y;
    endfunction
    function signed [15:0] smax(input signed [15:0] x, input signed [15:0] y);
        smax = less(x, y) < 17'sd0 ? y : x;
    endfunction
    function signed [8:0] uless(input [7:0] x, input [7:0] y);
        uless = {1'b0, x} - {1'b0, y};
    endfunction
    function [7:0] umin(input [7:0] x, input [7:0] y);
        umin = uless(y, x) < 9'sd0 ? y : x;
    endfunction
    function [7:0] umax(input [7:0] x, input [7:0] y);
        umax = uless(x, y) < 9'sd0 ? y : x;
    endfunction
    // The pen's rows from position p and height h: row 119 - p - h a row higher (up) or lower (down), within 20-219
    // as if clipped to 19-220 first. With s = p + h: row <= 20 is s >= 99, row > 220 is s < -101, and so on
    function signed [17:0] raised(input signed [15:0] p, input signed [16:0] h);
        raised = {{2{p[15]}}, p} + {h[16], h};
    endfunction
    function [7:0] up(input signed [17:0] s);
        up = s >= ROW0 - TOP ? 8'd20 : s < ROW0 - BOTTOM - 18'sd1 ? 8'd219 : 8'd118 - s[7:0];
    endfunction
    function [7:0] down(input signed [17:0] s);
        down = s <= ROW0 - BOTTOM ? 8'd219 : s > ROW0 - TOP + 18'sd1 ? 8'd20 : 8'd120 - s[7:0];
    endfunction
    wire        begin_pass = go && !busy && keep && fly == 3'd0;
    assign t_go = begin_pass;
    assign done_n = we && wa == COLS - 9'd1 && busy;
    assign t_take = hpop && !pre;
    assign {t_ea, t_eb, t_al, t_ah, t_bl, t_bh} = {h_ea, h_eb, h_al, h_ah, h_bl, h_bh};
    assign s_we = vd && busy && !prep[6];       // in a pass's first clock what a cancelled one left still comes by
    assign s_col = dcol;
    assign s_a = d_a ? {d_ah[15:8], d_al[15:8]} : 16'h807F;
    assign s_b = d_b ? {d_bh[15:8], d_bl[15:8]} : 16'h807F;

    always @(posedge clk) begin
        done <= 1'b0;
        // Fetch
        if (push) begin
            fq[fw] <= rdata;
            fw <= fw + 3'd1;
        end
        if (gnt) addr <= addr + 1'b1;
        fcnt <= load ? fcnt_l : fcnt_s;
        can  <= load ? can_l : can_s;
        {h_any, h_one} <= load ? {!h_one, hleft == 17'd2} : {hleft != 17'd0, hleft == 17'd1};
        fly  <= fly_n;
        left <= left_n;
        // from this clock's counts: with this clock's grant and the next, at most 8 words are queued or on the way. Six are what
        // a word a clock takes: five on the way, one in the queue
        steady <= busy && prep == 6'd0;
        req  <= busy && steady && (f_wrap || left_n != {(AW + 1){1'b0}}) && {1'b0, fcnt} + {2'd0, fly} < 5'd7;
        if (pop1) fr <= fr + 3'd1;
        if (pop2) fr <= fr + 3'd2;
        // Assembler
        if (hpop) hv <= 1'b0;
        if (s_v) begin                          // the curve's
            hv <= 1'b1;
            {h_al, h_ah, h_bl, h_bh} <= {s_qa, s_qa, s_qb, s_qb};
            {h_ea, h_eb} <= {s_ok && !(f_one && f_src), s_ok && !(f_one && !f_src)};
        end
        if (load) begin
            hsub  <= f_half && !hsub;
            hleft <= hleft - 17'd1;
        end
        if (load && !f_sinc) begin
            hv <= 1'b1;
            if (f_two) begin                    // peak: {B min, A min}, {B max, A max}; high resolution: A, B
                {h_al, h_bl} <= f_peak || WIDE == 0 ? {lo8, hi8} : {w0, w1};
                {h_ah, h_bh} <= f_peak || WIDE == 0 ? {w1[7:0], 8'd0, w1[15:8], 8'd0} : {w0, w1};
                {h_ea, h_eb} <= 2'b11;
            end else if (f_one) begin           // peak: {max, min}; high resolution: the sum; else two samples
                {h_al, h_ah} <= f_peak ? {lo8, hi8} : WIDE != 0 && f_hires ? {w0, w0} : hsub ? {hi8, hi8} : {lo8, lo8};
                {h_bl, h_bh} <= f_peak ? {lo8, hi8} : WIDE != 0 && f_hires ? {w0, w0} : hsub ? {hi8, hi8} : {lo8, lo8};
                {h_ea, h_eb} <= {!f_src, f_src};
            end else begin                      // two channels: B, A
                {h_al, h_ah, h_bl, h_bh} <= {lo8, lo8, hi8, hi8};
                {h_ea, h_eb} <= 2'b11;
            end
        end
        // Engine; need follows whichever of k and e moves
        if (kstep) begin
            k     <= k_to;
            k1    <= k1_to;
            k_neg <= kn_to;
            k_end <= ke_to;
        end
        if (kstep) need <= k_neg ? !t[20] : !k_end && k1_d[21];
        else if (emit) need <= k_d[21];
        if (run && need) begin
            if (k_neg || k_end) begin           // outside the record: no points, straight to the edge (or to -1)
                c_ok <= 1'b0;
            end else if (hv)
                {c_al, c_ah, c_bl, c_bh, c_ok, c_ea, c_eb} <= {h_al, h_ah, h_bl, h_bh, 1'b1, h_ea, h_eb};
        end
        taken <= hpop;
        if (va) {m_a, m_b} <= 2'b00;            // the column's, which B takes in this clock
        if (taken) begin
            if (c_ea) {m_al, m_ah, m_a} <= m_a ? {smin(m_al, c_al), smax(m_ah, c_ah), 1'b1} : {c_al, c_ah, 1'b1};
            if (c_eb) {m_bl, m_bh, m_b} <= m_b ? {smin(m_bl, c_bl), smax(m_bh, c_bh), 1'b1} : {c_bl, c_bh, 1'b1};
        end
        // A: the column out; the edge's value is the point at it, or between it and the next
        // Taken in every clock, va says when they are a column's: emit comes late and has enough to steer (timing)
        va <= emit;
        sa <= pre;
        {a_al, a_ah, a_bl, a_bh} <= {c_al, c_ah, c_bl, c_bh};
        {a_nal, a_nah, a_nbl, a_nbh} <= {h_al, h_ah, h_bl, h_bh};
        a_f  <= f;
        a_ia <= c_ok && c_ea && (!f_on || !k_end);
        a_ib <= c_ok && c_eb && (!f_on || !k_end);
        f_on <= emit ? en[15:8] != 8'd0 : f != 8'd0;
        if (emit) begin
            e   <= en;
            pre <= 1'b0;
            if (!pre) col <= col + 9'd1;
            if (!pre && col == COLS - 9'd1) run <= 1'b0;
        end
        {kn_t, ke_t} <= emit ? {tn[20], !tn_d[21]} : {t[20], t >= npts_1};
        kn_1 <= emit ? {&tn[19:10], &tn[9:0]} : {&t[19:10], &t[9:0]};
        if (prep[2]) en <= e;                  // then e + stp from before the first emit on
        else if (emit || prep[1]) en <= en + {13'd0, stp};
        // B: differences to the next point; the points inside, the last of them in since A
        {vb, sb} <= {va, sa};
        b_fa <= a_ia ? a_f : 8'd0;
        b_fb <= a_ib ? a_f : 8'd0;
        {b_dal, b_dah, b_dbl, b_dbh} <= a_f == 8'd0 ? 68'd0 :
            {{a_nal[15], a_nal} - {a_al[15], a_al}, {a_nah[15], a_nah} - {a_ah[15], a_ah},
             {a_nbl[15], a_nbl} - {a_bl[15], a_bl}, {a_nbh[15], a_nbh} - {a_bh[15], a_bh}};
        {b_al, b_ah, b_bl, b_bh, b_ia, b_ib} <= {a_al, a_ah, a_bl, a_bh, a_ia, a_ib};
        {b_xal, b_xah, b_xa} <= m_a ? {m_al, m_ah, 1'b1} : {MAX16, MIN16, 1'b0};
        {b_xbl, b_xbh, b_xb} <= m_b ? {m_bl, m_bh, 1'b1} : {MAX16, MIN16, 1'b0};
        // C: the products; the edge's value is its point plus (next - point) x fraction / 256, rounded down
        {vc, sc} <= {vb, sb};
        c_ral <= b_dal * $signed({1'b0, b_fa});
        c_rah <= b_dah * $signed({1'b0, b_fa});
        c_rbl <= b_dbl * $signed({1'b0, b_fb});
        c_rbh <= b_dbh * $signed({1'b0, b_fb});
        {c_ual, c_uah, c_ubl, c_ubh, c_ia, c_ib} <= {b_al, b_ah, b_bl, b_bh, b_ia, b_ib};
        {c_xal, c_xah, c_xbl, c_xbh, c_xa, c_xb} <= {b_xal, b_xah, b_xbl, b_xbh, b_xa, b_xb};
        // I: the edge's value; the span of the points inside and the last edge's value (z as at D)
        {vi, si} <= {vc, sc};
        {i_al, i_ah} <= c_ia ? {c_ual + c_ral[23:8], c_uah + c_rah[23:8]} : {MAX16, MIN16};
        {i_bl, i_bh} <= c_ib ? {c_ubl + c_rbl[23:8], c_ubh + c_rbh[23:8]} : {MAX16, MIN16};
        {w_al, w_ah} <= {smin(c_xal, zn_al), smax(c_xah, zn_ah)};
        {w_bl, w_bh} <= {smin(c_xbl, zn_bl), smax(c_xbh, zn_bh)};
        {i_ia, i_ib, i_xa, i_xb} <= {c_ia, c_ib, c_xa, c_xb};
        // D: that span and this edge's value
        vd <= vi && !si;
        if (vi) begin
            {z_al, z_ah, z_bl, z_bh, z_a, z_b} <= {i_al, i_ah, i_bl, i_bh, i_ia, i_ib};
            {d_al, d_ah, d_bl, d_bh} <= {smin(w_al, i_al), smax(w_ah, i_ah), smin(w_bl, i_bl), smax(w_bh, i_bh)};
            {d_a, d_b} <= {i_xa || z_a || i_ia, i_xb || z_b || i_ib};
        end
        if (vd) dcol <= dcol + 9'd1;
        // Q, E: heights
        {vq, q_al, q_ah, q_bl, q_bh, q_a, q_b} <= {vd, d_al, d_ah, d_bl, d_bh, d_a, d_b};
        ve <= vq;
        e_al <= q_al * $signed({1'b0, g_a});
        e_ah <= q_ah * $signed({1'b0, g_a});
        e_bl <= q_bl * $signed({1'b0, g_b});
        e_bh <= q_bh * $signed({1'b0, g_b});
        {e_a, e_b} <= {q_a, q_b};
        // P, R: rows, the higher value on top, a row wider each way
        vp <= ve;
        {s_al, s_ah} <= {raised(p_a, e_al[32:16]), raised(p_a, e_ah[32:16])};
        {s_bl, s_bh} <= {raised(p_b, e_bl[32:16]), raised(p_b, e_bh[32:16])};
        {s_ina, s_inb} <= {e_a, e_b};
        vr <= vp;
        r_ta <= s_ina ? up(s_ah) : 8'hFF;
        r_ba <= s_ina ? down(s_al) : 8'h00;
        r_tb <= s_inb ? up(s_bh) : 8'hFF;
        r_bb <= s_inb ? down(s_bl) : 8'h00;
        {r_a, r_b} <= {s_ina, s_inb};
        // G: the pen, three pixels square: entry i is columns i - 2 to i, a row wider each way, in rows 20-219
        we <= vr && busy;
        if (vr) begin
            {n_ta, n_ba, n_a, n_tb, n_bb, n_b} <= {r_ta, r_ba, r_a, r_tb, r_bb, r_b};
            {g_ta, g_ba, j_a} <= {umin(r_ta, n_ta), umax(r_ba, n_ba), r_a || n_a};
            {g_tb, g_bb, j_b} <= {umin(r_tb, n_tb), umax(r_bb, n_bb), r_b || n_b};
            wa   <= ocol;
            ocol <= ocol + 9'd1;
            wd_a <= r_a || j_a ? {umin(r_ta, g_ta), umax(r_ba, g_ba)} : 16'hFF00;
            wd_b <= r_b || j_b ? {umin(r_tb, g_tb), umax(r_bb, g_bb)} : 16'hFF00;
        end
        if (done_n) begin
            busy <= 1'b0;
            done <= 1'b1;
        end
        // Prepare: START's place, then the record's points, the first one wanted and its word
        {npts_1, npts_2} <= {n21 - 21'sd1, n21 - 21'sd2};
        plus <= place;
        kn_0 <= t[20] && t[19:0] != 20'd0;
        ke_0 <= t >= n21 || t == {1'b1, 20'd0};
        prep <= {1'b0, prep[6:2]};
        if (prep[4]) begin
            e[36:8] <= e[36:8] + {{18{plus[10]}}, plus};
        end
        s_go <= prep[3] && f_sinc;
        if (prep[3]) begin                          // in 2 npts_1 comes, then what hangs on it
            // wrapped: points up to 2^17 - 2 (START's below 2^16), so a view up to 65,533 points wide is drawn whole
            if (SINC != 0) nraw <= n_all;
            npts <= n_all;
            kl   <= t < 21'sd0 ? 21'sd0 : t;
            if (f_sinc) begin                       // the view to the curve; the engine's own: point 4c is column c's left edge
                {s_at, s_stp, e, stp} <= {e, stp, 37'd0, 24'h040000};
                npts <= 17'd1201;
                kl   <= t < 21'sd7 ? 21'sd0 : t - 21'sd7;
            end
        end
        if (prep[1]) begin
            run  <= 1'b1;
            k     <= t - 21'sd1;
            k1    <= t;
            need  <= t != {1'b1, 20'd0};       // t - 1 < t, but where t - 1 wraps
            k_neg <= kn_0;
            k_end <= ke_0;
            hsub <= f_half && kl[0];
            if (kl < {4'd0, n_rec}) begin
                addr  <= fst + (f_half ? kl[AW:1] : f_two ? {kl[AW-2:0], 1'b0} : kl[AW-1:0]);
                left  <= lw - (f_half ? kl[AW+1:1] : f_two ? {kl[AW-1:0], 1'b0} : kl[AW:0]);
                hleft <= n_rec - kl[16:0];
            end
        end
        // the capture's first word is 8 clocks after w_begin: what the pass reads in this one is still its record's
        hit <= w_begin && busy && ((w_base ^ p_base) & ~w_mask & ~p_mask) == {AW{1'b0}};
        if (!keep || hit) {req, busy, run, prep} <= 9'd0;
        if (begin_pass) begin
            busy <= 1'b1;
            prep <= 6'b100000;
        end
        if (!busy) begin                // a pass's from its beginning, which comes late: taken in every clock without one (timing)
            {fst, lw, p_mask, p_base} <= {first, len, r_mask, r_base};
            {f_one, f_hires, f_peak, f_src, f_wrap} <= {one, WIDE != 0 && hires, peak, src, wrap};
            f_sinc <= SINC != 0 && sinc && !peak && !wrap && (step[23:16] == 8'd0 || step == 24'h010000);
            f_half <= one && !peak && !(WIDE != 0 && hires);
            f_two  <= !one && (peak || (WIDE != 0 && hires));
        end
        if (prep[6]) begin              // nothing of it moves in the clock before
            {e, stp, g_a, g_b, p_a, p_b} <= {start[28:AW+9] & {(20 - AW){!f_wrap}}, start[AW+8:0], 8'd0,
                                             step == 24'd0 ? 24'h010000 : step, gain_a, gain_b, pos_a, pos_b};
            {pre, col, ocol, dcol, hv, fw, fr, fcnt} <= {1'b1, 27'd0, 1'b0, 10'd0};
            {can, h_any, h_one} <= 3'b000;
            {va, vb, vc, vi, vd, vq, ve, vp, vr, we} <= 10'd0;        // nothing of a cancelled pass written
            left  <= {(AW + 1){1'b0}};
            hleft <= 17'd0;
            {m_a, m_b, z_a, z_b, c_ok, n_a, n_b, j_a, j_b} <= 9'd0;
            {z_al, z_ah, z_bl, z_bh} <= {MAX16, MIN16, MAX16, MIN16};
            {n_ta, n_ba, n_tb, n_bb, g_ta, g_ba, g_tb, g_bb} <= {2{32'hFF00_FF00}};    // none before the first
        end
        if (rst) {req, busy, done, run, prep, steady, va, vb, vc, vi, vd, vq, ve, vp, vr, we} <= 21'd0;
    end
endmodule
