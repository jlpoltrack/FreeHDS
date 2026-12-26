// The HDS2202S's meas_chan.v beside the shared one (meas_chan_shared: run.py's renamed copy) in a bench's own passes: all
// they publish, the levels and the picture's extremes compared every clock, and what sim/meas_equiv.py assumes of over.
`ifdef LS_FORMS
module meas_watch (
    input         clk, rst, clr, v,
    input  [15:0] lo, hi, idx,
    input  [8:0]  unit,
    input         over, with_prev, pub, c_we,
    input  [3:0]  c_at, r_at,
    input  [63:0] r_set,
    input  [511:0] all,
    input  [40:0] lv                    // lv_max, lv_min, lv_unit
);
    wire [63:0] want;
    meas_chan_shared s (.clk(clk), .rst(rst), .clr(clr), .v(v), .lo(lo), .hi(hi), .idx(idx), .unit(unit), .over(over),
                        .with_prev(with_prev), .pub(pub), .c_we(c_we), .c_at(c_at), .r_at(r_at), .r_set(want));
    integer wrong = 0, early = 0, age = 99, gap = 99, least = 99, k;
    // points right behind another, sets shown, joined, passes without a point, passes cut short
    integer close = 0, sets = 0, joins = 0, empty = 0, cut = 0, points = 0;
    reg     v_d = 0, open = 0;
    always @(negedge clk) begin
        if (all !== s.all || r_set !== want || lv !== {s.lv_max, s.lv_min, s.lv_unit}) wrong = wrong + 1;
        for (k = 0; k < 16; k = k + 1) if (r_at == k && r_set !== s.set[k]) wrong = wrong + 1;
        if (over && (age < 4 || v || clr || gap < 2)) early = early + 1;
        if (over && age < least) least = age;
        if (v && v_d) close = close + 1;
        if (pub) sets = sets + 1;
        if (pub && s.n == 0) empty = empty + 1;
        if (over && with_prev) joins = joins + 1;
        if (clr && open && points != 0) cut = cut + 1;
        points = clr ? 0 : points + v;
        open = clr || (open && !over);
        age = v || clr ? 1 : age + 1;
        gap = over ? 1 : gap + 1;
        v_d = v;
    end
    task report;
        $display("%0s: meas_chan.v as the shared one, %0d clocks wrong, over early %0d (least %0d); %0d points right behind another, %0d sets, %0d empty, %0d joined, %0d cut short",
                 wrong + early == 0 && sets != 0 ? "same" : "FAIL", wrong, early, least, close, sets, empty, joins, cut);
    endtask
endmodule
`endif
