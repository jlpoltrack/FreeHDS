// Measurements of each shown trace pass and the two frequency counters, read through MEAS_IDX and MEAS_DATA
// (docs/gateware-registers.md "Measurements"). Counter CH1 takes lane A, CH2 lane B, with that channel's levels.
`include "fh_regs.vh"
module meas #(parameter [16:0] MS = 17'd125000) (      // clocks a millisecond
    input               clk,
    input               rst,
    input               wr,
    input      [7:0]    wa,
    input      [15:0]   wd,
    input      [7:0]    ra,
    input               rd_end,
    output reg [15:0]   rd,
    input               go,             // trace_cols: a pass begins
    input               take,           // a point in view, and its channels' {low, high}
    input               ea,
    input               eb,
    input      [15:0]   al,
    input      [15:0]   ah,
    input      [15:0]   bl,
    input      [15:0]   bh,
    input               done,           // the pass is shown
    input        [7:0]  hyst,           // the trigger's TRG_HYST, as written: the counters' hysteresis, 12 at least
    input signed [7:0]  s_a,            // the live samples, after the vertical scaling
    input signed [7:0]  s_b
);
    // S0: the point; its index among those in view is cnt, which counts the points S0 held (off take's long path)
    reg         c0, t0, va0, vb0;
    reg  [15:0] al0, ah0, bl0, bh0, cnt;
    wire [399:0] w_a, w_b;
    initial {c0, t0, va0, vb0, al0, ah0, bl0, bh0, cnt} = {4'd0, 80'd0};
    always @(posedge clk) begin
        {c0, t0, va0, vb0} <= {go, take, take && ea, take && eb};
        {al0, ah0, bl0, bh0} <= {al, ah, bl, bh};
        cnt <= c0 ? 16'd0 : cnt + {15'd0, t0};
        if (rst) {c0, t0, va0, vb0} <= 4'd0;
    end
    meas_chan ch_a (.clk(clk), .rst(rst), .clr(c0), .v(va0), .lo(al0), .hi(ah0), .idx(cnt), .pub(done), .words(w_a));
    meas_chan ch_b (.clk(clk), .rst(rst), .clr(c0), .v(vb0), .lo(bl0), .hi(bh0), .idx(cnt), .pub(done), .words(w_b));

    // The counters' gate: GATE milliseconds, 0 counting as 1; their levels, lane A's in bits 7:0
    reg  [15:0] gate, ms, seq, f_lvl;
    reg  [7:0]  f_gap;
    reg  [16:0] pre;
    reg         g_end;
    wire        tick = pre == MS - 17'd1;
    wire [15:0] g_seq_a, g_seq_b;
    wire [31:0] g_edges_a, g_edges_b;
    wire [33:0] g_clocks_a, g_clocks_b;
    initial {gate, ms, seq, pre, g_end, f_lvl, f_gap} = {16'd100, 32'd0, 17'd0, 1'b0, 16'd0, 8'd12};
    always @(posedge clk) begin
        f_gap <= hyst < 8'd12 ? 8'd12 : hyst;
        pre   <= tick ? 17'd0 : pre + 17'd1;
        g_end <= tick && ms + 16'd1 >= (gate == 16'd0 ? 16'd1 : gate);
        if (tick) ms <= ms + 16'd1 >= (gate == 16'd0 ? 16'd1 : gate) ? 16'd0 : ms + 16'd1;
        if (done) seq <= seq + 16'd1;
        if (wr && wa == `R_FREQ_GATE) gate <= wd;
        if (wr && wa == `R_FREQ_LEVEL) f_lvl <= wd;
        if (rst) {gate, ms, seq, pre, g_end, f_lvl} <= {16'd100, 32'd0, 17'd0, 1'b0, 16'd0};
    end
    freq ctr_a (.clk(clk), .rst(rst), .s(s_a), .level(f_lvl[7:0]), .gap(f_gap), .gate_end(g_end), .seq(g_seq_a),
                .edges(g_edges_a), .clocks(g_clocks_a));
    freq ctr_b (.clk(clk), .rst(rst), .s(s_b), .level(f_lvl[15:8]), .gap(f_gap), .gate_end(g_end), .seq(g_seq_b),
                .edges(g_edges_b), .clocks(g_clocks_b));

    // The port: 128 words, each channel's 25 at 0 and 32, the counters' 6 at 64 and 72; others read 0
    wire [95:0]   f_a = {14'd0, g_clocks_a, g_edges_a, g_seq_a};
    wire [95:0]   f_b = {14'd0, g_clocks_b, g_edges_b, g_seq_b};
    wire [2047:0] all = {768'd0, 32'd0, f_b, 32'd0, f_a, 112'd0, w_b, 112'd0, w_a};
    reg  [6:0]    idx;
    wire [15:0]   wv [0:127];               // the words one by one: a simulator copies no 2048 bits a clock
    genvar        gi;
    generate
        for (gi = 0; gi < 128; gi = gi + 1) begin : word_list
            assign wv[gi] = all[gi * 16 +: 16];
        end
    endgenerate
    reg  [255:0]  g;                    // 16 words: idx[2:0] picked out of each group of 8
    reg  [15:0]   word;
    integer       j;
    initial {idx, g, word, rd} = {7'd0, 256'd0, 32'd0};
    always @(posedge clk) begin
        if (wr && wa == `R_MEAS_IDX) idx <= wd[6:0];
        else if (rd_end && ra == `R_MEAS_DATA) idx <= idx + 7'd1;
        for (j = 0; j < 16; j = j + 1) g[j * 16 +: 16] <= wv[j * 8 + {29'd0, idx[2:0]}];
        word <= g[{idx[6:3], 4'd0} +: 16];               // two clocks from idx
        case (ra)
            `R_MEAS_SEQ:  rd <= seq;
            `R_MEAS_IDX:  rd <= {9'd0, idx};
            `R_MEAS_DATA: rd <= word;
            `R_FREQ_GATE: rd <= gate;
            `R_FREQ_LEVEL: rd <= f_lvl;
            default:      rd <= 16'd0;
        endcase
        if (rst) idx <= 7'd0;
    end
endmodule
