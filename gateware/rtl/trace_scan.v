// Turns the record into one (min, max) span per display column and channel: every sample inside the column, plus the
// trace's interpolated value at both of its edges, so neighbouring columns join and zoomed-in traces are drawn as lines.
// Also the view's min, max, sum and sample count per channel. Writes the hidden half of the column buffer.
`include "fh_regs.vh"
module trace_scan #(parameter COLS = 300) (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    input             go,           // a capture is complete, or the record is to be drawn again
    output            busy,
    output reg        done,
    // how samples lie in the record
    input      [1:0]  mode,
    input             one,
    input             one_ch,
    input      [15:0] rec_len,
    input      [15:0] rec_trig,
    input             rec_frac_ok,  // rec_frac counts: one sample per 8 or 4 ns, and a real trigger
    input             rec_half,
    input      [7:0]  rec_frac,
    // record read port
    output reg        req,
    output reg [14:0] idx,
    input             ready,
    input      [15:0] q,
    // column buffer
    output reg        col_we,
    output reg        col_ch,
    output reg [8:0]  col,
    output reg [15:0] col_data      // {max, min}; max < min: nothing to draw
);
    reg signed [31:0] start;        // first column's left edge from the trigger, 1/256 sample
    reg        [31:0] step;         // samples per column, 1/256 sample
    reg               stat_sel;
    wire hires = mode == 2'd2;

    // Samples per channel in the record, and the trigger in samples
    wire [16:0] nsamp = (one && !hires) ? {rec_len, 1'b0} : (!one && hires) ? {2'b0, rec_len[15:1]} : {1'b0, rec_len};
    wire [16:0] tsamp = (one && !hires) ? {rec_trig, rec_half} : (!one && hires) ? {2'b0, rec_trig[15:1]} :
                        {1'b0, rec_trig};

    localparam S_IDLE = 3'd0, S_PREP = 3'd1, S_EDGE0 = 3'd2, S_STEP = 3'd3, S_INNER = 3'd4, S_EDGE = 3'd5,
               S_WAIT = 3'd6, S_WRITE = 3'd7;
    reg [2:0]  state;
    reg [1:0]  sub;
    reg        ch;                  // pass: the first or the second channel
    reg        first;               // the value at the first column's left edge is still to come
    reg signed [33:0] pos;          // the column's right edge
    reg signed [25:0] cur;          // next sample inside the column
    wire signed [25:0] edge_i = pos[33:8];
    reg        hi_now;

    // Requests in flight, 4 clocks in the memory: {is edge low, is edge high, half}, and whether inside the record
    reg [3:0] tv, t_lo, t_hi, t_sel, t_ok;
    reg       iss, iss_lo, iss_hi, iss_sel, iss_ok;
    wire signed [25:0] want = state == S_INNER ? cur : hi_now ? edge_i + 26'sd1 : edge_i;
    wire inside = want >= 26'sd0 && want < $signed({9'd0, nsamp});
    // The request register below is taken in the clock it shows; the MCU's readout can hold it up
    wire stall = req && !ready;

    reg signed [7:0] s_lo, s_hi;
    reg              ok_lo, ok_hi, got_lo, got_hi;
    reg signed [7:0] mn, mx, prev;
    reg              prev_ok;
    wire signed [7:0] smp = (hires || t_sel[3]) ? q[15:8] : q[7:0];
    wire signed [8:0] diff = s_hi - s_lo;
    reg signed [17:0] prod;
    wire signed [9:0] interp = $signed({{2{s_lo[7]}}, s_lo}) + $signed(prod[17:8]);

    reg signed [7:0]  st_min [0:1], st_max [0:1];
    reg signed [31:0] st_sum [0:1];
    reg        [31:0] st_cnt [0:1];

    assign busy = state != S_IDLE;

    always @(posedge clk) begin
        if (wr) case (wa)
            `R_DSP_START0: start[15:0] <= wd;
            `R_DSP_START1: start[31:16] <= wd;
            `R_DSP_STEP0:  step[15:0] <= wd;
            `R_DSP_STEP1:  step[31:16] <= wd;
            `R_DSP_SEL:    stat_sel <= wd[0];
            default: ;
        endcase

        done <= 1'b0;
        col_we <= 1'b0;

        // Issue side
        if (!stall) begin
            req <= 1'b0;
            iss <= 1'b0;
            if (state == S_INNER || state == S_EDGE0 || state == S_EDGE) begin
                if (state == S_INNER && cur > edge_i) begin
                    state <= S_EDGE;
                    hi_now <= 1'b0;
                end else begin
                    iss     <= 1'b1;
                    req     <= inside;
                    iss_ok  <= inside;
                    iss_lo  <= state != S_INNER && !hi_now;
                    iss_hi  <= state != S_INNER && hi_now;
                    iss_sel <= (one && !hires) ? want[0] : ch;
                    idx     <= (one && !hires) ? want[15:1] : (!one && hires) ? {want[13:0], ch} : want[14:0];
                    if (state == S_INNER) cur <= cur + 26'sd1;
                    else begin
                        hi_now <= 1'b1;
                        if (hi_now) begin
                            state <= S_WAIT;
                            sub <= 2'd0;
                        end
                    end
                end
            end
        end

        // Data side: the tags run beside the memory pipeline
        tv    <= {tv[2:0], iss && !stall};
        t_lo  <= {t_lo[2:0], iss_lo};
        t_hi  <= {t_hi[2:0], iss_hi};
        t_sel <= {t_sel[2:0], iss_sel};
        t_ok  <= {t_ok[2:0], iss_ok};
        if (tv[3]) begin
            if (t_lo[3]) begin
                s_lo <= smp;
                ok_lo <= t_ok[3];
                got_lo <= 1'b1;
            end else if (t_hi[3]) begin
                s_hi <= smp;
                ok_hi <= t_ok[3];
                got_hi <= 1'b1;
            end else if (t_ok[3]) begin
                if (smp < mn) mn <= smp;
                if (smp > mx) mx <= smp;
                if (smp < st_min[ch]) st_min[ch] <= smp;
                if (smp > st_max[ch]) st_max[ch] <= smp;
                st_sum[ch] <= st_sum[ch] + {{24{smp[7]}}, smp};
                st_cnt[ch] <= st_cnt[ch] + 32'd1;
            end
        end
        prod <= diff * $signed({1'b0, pos[7:0]});

        case (state)
            S_IDLE: if (go) begin
                state <= S_PREP;
                sub <= 2'd0;
                ch <= one && one_ch;
            end
            S_PREP: begin                           // rec_* settle in the first clocks
                sub <= sub + 2'd1;
                pos <= $signed({9'd0, tsamp, 8'd0}) + {{2{start[31]}}, start} +
                       (rec_frac_ok ? $signed({26'd0, rec_frac}) - 34'sd256 : 34'sd0);
                first <= 1'b1;
                col <= 9'd0;
                prev_ok <= 1'b0;
                mn <= 8'sd127;
                mx <= -8'sd128;
                got_lo <= 1'b0;
                got_hi <= 1'b0;
                hi_now <= 1'b0;
                st_min[ch] <= 8'sd127;
                st_max[ch] <= -8'sd128;
                st_sum[ch] <= 32'sd0;
                st_cnt[ch] <= 32'd0;
                if (sub == 2'd3) state <= S_EDGE0;
            end
            S_STEP: begin                           // the next column: from the old edge to the new one
                cur <= edge_i + 26'sd1;
                pos <= pos + $signed({2'd0, step});
                mn <= prev_ok ? prev : 8'sd127;
                mx <= prev_ok ? prev : -8'sd128;
                got_lo <= 1'b0;
                got_hi <= 1'b0;
                state <= S_INNER;
            end
            S_WAIT: if (got_lo && got_hi) begin     // prod is valid one clock after s_lo and s_hi
                sub <= sub + 2'd1;
                if (sub == 2'd1) begin
                    prev <= ok_hi ? interp[7:0] : s_lo;
                    prev_ok <= ok_lo;
                end
                if (sub == 2'd2) begin
                    if (first) begin
                        first <= 1'b0;
                        state <= S_STEP;
                    end else begin
                        state <= S_WRITE;
                    end
                end
            end
            S_WRITE: begin
                col_we <= 1'b1;
                col_ch <= ch;
                col_data[7:0]  <= (prev_ok && prev < mn) ? prev : mn;
                col_data[15:8] <= (prev_ok && prev > mx) ? prev : mx;
                state <= S_STEP;
                if (col == COLS[8:0] - 9'd1 && col_we == 1'b0) begin
                    if (!one && !ch) begin
                        ch <= 1'b1;
                        sub <= 2'd0;
                        state <= S_PREP;
                    end else begin
                        done <= 1'b1;
                        state <= S_IDLE;
                    end
                end
            end
            default: ;
        endcase
        if (col_we) col <= col + 9'd1;

        case (ra)
            `R_DSP_MINMAX: rd <= {st_max[stat_sel], st_min[stat_sel]};
            `R_DSP_SUM0:   rd <= st_sum[stat_sel][15:0];
            `R_DSP_SUM1:   rd <= st_sum[stat_sel][31:16];
            `R_DSP_CNT0:   rd <= st_cnt[stat_sel][15:0];
            `R_DSP_CNT1:   rd <= st_cnt[stat_sel][31:16];
            default:       rd <= 16'd0;
        endcase

        if (rst) begin
            state <= S_IDLE;
            start <= -32'sd768000;                   // 150 columns of 20 samples
            step  <= 32'd5120;
            stat_sel <= 1'b0;
            req <= 1'b0;
            iss <= 1'b0;
            tv <= 4'd0;
            col_we <= 1'b0;
            col <= 9'd0;
        end
    end
endmodule
