// The trigger engine: two samples per clock (lanes a then b, 4 ns apart, when one channel is interleaved).
// Two levels with hysteresis give crossings; a small sequencer with one shared timer makes every trigger type of them.
// fire is valid FIRE_LATENCY = 5 clocks after the sample on s_a/s_b.
`include "fh_regs.vh"
module trigger (
    input                    clk,
    input                    rst,
    input                    wr,
    input             [7:0]  wa,
    input             [15:0] wd,
    input signed      [7:0]  s_a,
    input signed      [7:0]  s_b,
    input                    ilv,
    input                    armed,      // the edge counter starts from zero on each arming
    output reg               fire,
    output reg               fire_lane,
    input                    accept,     // the capture took this fire: work out its place between two samples
    output reg        [7:0]  frac,
    output                   frac_busy
);
    localparam T_EDGE = 0, T_PULSE = 1, T_RUNT = 2, T_WINDOW = 3, T_SLOPE = 4, T_TIMEOUT = 5, T_LOGIC = 6;
    localparam E_RISE = 2'd0, E_FALL = 2'd1;

    reg [2:0]  kind;
    reg        src;
    reg [1:0]  edge_sel, cond, pattern;
    reg signed [7:0] l1hi, l1lo, l2hi, l2lo;
    reg [31:0] tmin, tmax;
    reg [15:0] nth;
    always @(posedge clk) begin
        if (wr) case (wa)
            `R_TRG_MODE: {pattern, cond, edge_sel, src, kind} <= wd[9:0];
            `R_TRG_L1HI: l1hi <= wd[7:0];
            `R_TRG_L1LO: l1lo <= wd[7:0];
            `R_TRG_L2HI: l2hi <= wd[7:0];
            `R_TRG_L2LO: l2lo <= wd[7:0];
            `R_TRG_TMIN0: tmin[15:0] <= wd;
            `R_TRG_TMIN1: tmin[31:16] <= wd;
            `R_TRG_TMAX0: tmax[15:0] <= wd;
            `R_TRG_TMAX1: tmax[31:16] <= wd;
            `R_TRG_COUNT: nth <= wd;
            default: ;
        endcase
        if (rst) begin
            {pattern, cond, edge_sel, src, kind} <= 10'd0;
            l1hi <= 8'sd0;
            l1lo <= -8'sd12;
            l2hi <= 8'sd0;
            l2lo <= -8'sd12;
            tmin <= 32'd0;
            tmax <= 32'd0;
            nth  <= 16'd1;
        end
    end

    // 1: the source on both lanes (the same sample twice unless interleaved), the other channel for logic triggers
    reg signed [7:0] a1, b1, c1, d1;
    always @(posedge clk) begin
        a1 <= (src && !ilv) ? s_b : s_a;
        b1 <= (src || ilv) ? s_b : s_a;
        if (kind == T_LOGIC) begin
            c1 <= src ? s_a : s_b;
            d1 <= src ? s_a : s_b;
        end else begin
            c1 <= (src && !ilv) ? s_b : s_a;
            d1 <= (src || ilv) ? s_b : s_a;
        end
    end

    // 2: comparators
    reg a1h, a1l, b1h, b1l, a2h, a2l, b2h, b2l;
    reg signed [7:0] a2, b2;
    always @(posedge clk) begin
        a1h <= a1 >= l1hi;
        a1l <= a1 <= l1lo;
        b1h <= b1 >= l1hi;
        b1l <= b1 <= l1lo;
        a2h <= c1 >= l2hi;
        a2l <= c1 <= l2lo;
        b2h <= d1 >= l2hi;
        b2l <= d1 <= l2lo;
        a2  <= a1;
        b2  <= b1;
    end

    // 3: states after each lane, and the crossings between them
    reg st1, st2, inside;
    wire st1a = a1h || (st1 && !a1l);
    wire st1b = b1h || (st1a && !b1l);
    wire st2a = a2h || (st2 && !a2l);
    wire st2b = b2h || (st2a && !b2l);
    reg r1, f1, r2, f2, r1a, f1a, r2a, f2a, win_in, win_out, match;
    reg signed [7:0] b3, pa, ca, pb, cb;  // sample pairs around a crossing in lane a and in lane b
    always @(posedge clk) begin
        st1 <= st1b;
        st2 <= st2b;
        r1a <= !st1 && st1a;
        r1  <= (!st1 && st1a) || (!st1a && st1b);
        f1a <= st1 && !st1a;
        f1  <= (st1 && !st1a) || (st1a && !st1b);
        r2a <= !st2 && st2a;
        r2  <= (!st2 && st2a) || (!st2a && st2b);
        f2a <= st2 && !st2a;
        f2  <= (st2 && !st2a) || (st2a && !st2b);
        inside  <= st1b && !st2b;
        win_in  <= !inside && st1b && !st2b;
        win_out <= inside && !(st1b && !st2b);
        match   <= st1b == pattern[0] && st2b == pattern[1];
        b3 <= b2;
        pa <= b3;                             // the sample before a; without interleave b repeats a
        ca <= a2;
        pb <= a2;
        cb <= b2;
        if (rst) begin
            st1 <= 1'b0;
            st2 <= 1'b0;
            inside <= 1'b0;
            match <= 1'b0;
        end
    end

    // 4: which crossing starts the timer, which one ends it. timer == k when the start was k clocks ago.
    reg        start, stop, stop_first, abort;
    reg        running;
    reg        match_d;
    reg [31:0] timer;
    always @* begin
        start = 1'b0;
        stop = 1'b0;
        stop_first = 1'b0;
        abort = 1'b0;
        case (kind)
            T_PULSE: if (edge_sel != E_FALL) begin
                start = r1;
                stop = f1;
                stop_first = f1a || !r1a;
            end else begin
                start = f1;
                stop = r1;
                stop_first = r1a || !f1a;
            end
            T_SLOPE: if (edge_sel != E_FALL) begin
                start = r1;
                stop = r2;
                abort = f1;
            end else begin
                start = f2;
                stop = f1;
                abort = r2;
            end
            T_EDGE, T_TIMEOUT: start = r1 || f1;
            T_LOGIC: start = match && !match_d;
            default: ;
        endcase
    end
    reg start_q, stop_q, both_q, ge_min, ge_max, gt_min, gt_max, run_q;
    reg r1q, f1q, r1aq, f1aq, r2q, f2q, in_q, out_q, match_q, st1_q;
    reg signed [7:0] paq, caq, pbq, cbq;
    always @(posedge clk) begin
        match_d <= match;
        if (start) timer <= 32'd1;
        else if (!(&timer)) timer <= timer + 32'd1;
        if (start && !(stop && !stop_first)) running <= 1'b1;
        else if (stop || abort) running <= 1'b0;
        start_q <= start;
        stop_q  <= stop && (running || (start && !stop_first));
        both_q  <= start && stop && !stop_first && !(running && kind == T_PULSE);  // inside one clock: width 0
        run_q   <= running;
        ge_min  <= timer >= tmin;
        ge_max  <= timer >= tmax;
        gt_min  <= timer > tmin;
        gt_max  <= timer > tmax;
        {r1q, f1q, r1aq, f1aq, r2q, f2q} <= {r1, f1, r1a, f1a, r2, f2};
        {in_q, out_q, match_q, st1_q} <= {win_in, win_out, match, st1};
        paq <= pa;
        caq <= ca;
        pbq <= pb;
        cbq <= cb;
        if (rst) begin
            timer <= 32'd0;
            running <= 1'b0;
            start_q <= 1'b0;
            stop_q <= 1'b0;
            match_d <= 1'b0;
        end
    end

    // 5: the decision
    wire t_ok = both_q ? (cond == 2'd0 || (cond == 2'd2 && tmin == 32'd0) || (cond == 2'd3 && tmin != 32'd0)) :
                cond == 2'd0 ? !ge_max : cond == 2'd1 ? gt_min : cond == 2'd2 ? (ge_min && !gt_max) :
                (!ge_min || gt_max);
    wire edge_hit = edge_sel == E_RISE ? r1q : edge_sel == E_FALL ? f1q : (r1q || f1q);
    reg  [15:0] count;
    reg  counting, pend, once;
    wire idle_gate = tmax != 32'd0;              // Nth edge after an idle time of tmax
    wire gap = idle_gate && ge_max;              // the edge now in stage 5 came after that long a gap
    wire [15:0] count_now = gap ? 16'd0 : count;
    wire nth_ok = (counting || !idle_gate || gap) && count_now + 16'd1 >= nth;
    reg  hit;
    always @* begin
        hit = 1'b0;
        case (kind)
            T_EDGE:    hit = edge_hit && nth_ok;
            T_PULSE:   hit = stop_q && t_ok;
            T_RUNT:    hit = edge_sel != E_FALL ? (f1q && pend && !r2q) : (r2q && pend && !f1q);
            T_WINDOW:  hit = edge_sel == E_RISE ? in_q : edge_sel == E_FALL ? out_q : (in_q || out_q);
            T_SLOPE:   hit = stop_q && t_ok;
            T_TIMEOUT: hit = ge_max && !once && !start_q && (edge_sel == 2'd2 || st1_q == (edge_sel == E_RISE));
            T_LOGIC:   hit = match_q && !once && (start_q ? tmin <= 32'd1 : ge_min);
            default: ;
        endcase
    end
    // The lane of the crossing that fired: a when a crossing of that direction happened there
    wire use_fall = kind == T_EDGE ? (edge_sel == E_FALL || (edge_sel != E_RISE && !r1q)) :
                    (kind == T_PULSE || kind == T_RUNT) ? edge_sel != E_FALL : edge_sel == E_FALL;
    wire in_a = !ilv || (use_fall ? f1aq : r1aq);
    reg signed [8:0] num, den;
    reg interp;
    always @(posedge clk) begin
        fire <= hit;
        fire_lane <= ilv && !in_a && (kind == T_EDGE || kind == T_PULSE);
        interp <= kind == T_EDGE || kind == T_PULSE;
        if (use_fall) begin
            num <= in_a ? paq - l1lo : pbq - l1lo;
            den <= in_a ? paq - caq : pbq - cbq;
        end else begin
            num <= in_a ? l1hi - paq : l1hi - pbq;
            den <= in_a ? caq - paq : cbq - pbq;
        end
        if (!armed) begin
            count <= 16'd0;
            counting <= 1'b0;
        end else if (edge_hit && kind == T_EDGE) begin
            count <= nth_ok ? 16'd0 : count_now + 16'd1;
            counting <= (counting || gap) && !nth_ok;
        end
        if (edge_sel != E_FALL) pend <= r2q ? 1'b0 : r1q ? 1'b1 : f1q ? 1'b0 : pend;
        else pend <= f1q ? 1'b0 : f2q ? 1'b1 : r2q ? 1'b0 : pend;
        if (start_q || (kind == T_LOGIC && !match_q)) once <= kind == T_LOGIC && hit;
        else if (hit) once <= 1'b1;
        if (rst) begin
            fire <= 1'b0;
            fire_lane <= 1'b0;
            count <= 16'd0;
            counting <= 1'b0;
            pend <= 1'b0;
            once <= 1'b1;                         // no timeout before the first edge
        end
    end

    // frac = 256 x (level - sample before) / (sample after - sample before), by long division
    reg [3:0] bits;
    reg [9:0] rem;
    reg [8:0] div;
    assign frac_busy = bits != 4'd0;
    wire [10:0] twice = {rem, 1'b0};
    always @(posedge clk) begin
        if (accept) begin
            rem  <= {1'b0, num};
            div  <= den;
            bits <= (fire && interp && num > 9'sd0 && num < den) ? 4'd8 : 4'd0;
            frac <= (fire && interp && num <= 9'sd0) ? 8'd0 : 8'hFF;
        end else if (bits != 4'd0) begin
            bits <= bits - 4'd1;
            frac <= {frac[6:0], twice >= {2'b0, div}};
            rem  <= twice >= {2'b0, div} ? twice[9:0] - {1'b0, div} : twice[9:0];
        end
        if (rst) begin
            bits <= 4'd0;
            frac <= 8'd0;
        end
    end
endmodule
