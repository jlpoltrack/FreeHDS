// The FPGA's own layer: TRACE_* registers, the column pass at each frame's start (LIVE: for every record, joined into
// one picture a frame) and the pixels below the MCU's frame; the 600 screen points (POINTS_*), the two reference slots
// (REF_*) and, for meas.v, the points each pass takes.
`include "ls_regs.vh"
module ls_traces #(
    parameter AW = 15,
    parameter WIDE = 1,                 // 0: no record of 16-bit values
    parameter SINC = 1                  // 0: no sin(x)/x curve; TRACE_INTERP reads 0
) (
    input               clk,
    input               rst,
    input               wr,
    input      [7:0]    wa,
    input      [15:0]   wd,
    input      [7:0]    ra,
    input               rd_end,
    output     [15:0]   rd,
    input               frame,          // the panel begins a frame
    input      [8:0]    x,
    input      [7:0]    y,
    input      [8:0]    sx,             // the screen read-back's position, and its colour within 9 clocks
    input      [7:0]    sy,
    output     [15:0]   s_below,
    input               hold,           // the read-back is on: no pass, so the picture holds
    input               on,             // LAYERS bit 1
    input      [15:0]   c_ch1,
    input      [15:0]   c_ch2,
    input      [15:0]   c_dot,
    input      [15:0]   c_edge,
    input      [15:0]   c_ref,
    input      [AW-1:0] first,          // the record shown
    input               shown,          // there is one: a pass ends unshown when it goes
    input      [AW-1:0] r_mask,         // its region: addresses wrap in the mask
    input      [AW-1:0] r_base,
    input               rec_new,        // one clock: a record has completed
    input signed [10:0] rec_place,      // its trigger past START's, 1/256 point, once rec_placed: LIVE adds it
    input               rec_placed,
    input               more,           // captures go on after it
    input               w_begin,        // one clock: a capture begins writing this region
    input      [AW-1:0] w_mask,
    input      [AW-1:0] w_base,
    output              p_busy,         // a pass runs, reading the region below: acquire waits for it
    output     [AW-1:0] p_mask,
    output     [AW-1:0] p_base,
    input      [AW:0]   len,
    input               wrap,           // roll, the ring written through: the view runs across its end
    input               one,
    input               hires,
    input               peak,
    input               src,
    output              req,            // record_port's second side
    output     [AW-1:0] addr,
    input               gnt,
    input               val,
    input      [15:0]   rdata,
    output     [15:0]   below,
    output              m_go,           // to meas.v: a pass begins, a point in view and its values, the pass is shown
    output              m_take,
    output              m_ea,
    output              m_eb,
    output     [15:0]   m_al,
    output     [15:0]   m_ah,
    output     [15:0]   m_bl,
    output     [15:0]   m_bh,
    output              m_over,         // a pass ended whole; m_join: it joins the picture's before
    output              m_join,
    output              m_done
);
    // The writes a clock on, but TRACE_CTRL's, which has such a clock in apply: the bus's registers stand far from here (timing). POINTS_DATA's word after a write of its index has
    // that clock to spare at the shortest gap between a write and a read (gateware-registers.md, the bus)
    reg         t_wr;
    reg  [7:0]  t_wa;
    reg  [15:0] t_wd;
    initial {t_wr, t_wa, t_wd} = 25'd0;
    always @(posedge clk) {t_wr, t_wa, t_wd} <= {wr && !rst, wa, wd};
    reg  [3:0]  ctrl;                   // CH1, CH2, graticule, hold the columns
    reg         apply;                  // a write of TRACE_CTRL, a clock on: what it changes is much (timing)
    reg  [4:0]  c_wd;                   // its LIVE and bits 3:0
    initial {apply, c_wd} = 6'd0;
    reg         live, gather;           // TRACE_CTRL bits 7 and 8: passes go on joining, no frame swaps them in
    reg  [15:0] w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb;   // D1-D7 as written
    reg  [15:0] s0, st, s1, ga, gb, pa, pb;                 // and as applied by the last TRACE_CTRL write
    reg  [7:0]  w_sf, sf;                                   // D8 the same
    reg         w_sinc, sinc;                               // and TRACE_INTERP
    reg         drawn, fresh;           // the applied view is on the screen; a pass with it runs
    // LIVE: a record waits for its pass; a pass is in the hidden bank; the next one overwrites it; a frame waits for the
    // swap; this pass is LIVE's, joined with those before; a pass ran
    reg         pend, have, clean, want, p_live, p_join, was_busy;
    // The frame's last pass draws the record that waits, else the newest once more, its rows alone kept too (one bank, so
    // in the blanking). A new record ends the second kind: its own pass is the last then, and no capture waits for this one
    reg         p_last, l_ok;           // such a pass, or one a frame; its rows are the shown picture's
    reg         p_again, new_d;         // the second kind, joined already; the last clock's rec_new
    wire        drop = p_again && new_d;
    wire        closes = want && have;
    wire [8:0]  l_col;
    wire [15:0] l_q;
    wire        we, busy, done, done_n, cut;    // cut: the pass ends now, its record written over: a frame in this clock waits one
    wire [8:0]  wa_c;
    wire [15:0] wd_a, wd_b, lay, s_lay;
    reg         fin0, fin, late;        // the last pass is all in the hidden bank; a frame began meanwhile
    reg         swap;                   // one clock: the hidden bank shows, its measurements and points with it
    reg         drain;                  // done, fin0, fin or swap, found a clock ahead (timing)
    reg         held;                   // hold, a clock on: what it stops is much (timing)
    wire        stay = ctrl[3] || held;
    // Stopped with a record waiting: that one's pass first, so no picture of it alone takes this one's place
    wire        flip = fin && live && p_live && p_last && fresh && !stay && (more || !pend);
    wire        go = !stay && !drain && (live ? rec_placed && (pend || closes) : frame || late);
    wire        begins;
    wire        s_we;
    wire [8:0]  s_col;
    wire [15:0] s_a, s_b, rd_pts;
    reg  [15:0] rd4 [0:2];              // the registers four by four, by the address's low bits; which four, and D8 to DB's
    reg  [2:0]  in4;                    // fourth has none; TRACE_PERSIST's two bits or TRACE_INTERP's one
    reg  [1:0]  rd_p;
    wire [15:0] rd_reg = (rd4[0] & {16{in4[0]}}) | (rd4[1] & {16{in4[1]}}) | (rd4[2] & {16{in4[2]}}) | {14'd0, rd_p};
    reg  [1:0]  r_show;                 // REF_SHOW
    reg         r_slot;                 // REF_IDX: where REF_DATA writes next
    reg  [8:0]  r_col;
    // TRACE_PERSIST: on; to be forgotten, as row 0 of a frame that shows the view applied takes the picture alone
    reg         p_on, p_clr, p_wipe, p_row0, p_lead;
    wire        r_we = t_wr && t_wa == `R_REF_DATA;
    assign rd = rd_reg | rd_pts;
    assign m_done = swap;
    assign m_go = begins;
    assign {m_over, m_join} = {fin, p_join};
    initial begin
        {ctrl, w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb} = {4'd0, 48'd0, 16'h0100, 16'h0100, 32'd0};
        {s0, st, s1, ga, gb, pa, pb} = {48'd0, 16'h0100, 16'h0100, 32'd0};
        {drawn, fresh, w_sf, sf} = {2'b00, 16'd0};
        {rd4[0], rd4[1], rd4[2], in4, rd_p} = 53'd0;
        {live, pend, have, clean, want, p_live, p_join, was_busy, fin0, fin, late, swap} = 12'd0;
        {p_last, l_ok, p_again, new_d, drain} = 5'd0;
        {r_show, r_slot, r_col, gather, held, w_sinc, sinc} = 16'd0;
        {p_on, p_clr, p_wipe, p_row0, p_lead} = 5'd0;
    end
    ls_trace_cols #(.AW(AW), .WIDE(WIDE), .SINC(SINC)) cols (.clk(clk), .rst(rst), .go(go), .keep(shown && !drop), .r_mask(r_mask), .r_base(r_base),
                                .w_begin(w_begin), .w_mask(w_mask), .w_base(w_base), .p_mask(p_mask),
                                .p_base(p_base), .start({s1[12:0], s0}),
                                .place(p_live ? rec_place : 11'sd0), .step({st, sf}), .sinc(sinc),
                                .gain_a(ga), .gain_b(gb), .pos_a(pa), .pos_b(pb), .first(first), .len(len),
                                .wrap(wrap), .one(one), .hires(hires), .peak(peak), .src(src), .req(req), .addr(addr),
                                .gnt(gnt), .val(val), .rdata(rdata), .we(we), .wa(wa_c), .wd_a(wd_a), .wd_b(wd_b),
                                .busy(busy), .done(done), .done_n(done_n), .hit(cut), .t_go(begins), .t_take(m_take), .t_ea(m_ea), .t_eb(m_eb),
                                .t_al(m_al), .t_ah(m_ah), .t_bl(m_bl), .t_bh(m_bh), .s_we(s_we), .s_col(s_col),
                                .s_a(s_a), .s_b(s_b));
    ls_trace_layer layer (.clk(clk), .rst(rst), .x(x), .y(y), .show(ctrl[1:0]), .grid(ctrl[2]), .c_ch1(c_ch1),
                       .c_ch2(c_ch2), .c_dot(c_dot), .c_edge(c_edge), .merge(p_join), .we(we), .wa(wa_c),
                       .wd_a(wd_a), .wd_b(wd_b), .swap(swap), .below(lay), .sx(sx), .sy(sy), .s_below(s_lay), .r_show(r_show),
                       .c_ref(c_ref), .r_we(r_we), .r_wa({r_slot, r_col}), .r_wd(t_wd),
                       .p_join(p_on && !held && (p_wipe || !p_clr)), .p_wipe(p_wipe), .p_show(p_on && !p_clr),
                       .last(p_last), .l_ok(l_ok), .l_col(l_col), .l_q(l_q));
    ls_points pts (.clk(clk), .rst(rst), .wr(t_wr), .wa(t_wa), .wd(t_wd[9:0]), .ra(ra), .rd_end(rd_end), .rd(rd_pts), .we(s_we),
                .wcol(s_col), .wd_a(s_a), .wd_b(s_b), .swap(swap), .l_we(we && p_last), .l_wcol(wa_c), .l_wd(wd_b),
                .l_col(l_col), .l_q(l_q));
    assign p_busy = busy;
    assign below = on ? lay : 16'h0000;
    assign s_below = on ? s_lay : 16'h0000;
    wire unused = &{1'b0, s1[15:13]};
    always @(posedge clk) begin
        held <= hold;
        {fin, fin0} <= {fin0, done};
        swap <= fin && !p_live || flip;
        drain <= !rst && (done_n || done || fin0 || (fin && !p_live) || flip);
        late <= (frame || late) && (drain || cut);
        was_busy <= busy;
        if (rec_new && !live) {drawn, fresh} <= 2'b00;    // bit 6: of the record shown now, which a pass going now reads
        if (begins) fresh <= 1'b1;                        // with the view applied
        if (fin && !p_live && fresh && !rec_new) drawn <= 1'b1;
        new_d <= rec_new;
        if (begins) {p_live, p_join, p_last, p_again} <= {live, live && !clean, !live || closes, live && !pend};
        if (begins && (!live || closes)) l_ok <= 1'b0;    // the joined rows are bright till the swap
        if (swap) l_ok <= 1'b1;
        if (live) begin
            if (begins) pend <= 1'b0;
            if (rec_new) pend <= 1'b1;
            if (fin && p_live && fresh) {have, clean} <= 2'b10;
            if (was_busy && !busy && !done && !p_again) {have, clean} <= 2'b01;   // its record gone: it isn't kept
            if (flip) {drawn, have, clean} <= 3'b101;
            if (stay || flip || gather || (closes && !shown && !busy)) want <= 1'b0;   // no record: the next frame's
            else if (frame) want <= have || begins || busy || drain;
            else if (!have && !busy && !drain) want <= 1'b0;    // nothing came of the pass waited for
        end
        if (wr && wa == `R_TRACE_CTRL) gather <= wd[8] && wd[7];
        apply <= wr && wa == `R_TRACE_CTRL && (!gather || wd[8]) && !rst;   // the write that ends gathering does only that
        c_wd  <= {wd[7], wd[3:0]};
        if (apply) begin
            ctrl <= c_wd[3:0];
            {s0, st, s1, ga, gb, pa, pb, sf, sinc} <= {w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb, w_sf, w_sinc};
            {live, pend, have, clean, want} <= {c_wd[4], 4'b0010};  // LIVE starts its picture again
            {drawn, fresh} <= 2'b00;
        end
        if (t_wr && t_wa == `R_TRACE_START0) w_s0 <= t_wd;
        if (t_wr && t_wa == `R_TRACE_STEP) w_st <= t_wd;
        if (t_wr && t_wa == `R_TRACE_STEP_FINE) w_sf <= t_wd[7:0];
        if (t_wr && t_wa == `R_TRACE_START1) w_s1 <= t_wd;
        if (SINC != 0 && t_wr && t_wa == `R_TRACE_INTERP) w_sinc <= t_wd[0];
        if (t_wr && t_wa == `R_TRACE_GAIN_A) w_ga <= t_wd;
        if (t_wr && t_wa == `R_TRACE_GAIN_B) w_gb <= t_wd;
        if (t_wr && t_wa == `R_TRACE_POS_A) w_pa <= t_wd;
        if (t_wr && t_wa == `R_TRACE_POS_B) w_pb <= t_wd;
        // Row 0 is past every swap; its columns begin at x 11. Held by the read-back meanwhile, it is done again
        p_row0 <= y == 8'd0;
        p_lead <= y == 8'd0 && x[8:3] == 6'd0 && x[2:0] != 3'd0;
        if (p_lead && p_clr && drawn && !p_wipe && !held) {p_wipe, p_clr} <= 2'b10;
        else if (p_wipe && held) {p_wipe, p_clr} <= 2'b01;
        else if (p_wipe && !p_row0) p_wipe <= 1'b0;
        if (t_wr && t_wa == `R_TRACE_PERSIST) begin
            p_on <= t_wd[0];
            if (t_wd[1] || !p_on) p_clr <= 1'b1;
        end
        if (t_wr && t_wa == `R_REF_SHOW) r_show <= t_wd[1:0];
        if (t_wr && t_wa == `R_REF_IDX) {r_slot, r_col} <= t_wd[9:0];
        else if (r_we) begin                         // column 299 goes on to the other slot's 0
            r_col <= r_col == 9'd299 ? 9'd0 : r_col + 9'd1;
            if (r_col == 9'd299) r_slot <= !r_slot;
        end
        in4  <= {ra[7:2] == 6'h36, ra[7:2] == 6'h35, ra[7:2] == 6'h34};
        rd_p <= ra == `R_TRACE_PERSIST ? {p_clr || p_wipe, p_on} : ra == `R_TRACE_INTERP ? {1'b0, w_sinc} : 2'd0;
        case (ra[1:0])
            2'd0:    rd4[0] <= {7'd0, gather, live, drawn, shown, busy || drain || (gather && pend), ctrl};     // TRACE_CTRL
            2'd1:    rd4[0] <= w_s0;                    // TRACE_START0
            2'd2:    rd4[0] <= w_st;                    // TRACE_STEP
            default: rd4[0] <= w_s1;                    // TRACE_START1
        endcase
        case (ra[1:0])
            2'd0:    rd4[1] <= w_ga;                    // TRACE_GAIN_A
            2'd1:    rd4[1] <= w_gb;                    // TRACE_GAIN_B
            2'd2:    rd4[1] <= w_pa;                    // TRACE_POS_A
            default: rd4[1] <= w_pb;                    // TRACE_POS_B
        endcase
        case (ra[1:0])
            2'd0:    rd4[2] <= {8'd0, w_sf};            // TRACE_STEP_FINE
            2'd1:    rd4[2] <= {14'd0, r_show};         // REF_SHOW
            2'd2:    rd4[2] <= {6'd0, r_slot, r_col};   // REF_IDX
            default: rd4[2] <= 16'd0;
        endcase
        if (rst) begin
            {ctrl, w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb} <= {4'd0, 48'd0, 16'h0100, 16'h0100, 32'd0};
            {s0, st, s1, ga, gb, pa, pb} <= {48'd0, 16'h0100, 16'h0100, 32'd0};
            {w_sf, sf, w_sinc, sinc} <= 18'd0;
            {drawn, fresh} <= 2'b00;
            {live, pend, have, clean, want, p_live, p_join, was_busy, fin0, fin, late, swap} <= 12'd0;
            {p_last, l_ok, p_again, new_d} <= 4'd0;
            {r_show, r_slot, r_col, gather} <= 13'd0;
            {p_on, p_clr, p_wipe} <= 3'd0;
        end
    end
endmodule
