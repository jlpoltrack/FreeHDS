// The traces' columns: at go, 300 columns of STEP record words each, from START on, into the column store's back bank.
// A column keeps each channel's span from its lowest to its highest sample and the last one before it, as stock does.
module trace_cols #(parameter AW = 15) (
    input               clk,
    input               rst,
    input               go,             // a frame begins: start a pass, unless one is running
    input               keep,           // the record stays: without it no pass starts, and one running ends unshown
    input      [AW-1:0] start,          // the first word, from the record's oldest
    input      [15:0]   step,           // words a column, 0 counting as 1
    input      [AW-1:0] first,          // the record: where its oldest word sits, and its format
    input               one,            // one channel or interleaved: both bytes are the captured channel's
    input               hires,          // a word is one 16-bit sum: its high byte is drawn
    input               src,            // the captured channel of one, 1 for B
    output reg          req,            // to record_port
    output reg [AW-1:0] addr,
    input               gnt,
    input               val,
    input      [15:0]   rdata,
    output reg          we,             // both channels' spans at once: {y_lo, y_hi}, FF00 none
    output reg [8:0]    wa,
    output reg [15:0]   wd_a,
    output reg [15:0]   wd_b,
    output reg          busy,
    output reg          done            // one clock: the pass is in, the bank may be shown
);
    localparam [8:0] COLS = 9'd300;
    wire [15:0] stp = step == 16'd0 ? 16'd1 : step;
    reg  [15:0] iw, rw;                 // words of the column asked, received
    reg  [8:0]  ic, rc;                 // columns asked, received
    reg         par;                    // the received word's place in its pair (two-channel high resolution)
    // A: one word's values for each channel; B: the column so far; C: its span, joined to the last column's last sample
    reg         a_v, a_end, a_ea, a_eb;
    reg  signed [7:0] a_mna, a_mxa, a_lsa, a_mnb, a_mxb, a_lsb;
    reg  [8:0]  a_col, b_col, c_col;
    reg         b_fin, fresh, b_ha, b_hb;
    reg  signed [7:0] b_mna, b_mxa, b_lsa, b_mnb, b_mxb, b_lsb;
    reg         p_ha, p_hb;             // the last column had a sample of A, of B
    reg  signed [7:0] p_a, p_b;         // and its last one
    reg         c_v, c_oa, c_ob;
    reg  signed [7:0] c_loa, c_hia, c_lob, c_hib;
    wire signed [7:0] lo = rdata[7:0], hi = rdata[15:8];
    wire signed [7:0] lmin = lo < hi ? lo : hi, lmax = lo < hi ? hi : lo;
    initial begin
        {req, addr, we, wa, wd_a, wd_b, busy, done} = {1'b0, {AW{1'b0}}, 1'b0, 9'd0, 32'd0, 2'b00};
        {iw, rw, ic, rc, par} = {32'd0, 18'd0, 1'b0};
        {a_v, a_end, a_ea, a_eb, a_mna, a_mxa, a_lsa, a_mnb, a_mxb, a_lsb, a_col} = {4'd0, 48'd0, 9'd0};
        {b_col, c_col, b_fin, fresh, b_ha, b_hb} = {18'd0, 4'b0100};
        {b_mna, b_mxa, b_lsa, b_mnb, b_mxb, b_lsb, p_ha, p_hb, p_a, p_b} = {48'd0, 2'b00, 16'd0};
        {c_v, c_oa, c_ob, c_loa, c_hia, c_lob, c_hib} = {3'd0, 32'd0};
    end
    function signed [7:0] smin(input signed [7:0] x, input signed [7:0] y);
        smin = x < y ? x : y;
    endfunction
    function signed [7:0] smax(input signed [7:0] x, input signed [7:0] y);
        smax = x < y ? y : x;
    endfunction
    function [7:0] row(input signed [7:0] s);   // the screen row of a sample: 0 on row 120, 25 a division, clipped
        reg signed [9:0] t;
        begin
            t = 10'sd120 - {{2{s[7]}}, s};
            row = t < 10'sd20 ? 8'd20 : t > 10'sd219 ? 8'd219 : t[7:0];
        end
    endfunction
    always @(posedge clk) begin
        done <= 1'b0;
        // asking: STEP words a column, in order; the port answers in order
        if (gnt) begin
            addr <= addr + 1'b1;
            iw   <= iw == stp ? 16'd1 : iw + 16'd1;
            if (iw == stp) begin
                ic <= ic + 9'd1;
                if (ic == COLS - 9'd1) req <= 1'b0;
            end
        end
        // A: the word's samples by the record's format
        a_v <= val && busy;
        if (val && busy) begin
            rw <= rw == stp ? 16'd1 : rw + 16'd1;
            if (rw == stp) rc <= rc + 9'd1;
            par <= !par;
            a_end <= rw == stp;
            a_col <= rc;
            if (hires) begin
                {a_ea, a_eb} <= one ? {!src, src} : {!par, par};
                {a_mna, a_mxa, a_lsa, a_mnb, a_mxb, a_lsb} <= {6{hi}};
            end else if (one) begin
                {a_ea, a_eb} <= {!src, src};
                {a_mna, a_mxa, a_lsa, a_mnb, a_mxb, a_lsb} <= {lmin, lmax, hi, lmin, lmax, hi};
            end else begin
                {a_ea, a_eb} <= 2'b11;
                {a_mna, a_mxa, a_lsa, a_mnb, a_mxb, a_lsb} <= {lo, lo, lo, hi, hi, hi};
            end
        end
        // B: the column so far; a column's first word starts it afresh
        b_fin <= a_v && a_end;
        if (a_v) begin
            b_col <= a_col;
            fresh <= a_end;
            if (a_ea) begin
                b_mna <= fresh || !b_ha ? a_mna : smin(b_mna, a_mna);
                b_mxa <= fresh || !b_ha ? a_mxa : smax(b_mxa, a_mxa);
                b_lsa <= a_lsa;
            end
            if (a_eb) begin
                b_mnb <= fresh || !b_hb ? a_mnb : smin(b_mnb, a_mnb);
                b_mxb <= fresh || !b_hb ? a_mxb : smax(b_mxb, a_mxb);
                b_lsb <= a_lsb;
            end
            b_ha <= a_ea || (!fresh && b_ha);
            b_hb <= a_eb || (!fresh && b_hb);
        end
        // C: the finished column, joined to the last one; a channel without a sample here repeats its last
        c_v <= b_fin;
        if (b_fin) begin
            c_col <= b_col;
            c_oa  <= b_ha || p_ha;
            c_ob  <= b_hb || p_hb;
            c_loa <= !b_ha ? p_a : p_ha ? smin(b_mna, p_a) : b_mna;
            c_hia <= !b_ha ? p_a : p_ha ? smax(b_mxa, p_a) : b_mxa;
            c_lob <= !b_hb ? p_b : p_hb ? smin(b_mnb, p_b) : b_mnb;
            c_hib <= !b_hb ? p_b : p_hb ? smax(b_mxb, p_b) : b_mxb;
            if (b_ha) {p_ha, p_a} <= {1'b1, b_lsa};
            if (b_hb) {p_hb, p_b} <= {1'b1, b_lsb};
        end
        // D: rows, top first
        we   <= c_v;
        wa   <= c_col;
        wd_a <= c_oa ? {row(c_hia), row(c_loa)} : 16'hFF00;
        wd_b <= c_ob ? {row(c_hib), row(c_lob)} : 16'hFF00;
        if (we && wa == COLS - 9'd1 && busy) begin
            busy <= 1'b0;
            done <= 1'b1;
        end
        if (!keep) {req, busy} <= 2'b00;
        if (go && !busy && keep) begin
            busy <= 1'b1;
            req  <= 1'b1;
            addr <= first + start;
            {iw, rw, ic, rc} <= {16'd1, 16'd1, 9'd0, 9'd0};
            par  <= start[0];
            {fresh, p_ha, p_hb} <= 3'b100;
        end
        if (rst) begin
            {req, busy, done, a_v, b_fin, c_v, we} <= 7'd0;
        end
    end
endmodule
