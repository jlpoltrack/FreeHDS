// The FPGA's own layer: TRACE_* registers, the column pass at each frame's start and the pixels below the MCU's frame;
// the 600 screen points (POINTS_*), the two reference slots (REF_*) and, for meas.v, the points each pass takes.
`include "fh_regs.vh"
module traces #(parameter AW = 15) (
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
    input               split,          // it sits in half bank
    input               bank,
    input               rec_new,        // one clock: a record has completed
    input               w_begin,        // one clock: a capture begins writing half w_bank, or all (not w_split)
    input               w_split,
    input               w_bank,
    output              p_busy,         // a pass runs, reading half p_bank (or, not p_split, all): acquire waits for it
    output              p_split,        // the half the drawer reads, for record_port
    output              p_bank,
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
    output              m_done
);
    reg  [3:0]  ctrl;                   // CH1, CH2, graticule, hold the columns
    reg  [15:0] w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb;   // D1-D7 as written
    reg  [15:0] s0, st, s1, ga, gb, pa, pb;                 // and as applied by the last TRACE_CTRL write
    reg  [7:0]  w_sf, sf;                                   // D8 the same
    reg         drawn, fresh;           // the applied view is on the screen; a pass with it runs
    wire        we, busy, done;
    wire [8:0]  wa_c;
    wire [15:0] wd_a, wd_b, lay, s_lay;
    wire        go = frame && !ctrl[3] && !hold;
    wire        s_we;
    wire [8:0]  s_col;
    wire [15:0] s_a, s_b, rd_pts;
    reg  [15:0] rd_reg;
    reg  [1:0]  r_show;                 // REF_SHOW
    reg         r_slot;                 // REF_IDX: where REF_DATA writes next
    reg  [8:0]  r_col;
    wire        r_we = wr && wa == `R_REF_DATA;
    assign rd = rd_reg | rd_pts;
    assign m_done = done;
    initial begin
        {ctrl, w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb} = {4'd0, 48'd0, 16'h0100, 16'h0100, 32'd0};
        {s0, st, s1, ga, gb, pa, pb} = {48'd0, 16'h0100, 16'h0100, 32'd0};
        {drawn, fresh, rd_reg, w_sf, sf} = {2'b00, 32'd0};
        {r_show, r_slot, r_col} = 12'd0;
    end
    trace_cols #(.AW(AW)) cols (.clk(clk), .rst(rst), .go(go), .keep(shown), .split(split), .bank(bank),
                                .w_begin(w_begin), .w_split(w_split), .w_bank(w_bank), .p_split(p_split),
                                .p_bank(p_bank), .start({s1[12:0], s0}), .step({st, sf}),
                                .gain_a(ga), .gain_b(gb), .pos_a(pa), .pos_b(pb), .first(first), .len(len),
                                .wrap(wrap), .one(one), .hires(hires), .peak(peak), .src(src), .req(req), .addr(addr),
                                .gnt(gnt), .val(val), .rdata(rdata), .we(we), .wa(wa_c), .wd_a(wd_a), .wd_b(wd_b),
                                .busy(busy), .done(done), .t_go(m_go), .t_take(m_take), .t_ea(m_ea), .t_eb(m_eb),
                                .t_al(m_al), .t_ah(m_ah), .t_bl(m_bl), .t_bh(m_bh), .s_we(s_we), .s_col(s_col),
                                .s_a(s_a), .s_b(s_b));
    trace_layer layer (.clk(clk), .rst(rst), .x(x), .y(y), .show(ctrl[1:0]), .grid(ctrl[2]), .c_ch1(c_ch1),
                       .c_ch2(c_ch2), .c_dot(c_dot), .c_edge(c_edge), .we(we), .wa(wa_c), .wd_a(wd_a), .wd_b(wd_b),
                       .swap(done), .below(lay), .sx(sx), .sy(sy), .s_below(s_lay), .r_show(r_show),
                       .c_ref(c_ref), .r_we(r_we), .r_wa({r_slot, r_col}), .r_wd(wd));
    points pts (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd[9:0]), .ra(ra), .rd_end(rd_end), .rd(rd_pts), .we(s_we),
                .wcol(s_col), .wd_a(s_a), .wd_b(s_b), .swap(done));
    assign p_busy = busy;
    assign below = on ? lay : 16'h0000;
    assign s_below = on ? s_lay : 16'h0000;
    wire unused = &{1'b0, s1[15:13]};
    always @(posedge clk) begin
        if (rec_new) {drawn, fresh} <= 2'b00;        // bit 6 tells of the record shown now: a pass going now reads it
        if (go && !busy && shown) fresh <= 1'b1;     // a pass may start now, with the view applied
        if (done && fresh && !rec_new) drawn <= 1'b1;
        if (wr && wa == `R_TRACE_CTRL) begin
            ctrl <= wd[3:0];
            {s0, st, s1, ga, gb, pa, pb, sf} <= {w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb, w_sf};
            {drawn, fresh} <= 2'b00;
        end
        if (wr && wa == `R_TRACE_START0) w_s0 <= wd;
        if (wr && wa == `R_TRACE_STEP) w_st <= wd;
        if (wr && wa == `R_TRACE_STEP_FINE) w_sf <= wd[7:0];
        if (wr && wa == `R_TRACE_START1) w_s1 <= wd;
        if (wr && wa == `R_TRACE_GAIN_A) w_ga <= wd;
        if (wr && wa == `R_TRACE_GAIN_B) w_gb <= wd;
        if (wr && wa == `R_TRACE_POS_A) w_pa <= wd;
        if (wr && wa == `R_TRACE_POS_B) w_pb <= wd;
        if (wr && wa == `R_REF_SHOW) r_show <= wd[1:0];
        if (wr && wa == `R_REF_IDX) {r_slot, r_col} <= wd[9:0];
        else if (r_we) begin                         // column 299 goes on to the other slot's 0
            r_col <= r_col == 9'd299 ? 9'd0 : r_col + 9'd1;
            if (r_col == 9'd299) r_slot <= !r_slot;
        end
        case (ra)
            `R_TRACE_CTRL:   rd_reg <= {9'd0, drawn || (done && fresh), shown, busy, ctrl};    // with busy's fall
            `R_TRACE_START0: rd_reg <= w_s0;
            `R_TRACE_STEP:   rd_reg <= w_st;
            `R_TRACE_STEP_FINE: rd_reg <= {8'd0, w_sf};
            `R_TRACE_START1: rd_reg <= w_s1;
            `R_TRACE_GAIN_A: rd_reg <= w_ga;
            `R_TRACE_GAIN_B: rd_reg <= w_gb;
            `R_TRACE_POS_A:  rd_reg <= w_pa;
            `R_TRACE_POS_B:  rd_reg <= w_pb;
            `R_REF_SHOW:     rd_reg <= {14'd0, r_show};
            `R_REF_IDX:      rd_reg <= {6'd0, r_slot, r_col};
            default:         rd_reg <= 16'd0;
        endcase
        if (rst) begin
            {ctrl, w_s0, w_st, w_s1, w_ga, w_gb, w_pa, w_pb} <= {4'd0, 48'd0, 16'h0100, 16'h0100, 32'd0};
            {s0, st, s1, ga, gb, pa, pb} <= {48'd0, 16'h0100, 16'h0100, 32'd0};
            {w_sf, sf} <= 16'd0;
            {drawn, fresh} <= 2'b00;
            {r_show, r_slot, r_col} <= 12'd0;
        end
    end
endmodule
