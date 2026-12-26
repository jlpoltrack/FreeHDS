// The HDS2202S's blocks under the names and ports of the ones they stand in for, so that the same benches run on them
// (run.py, LS_FORMS): each clock's eight samples are one value, and a clock writes one word. tb_fast.v has the rest.
module acquire #(parameter AW = 15, parameter [2:0] ORDERS = `FH_HIRES_ORDERS, parameter MCU_CURVE = 1) (
    input                   clk, rst, wr,
    input             [7:0] wa,
    input            [15:0] wd,
    input             [7:0] ra,
    input                   rd_end, rd_busy, gen_cycle,
    output                  trg_out,
    input                   p_busy,
    input          [AW-1:0] p_mask, p_base,
    output           [15:0] rd,
    input signed      [7:0] s_a, s_b,
    output                  we,
    output         [AW-1:0] waddr,
    output           [15:0] wdata,
    output         [AW-1:0] first,
    output                  rec_ok,
    output         [AW-1:0] rec_mask, rec_base,
    output                  rec_one, rec_hires, rec_src, rec_peak,
    output            [8:0] rec_unit,
    output            [7:0] hyst_now,
    output           [AW:0] rec_len,
    output                  rec_wrap, rec_new, w_begin,
    output         [AW-1:0] w_mask, w_base,
    output signed    [10:0] rec_place,
    output                  rec_placed, more_to_come, v_req,
    output         [AW-1:0] v_addr,
    input                   v_gnt, v_val,
    input            [15:0] rdata
);
    wire [1:0]   wlg;
    wire [127:0] wwide;
    ls_acquire #(.AW(AW), .ORDERS(ORDERS)) ls (
        .clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(rd_end), .rd_busy(rd_busy),
        .gen_cycle(gen_cycle), .trg_out(trg_out), .p_busy(p_busy), .p_mask(p_mask), .p_base(p_base), .rd(rd),
        .s_a({8{s_a}}), .s_b({8{s_b}}), .we(we), .wlg(wlg), .waddr(waddr), .wdata(wdata), .wwide(wwide), .first(first),
        .rec_ok(rec_ok), .rec_mask(rec_mask), .rec_base(rec_base), .rec_one(rec_one), .rec_hires(rec_hires), .rec_unit(rec_unit), .rec_src(rec_src),
        .rec_peak(rec_peak), .hyst_now(hyst_now), .rec_len(rec_len), .rec_wrap(rec_wrap), .rec_new(rec_new),
        .w_begin(w_begin), .w_mask(w_mask), .w_base(w_base), .rec_place(rec_place), .rec_placed(rec_placed),
        .more_to_come(more_to_come), .v_req(v_req), .v_addr(v_addr), .v_gnt(v_gnt), .v_val(v_val), .rdata(rdata));
    always @(posedge clk) if (we && wlg != 2'd0) $display("FAIL ls_forms: %0d words in a clock", 1 << wlg);
    // What the benches look at inside, by its name there
    localparam  IDLE = 0;
    if (1) begin : trg_i
        wire [15:0] c = ls.trg_i.c, cn = ls.trg_i.cn, nm1 = ls.trg_i.nm1, nm2 = ls.trg_i.nm2;
        wire [2:0]  f = ls.trg_i.f;
    end
    wire        paused = ls.paused, run = ls.run, ready = ls.ready, ready_d = ls.ready_d, waiting = ls.waiting, start = ls.start;
    wire        cont = ls.cont, begin_now = ls.begin_now, showing = ls.showing, one = ls.one, peak = ls.peak;
    wire        real_trg = ls.real_trg, rec_real = ls.rec_real, ring = ls.ring, seg = ls.seg;
    wire        hires = ls.hires, lane_b = 1'b0;
    wire        accept = ls.accept, repeats = ls.repeats, walking = ls.walking, v_go = ls.v_go, v_done = ls.v_done;
    wire signed [7:0]  a = ls.a, b = ls.b;
    wire signed [10:0] t_place = ls.t_place;
    wire [15:0] v_count = ls.v_count;
    wire [31:0] sub = {{(32 - $bits(ls.sub)){1'b0}}, ls.sub};
    wire [7:0]  back = ls.back;
    wire [31:0] trg_sub = {{(32 - $bits(ls.trg_sub)){1'b0}}, ls.trg_sub}, div = {{(32 - $bits(ls.div)){1'b0}}, ls.div};
    wire [31:0] state = {{(32 - $bits(ls.state)){1'b0}}, ls.state}, prep = {{(32 - $bits(ls.prep)){1'b0}}, ls.prep};
    wire [31:0] n = {{(32 - $bits(ls.n)){1'b0}}, ls.n}, kept = {{(32 - $bits(ls.kept)){1'b0}}, ls.kept};
    wire [31:0] segs = {{(32 - $bits(ls.segs)){1'b0}}, ls.segs}, ent_end = {{(32 - $bits(ls.ent_end)){1'b0}}, ls.ent_end};
endmodule

module record_mem #(parameter AW = 15) (
    input               clk, we,
    input      [AW-1:0] waddr,
    input      [15:0]   wdata,
    input      [AW-1:0] raddr,
    output     [15:0]   rdata
);
    ls_record_mem #(.AW(AW)) ls (.clk(clk), .we(we), .wlg(2'd0), .waddr(waddr), .wdata(wdata), .wwide(~128'd0),
                                 .raddr(raddr), .rdata(rdata));
endmodule

module vertical (
    input               clk, rst, wr,
    input        [7:0]  wa,
    input        [15:0] wd,
    input        [7:0]  ra,
    output       [15:0] rd,
    input        [1:0]  gnd,
    input signed [7:0]  in_a, in_b,
    output signed [7:0] out_a, out_b
);
    wire [63:0] all_a, all_b;
    ls_vertical ls (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd), .gnd(gnd), .in_a({8{in_a}}),
                    .in_b({8{in_b}}), .out_a(all_a), .out_b(all_b));
    assign out_a = all_a[7:0], out_b = all_b[7:0];
    always @(posedge clk) if (all_a != {8{out_a}} || all_b != {8{out_b}}) $display("FAIL ls_forms: lanes differ");
endmodule

module trigger (
    input               clk, clear,
    input        [1:0]  edge_sel,
    input               src, ilv, gen_src, gen_high,
    input        [2:0]  kind,
    input        [1:0]  cond,
    input        [4:0]  ac,
    input signed [7:0]  level, level2,
    input        [7:0]  hyst,
    input        [31:0] t1, t2, hold,
    input        [15:0] count,
    input signed [7:0]  s_a, s_b,
    output              fire, fire_b,
    input               accept,
    output       [7:0]  back,
    output              busy
);
    wire        fine_busy, fine_done;
    wire signed [11:0] fine;
    ls_trigger ls (.clk(clk), .clear(clear), .edge_sel(edge_sel), .src(src), .gen_src(gen_src), .gen_high(gen_high),
                   .kind(kind), .cond(cond), .ac(ac), .level(level), .level2(level2), .hyst(hyst), .t1(t1), .t2(t2),
                   .hold(hold), .count(count), .s_a(s_a), .s_b(s_b), .eight(1'b0), .w_1(64'd0), .w_5(64'd0),
                   .w_6(64'd0), .fine_busy(fine_busy), .fine_done(fine_done), .fine(fine), .fire(fire),
                   .accept(accept), .back(back), .busy(busy));
    assign fire_b = 1'b0;
    wire signed [33:0] acc = ls.acc;    // what tb_acfilter.v looks at
    wire signed [7:0]  ya = ls.ya, yb = 8'd0;
endmodule

module trig_place (
    input                    clk, rst, go,
    input             [25:0] sub2,
    input                    lane,
    input              [7:0] back,
    input             [24:0] per,
    output signed     [10:0] place,
    output                   ok
);
    ls_trig_place ls (.clk(clk), .rst(rst), .go(go), .sub(sub2[25:1]), .back(back), .per(per), .eight(1'b0), .fine(12'd0),
                      .fast(2'd0), .place(place), .ok(ok));
endmodule
