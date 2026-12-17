// Capture control: pre-trigger fill, arming, sweep, holdoff, post-trigger count, segments and roll.
// The record is a ring in each segment; everything outside sees it through rec_start (the oldest word) and rec_len.
`include "fh_regs.vh"
module acq_ctrl (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    // active settings
    output reg [1:0]  mode,
    output reg        one,
    output reg        one_ch,
    output reg        ilv,
    output reg        roll,
    output reg [31:0] div,
    output reg [2:0]  seg_log2,
    // decimator
    output reg        dec_restart,
    output            dec_run,
    input             we,
    input      [15:0] word,
    input      [1:0]  pend,
    input             half,
    // trigger
    output            armed,
    input             fire,
    output            accept,
    input      [7:0]  frac,
    input             frac_busy,
    // record memory, write side
    output reg        mem_we,
    output reg [14:0] mem_addr,
    output reg [15:0] mem_data,
    // the selected segment's record
    output     [14:0] seg_base,
    output     [14:0] seg_mask,
    output reg [14:0] rec_start,
    output reg [15:0] rec_len,
    output reg [15:0] rec_trig,     // logical index of the trigger's word
    output reg        rec_trig_ok,  // a real trigger: rec_half and rec_frac place it
    output reg        rec_half,
    output reg [7:0]  rec_frac,
    // trace scan
    output reg        scan_req,
    input             scan_busy
);
    localparam IDLE = 3'd0, PREP = 3'd1, FILL = 3'd2, ARMED = 3'd3, POST = 3'd4, SEGEND = 3'd5, DONE = 3'd6,
               ROLLING = 3'd7;

    // Staged settings, copied at a start
    reg [10:0] m_st;
    reg [31:0] div_st, auto_st, hold_st;
    reg [15:0] pre_st, post_st;
    reg [1:0]  sweep;
    reg [15:0] pre, post;
    reg [31:0] auto_n, hold_n;
    reg [5:0]  seg_sel;
    reg        cmd_start, cmd_stop, cmd_force, finish, hold;

    reg [2:0]  state;
    reg [3:0]  prep;
    reg [5:0]  seg, seg_last;
    reg [15:0] count;               // words written in this segment, up to its size
    reg [16:0] remain;
    reg [14:0] wptr, trig_ptr;
    reg [31:0] auto_left, hold_left;
    reg        auto_hit, auto_on, hold_ok;
    reg        t_auto, t_half;
    reg [15:0] captures;
    reg [47:0] now, t_now;
    reg        valid, triggered;

    wire [15:0] size = 16'h8000 >> seg_log2;
    assign seg_mask = size[14:0] - 15'd1;
    function [14:0] base_of(input [5:0] s, input [2:0] l2);
        base_of = {s, 9'd0} << (3'd6 - l2);
    endfunction
    assign seg_base = base_of(seg_sel, seg_log2);

    assign armed = state == ARMED;
    assign dec_run = state == FILL || state == ARMED || state == POST || state == ROLLING;
    wire fire_ok = fire && hold_ok;
    assign accept = armed && !cmd_stop && (fire_ok || cmd_force || (auto_on && auto_hit));
    wire [14:0] here = (wptr + {13'd0, pend}) & seg_mask;  // the word the present sample goes into

    // What each finished segment needs for its readout
    reg [79:0] info [0:63];
    reg        info_we;
    reg [5:0]  info_seg;
    reg [79:0] info_d, info_q;
    always @(posedge clk) begin
        if (info_we) info[info_seg] <= info_d;
        info_q <= info[seg_sel];
    end

    always @(posedge clk) begin
        cmd_start <= 1'b0;
        cmd_stop  <= 1'b0;
        if (accept) cmd_force <= 1'b0;
        if (wr) case (wa)
            `R_ACQ_CMD: begin
                cmd_start <= wd[0];
                cmd_stop  <= wd[1];
                if (wd[2]) cmd_force <= 1'b1;
                if (wd[3]) finish <= 1'b1;
                if (wd[4]) hold <= 1'b1;
                if (wd[5]) hold <= 1'b0;
            end
            `R_ACQ_MODE:  m_st <= wd[10:0];
            `R_ACQ_DIV0:  div_st[15:0] <= wd;
            `R_ACQ_DIV1:  div_st[31:16] <= wd;
            `R_ACQ_PRE:   pre_st <= wd;
            `R_ACQ_POST:  post_st <= wd;
            `R_ACQ_AUTO0: auto_st[15:0] <= wd;
            `R_ACQ_AUTO1: auto_st[31:16] <= wd;
            `R_ACQ_HOLD0: hold_st[15:0] <= wd;
            `R_ACQ_HOLD1: hold_st[31:16] <= wd;
            `R_ACQ_SEG:   seg_sel <= wd[5:0];
            default: ;
        endcase

        now <= now + 48'd1;
        dec_restart <= 1'b0;
        info_we <= 1'b0;
        scan_req <= 1'b0;

        if (hold_left != 32'd0) hold_left <= hold_left - 32'd1;
        hold_ok <= hold_left == 32'd0;
        if (accept) begin
            hold_left <= hold_n;
            hold_ok <= hold_n == 32'd0;
        end

        mem_we   <= we && dec_run;
        mem_addr <= base_of(seg, seg_log2) | wptr;
        mem_data <= word;
        if (we && dec_run) begin
            wptr <= (wptr + 15'd1) & seg_mask;
            if (count < size) count <= count + 16'd1;
        end

        case (state)
            PREP: begin                     // settings settle (the decimator's averaging shift), then the window opens
                prep <= prep - 4'd1;
                wptr <= 15'd0;
                count <= 16'd0;
                triggered <= 1'b0;
                if (prep == 4'd1) dec_restart <= 1'b1;
                if (prep == 4'd0) state <= roll ? ROLLING : FILL;
            end
            FILL: begin
                auto_left <= auto_n;
                auto_hit <= 1'b0;
                if (count >= pre) state <= ARMED;
            end
            ARMED: begin
                if (auto_left != 32'd0) auto_left <= auto_left - 32'd1;
                auto_hit <= auto_left == 32'd0;
                if (accept) begin
                    trig_ptr  <= here;
                    t_half    <= half;
                    t_auto    <= !fire_ok;
                    t_now     <= now;
                    triggered <= fire_ok;
                    remain    <= {1'b0, post} + {15'd0, pend} - {16'd0, we};
                    state     <= POST;
                end
            end
            POST: begin
                if (we) remain <= remain - 17'd1;
                if (remain == 17'd0 || (we && remain == 17'd1)) state <= SEGEND;
            end
            SEGEND: if (!frac_busy) begin
                info_we <= 1'b1;
                info_seg <= seg;
                info_d  <= {t_auto, t_half, frac, 7'd0, t_now, trig_ptr};
                if (seg == seg_last) begin
                    state <= DONE;
                    valid <= 1'b1;
                    captures <= captures + 16'd1;
                    scan_req <= !scan_busy;  // a scan still waiting for the screen: this capture is not drawn
                    prep <= 4'd7;            // the scan reads the segment's info after it is written
                end else begin
                    seg <= seg + 6'd1;
                    prep <= 4'd2;
                    state <= PREP;
                end
            end
            DONE: begin
                if (prep != 4'd0) prep <= prep - 4'd1;
                else if (!scan_busy && !hold && sweep != 2'd2 && !finish) begin
                    seg <= 6'd0;
                    prep <= 4'd2;
                    state <= PREP;
                end
            end
            default: ;                       // IDLE, ROLLING
        endcase

        if (cmd_stop && state != IDLE && state != DONE) begin
            // What the ring holds stays readable from its oldest word, without a trigger point
            state <= IDLE;
            valid <= 1'b1;
        end
        if (cmd_start) begin
            {seg_log2, sweep, roll, ilv, one_ch, one, mode} <= m_st;
            div    <= div_st;
            pre    <= pre_st;
            post   <= post_st;
            auto_n <= auto_st;
            hold_n <= hold_st;
            auto_on  <= m_st[7:6] == 2'd0;
            seg      <= 6'd0;
            seg_last <= m_st[5] ? 6'd0 : 6'h3F >> (3'd6 - (m_st[10:8] > 3'd6 ? 3'd6 : m_st[10:8]));
            if (m_st[10:8] > 3'd6) seg_log2 <= 3'd6;
            prep   <= 4'd8;
            state  <= PREP;
            valid  <= 1'b0;
            finish <= 1'b0;
            cmd_force <= 1'b0;
            hold_left <= 32'd0;
        end

        // The readable record: the finished one, or the ring as it stands (roll, or stopped half-way)
        if (state == DONE) begin
            rec_start   <= (info_q[14:0] - pre[14:0]) & seg_mask;
            rec_len     <= pre + post;
            rec_trig    <= pre;
            rec_trig_ok <= !info_q[79];
            rec_half    <= info_q[78];
            rec_frac    <= info_q[77:70];
        end else if ((state == IDLE || state == ROLLING) && !scan_busy) begin
            rec_start   <= (wptr - count[14:0]) & seg_mask;
            rec_len     <= count;
            rec_trig    <= count;
            rec_trig_ok <= 1'b0;
            rec_half    <= 1'b0;
            rec_frac    <= 8'd0;
        end

        case (ra)
            `R_ACQ_STATUS:  rd <= {7'd0, finish, hold, scan_busy, valid, triggered, 1'b0, state};
            `R_ACQ_TRIGPOS: rd <= rec_trig;
            `R_ACQ_FRAC:    rd <= {rec_trig_ok, 6'd0, rec_half, rec_frac};
            `R_ACQ_SEG:     rd <= {2'd0, seg, 2'd0, seg_sel};
            `R_ACQ_COUNT:   rd <= captures;
            `R_ACQ_LEN:     rd <= rec_len;
            `R_ACQ_TIME0:   rd <= info_q[30:15];
            `R_ACQ_TIME1:   rd <= info_q[46:31];
            `R_ACQ_TIME2:   rd <= info_q[62:47];
            default:        rd <= 16'd0;
        endcase

        if (rst) begin
            state <= IDLE;
            m_st <= 11'd0;
            div_st <= 32'd1;
            div <= 32'd1;
            pre_st <= 16'd16384;
            post_st <= 16'd16384;
            auto_st <= 32'd2500000;         // 20 ms
            hold_st <= 32'd0;
            {seg_log2, sweep, roll, ilv, one_ch, one, mode} <= 11'd0;
            seg <= 6'd0;
            seg_sel <= 6'd0;
            seg_last <= 6'd0;
            wptr <= 15'd0;
            count <= 16'd0;
            valid <= 1'b0;
            triggered <= 1'b0;
            finish <= 1'b0;
            hold <= 1'b0;
            cmd_force <= 1'b0;
            captures <= 16'd0;
            now <= 48'd0;
            hold_left <= 32'd0;
            mem_we <= 1'b0;
            auto_on <= 1'b0;
            auto_hit <= 1'b0;
            scan_req <= 1'b0;
            prep <= 4'd0;
        end
    end
endmodule
