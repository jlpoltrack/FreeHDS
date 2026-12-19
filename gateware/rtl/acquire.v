// One capture: windows of samples into a ring until DELAY + POST words from the trigger's on are in (roll: without
// end), every setting taken at the start. Samples are delayed to meet the trigger; docs/gateware-registers.md: formats.
`include "fh_regs.vh"
module acquire #(parameter AW = 15) (
    input                   clk,
    input                   rst,
    input                   wr,
    input             [7:0] wa,
    input            [15:0] wd,
    input             [7:0] ra,
    input                   rd_end,         // a read has ended: ACQ_COUNT's halves
    input                   rd_busy,        // a read is under way at ra
    input                   p_busy,         // a trace pass reads half p_bank (or, not p_split, all of the record)
    input                   p_split,
    input                   p_bank,
    output reg       [15:0] rd,
    input signed      [7:0] s_a,
    input signed      [7:0] s_b,
    output reg              we,
    output         [AW-1:0] waddr,
    output reg       [15:0] wdata,
    // The record shown and read: the last complete one, kept in its half of the ring while the next fits the other
    output reg     [AW-1:0] first,      // the ring address of its oldest word
    output reg              rec_ok,     // there is one
    output reg              rec_split,  // it sits in half rec_bank: readers' addresses wrap inside it
    output reg              rec_bank,
    output reg              rec_one,    // its format, for the traces
    output reg              rec_hires,
    output reg              rec_src,
    output reg              rec_peak,
    output           [7:0]  hyst_now,   // TRG_HYST as written, for the frequency counters
    output reg       [AW:0] rec_len,    // its words (roll: the ring's)
    output reg              rec_wrap,   // roll, the ring written through: its words run on across its end
    output reg              rec_new,    // one clock: the shown record changed (completed, or a begin wrote over it)
    output reg              w_begin,    // one clock: a capture begins writing, into half w_bank or (not w_split) all
    output                  w_split,
    output                  w_bank
);
    localparam IDLE = 3'd0, PREP = 3'd1, FILL = 3'd2, ARMED = 3'd3, POST = 3'd4, DONE = 3'd5;
    localparam [16:0] SIZE = 17'd1 << AW;

    // As written, and as the running capture uses them
    reg [6:0]  mode_w;
    reg [4:0]  shift_w, shift;
    reg [23:0] div_w, div;
    reg [15:0] pre_w, post_w;
    reg [23:0] delay_w;
    reg [31:0] wait_w;
    reg [12:0] trg_w, trg;                  // bits 1:0 edge, 2 channel, 6:4 kind, 12:8 AC
    reg [7:0]  level_w, level, hyst_w, hyst, level2_w, level2;
    assign hyst_now = hyst_w;
    reg [1:0]  cond_w, cond;
    reg [31:0] t1_w, t1, t2_w, t2, hold_w, hold;
    reg [15:0] count_w, count;
    reg        one, ilv, peak, src, auto_on, hires, roll;
    reg        wsplit, wbank, ready_d;      // this capture writes half wbank only; the last clock's ready
    reg [AW-1:0] cfirst, wpos;              // this capture's oldest word and write address, in its ring
    assign waddr = wsplit ? {wbank, wpos[AW-2:0]} : wpos;
    assign {w_split, w_bank} = {wsplit, wbank};
    reg [31:0] written;                     // words since the start
    reg [31:0] cnt;                         // written, still while COUNT0 is read
    reg [15:0] cnt_hi;                      // and its high half, as COUNT0's read ends

    reg [2:0]  state, prep;
    reg        start, stop, force_now, refused, real_trg, lane_b;
    reg [16:0] total;
    reg        started;                     // one clock after start: refused is known
    wire       begin_now = started && !refused;
    reg [24:0] sub, trg_sub;        // clocks since the window's first
    wire       run = state == FILL || state == ARMED || state == POST;

    wire       fire, fire_b, busy;
    wire       unused_trg = &{1'b0, trg[7], trg[3]};    // free bits of TRG_MODE
    wire [7:0] back;
    reg        auto_hit;
    wire accept = state == ARMED && !stop && (fire || force_now || auto_hit);
    // The trigger forgets until a clock before the first window: its pipeline is longer than the samples'
    trigger trg_i (.clk(clk), .clear(rst || (state == PREP && prep != 3'd0)), .edge_sel(trg[1:0]), .src(trg[2]),
                   .ilv(ilv),
                   .kind(trg[6:4]),
                   .cond(cond), .ac(trg[12:8]), .level(level), .level2(level2), .hyst(hyst), .t1(t1), .t2(t2),
                   .hold(hold), .count(count), .s_a(s_a), .s_b(s_b), .fire(fire), .fire_b(fire_b), .accept(accept),
                   .back(back), .busy(busy));

    // The trigger's 5 clocks; lo and hi are the smaller and larger of both lanes when they are one signal
    reg signed [7:0] a1, b1, a3, b3, a4, b4, a2, b2, a, b, lo, hi;
    wire signed [7:0] x2 = src ? b2 : a2;
    wire b_less = b2 < a2;
    always @(posedge clk) begin
        a1 <= s_a;
        b1 <= s_b;
        a3 <= a1;
        b3 <= b1;
        a4 <= a3;
        b4 <= b3;
        a2 <= a4;
        b2 <= b4;
        a  <= one ? x2 : a2;
        b  <= b2;
        lo <= (ilv && b_less) ? b2 : one ? x2 : a2;
        hi <= (ilv && !b_less) ? b2 : one ? x2 : a2;
    end

    // Windows
    reg  [23:0]   left;
    reg           last, half, fresh, full, twice;   // last clock of a half window; fresh: the half's first
    reg  [AW-1:0] win;                      // the ring address of this window's first word
    wire          pair = (peak || hires) && !one;   // two words a window
    wire          win_end = last && (half || !twice);
    wire [1:0]    words = pair ? 2'd2 : 2'd1;
    reg  [15:0]   pre_n, post_n;
    wire [15:0]   tot_n = pre_n + post_n;                     // the record's words: at most SIZE, more is refused
    reg           waiting;                    // a begun capture waits in PREP for the pass reading where it would write
    reg           n_split;                    // the capture fits half the ring: set at its start, off the bus's path
    wire          n_bank  = n_split && rec_ok && rec_split && !rec_bank;
    wire          clash   = p_busy && (!n_split || !p_split || n_bank == p_bank);
    // a waiting begin goes when the pass is done; a new start or a stop drops it
    wire          go_w    = (begin_now || (waiting && !start && !(stop && state != DONE))) && !clash;
    reg  [15:0]   need, remain;             // words still to come before arming, and from the trigger's window on
    // The delay, in windows: DELAY words before POST's count begins; dly while they run (state POST)
    reg  [23:0]   dwin, dleft;
    reg           dw0, dw1, dw2, d1, dly;   // dwin is 0, 1, 2; dleft is 1
    reg  [AW-1:0] back_n;                   // PRE less DELAY: the trigger's word less the record's first
    wire          pair_w = (mode_w[2] || mode_w[5]) && mode_w[1:0] == 2'd0;
    wire [23:0]   dwin_w = pair_w ? {1'b0, delay_w[23:1]} : delay_w;
    wire [15:0]   base = remain, less = base - {14'd0, words};     // remain is post_n until the trigger (timing)
    wire [15:0]   after = win_end ? less : base;    // win_end only chooses: it comes late in the clock
    wire          after0 = win_end ? less == 16'd0 : base == 16'd0;
    reg  [31:0]   wait_n;

    initial begin                           // as the reset sets them
        div_w  = 24'd1;
        post_w = SIZE[15:0];
        wait_w = 32'd2500000;
        hyst_w = 8'd12;
        count_w = 16'd1;
        prep   = 3'd7;
        fresh  = 1'b1;
        {delay_w, dwin, dleft, dw0, dw1, dw2, d1, dly} = {72'd0, 5'b10000};
        back_n = {AW{1'b0}};
    end

    // Peak detect
    reg signed [7:0] amin, amax, bmin, bmax, held;
    wire       open = fresh && !half;
    wire signed [7:0] alo = (open || lo < amin) ? lo : amin, ahi = (open || hi > amax) ? hi : amax;
    wire signed [7:0] blo = (open || b < bmin) ? b : bmin,   bhi = (open || b > bmax) ? b : bmax;
    reg        more;
    reg [15:0] second;

    // High resolution: a window's sum, rounded, shifted right by SHIFT and clipped to 16 bits, three clocks later
    reg  signed [32:0] sa, sb;
    reg  signed [33:0] ha, hb, ra_, rb_, rnd;
    reg  signed [33:0] qa, qb;
    reg  [AW-1:0] hw, hw1, hw2;
    reg           hgo, hgo1, hgo2;
    wire          ready = state == DONE && !busy && !hgo && !hgo1 && !hgo2 && !more;  // every word written
    wire signed [8:0]  inc_a = ilv ? lo + hi : $signed({a[7], a});
    wire signed [32:0] sum_a = (open ? 33'sd0 : sa) + {{24{inc_a[8]}}, inc_a};
    wire signed [32:0] sum_b = (open ? 33'sd0 : sb) + {{25{b[7]}}, b};
    initial begin
        {second, hw, hw1, hw2, hgo, hgo1, hgo2} = {16'd0, {(3 * AW){1'b0}}, 3'd0};
        {sa, sb, ha, hb, ra_, rb_, qa, qb, rnd} = {66'd0, 238'd0};
        {we, wpos, wdata} = {1'b0, {AW{1'b0}}, 16'd0};
        {first, cfirst, rec_ok, rec_split, rec_bank, rec_one, rec_hires, rec_src, rec_peak} = {{(2 * AW){1'b0}}, 7'd0};
        rec_len = {(AW + 1){1'b0}};
        {rec_new, w_begin, waiting, n_split, rec_wrap} = 5'b00000;
        {wsplit, wbank, ready_d} = 3'd0;
        {cnt, cnt_hi} = 48'd0;
    end
    function [15:0] clip(input signed [33:0] v);
        clip = v > 34'sd32767 ? 16'h7FFF : v < -34'sd32768 ? 16'h8000 : v[15:0];
    endfunction

    always @(posedge clk) begin
        start <= 1'b0;
        stop  <= 1'b0;
        started <= start && !rst;
        if (wr) case (wa)
            `R_ACQ_CMD: begin
                start <= wd[0];
                stop  <= wd[1];
                if (wd[2]) force_now <= 1'b1;
            end
            `R_ACQ_MODE:  mode_w <= wd[6:0];
            `R_ACQ_SHIFT: shift_w <= wd[4:0];
            `R_ACQ_DIV0:  div_w[15:0] <= wd;
            `R_ACQ_DIV1:  div_w[23:16] <= wd[7:0];
            `R_ACQ_PRE:   pre_w <= wd;
            `R_ACQ_POST:  post_w <= wd;
            `R_ACQ_DELAY0: delay_w[15:0] <= wd;
            `R_ACQ_DELAY1: delay_w[23:16] <= wd[7:0];
            `R_ACQ_WAIT0: wait_w[15:0] <= wd;
            `R_ACQ_WAIT1: wait_w[31:16] <= wd;
            `R_TRG_MODE:  trg_w <= wd[12:0];
            `R_TRG_LEVEL2: level2_w <= wd[7:0];
            `R_TRG_COND:  cond_w <= wd[1:0];
            `R_TRG_T1_0:  t1_w[15:0] <= wd;
            `R_TRG_T1_1:  t1_w[31:16] <= wd;
            `R_TRG_T2_0:  t2_w[15:0] <= wd;
            `R_TRG_T2_1:  t2_w[31:16] <= wd;
            `R_TRG_HOLD0: hold_w[15:0] <= wd;
            `R_TRG_HOLD1: hold_w[31:16] <= wd;
            `R_TRG_COUNT: count_w <= wd;
            `R_TRG_LEVEL: level_w <= wd[7:0];
            `R_TRG_HYST:  hyst_w <= wd[7:0];
            default: ;
        endcase
        total <= {1'b0, pre_w} + {1'b0, post_w};

        // The memory's write side
        we   <= 1'b0;
        more <= 1'b0;
        hgo  <= 1'b0;
        hgo1 <= hgo;
        hgo2 <= hgo1;
        if (more) begin
            we    <= 1'b1;
            wpos  <= wpos + 1'b1;
            wdata <= second;
        end
        if (we) written <= written + 32'd1;
        if (roll && written[AW]) rec_wrap <= 1'b1;      // every address written; cleared as a capture writes over
        if (!(rd_busy && ra == `R_ACQ_COUNT0) || rd_end) cnt <= written;    // held only through 1E's own read
        if (ra == `R_ACQ_COUNT0 && rd_end) cnt_hi <= cnt[31:16];
        ra_ <= ha + rnd;
        rb_ <= hb + rnd;
        hw1 <= hw;
        qa  <= ra_ >>> shift;
        qb  <= rb_ >>> shift;
        hw2 <= hw1;
        if (hgo2) begin
            we     <= 1'b1;
            wpos   <= hw2;
            wdata  <= clip(qa);
            second <= clip(qb);
            more   <= pair;
        end
        if (run) begin
            if (fresh && !half) held <= a;
            sa <= sum_a;
            sb <= sum_b;
            if (hires && win_end) begin
                ha  <= {sum_a[32], sum_a};
                hb  <= {sum_b[32], sum_b};
                hw  <= win;
                hgo <= 1'b1;
            end
            if (!hires && (peak ? win_end : (fresh && (half || !twice)))) begin
                we    <= 1'b1;
                wpos  <= win;
                wdata <= peak ? (one ? {ahi, alo} : {blo, alo}) : twice ? {a, held} : {b, a};
                more  <= pair;
            end
            if (!hires) second <= {bhi, ahi};
            amin <= alo;
            amax <= ahi;
            bmin <= blo;
            bmax <= bhi;

            fresh <= last;
            last  <= last ? div == 24'd1 : left == 24'd1;
            left  <= last ? div - 24'd1 : left - 24'd1;
            if (last) half <= twice && !half;
            sub   <= win_end ? 25'd0 : sub + 25'd1;
            if (win_end) win <= win + {{(AW-2){1'b0}}, words};
        end

        case (state)
            PREP: begin                             // the trigger's limits and the samples settle
                if (!waiting) prep <= prep - 3'd1;
                twice <= hires ? !one : (one && !full) || peak;
                fresh <= 1'b1;
                half  <= 1'b0;
                last  <= div == 24'd1;
                left  <= div - 24'd1;
                sub   <= 25'd0;
                need  <= pre_n;
                if (prep == 3'd0) state <= pre_n == 16'd0 && !roll ? ARMED : FILL;
            end
            FILL: if (win_end && !roll) begin
                need <= need - {14'd0, words};
                if (need == {14'd0, words}) state <= ARMED;
            end
            ARMED: begin
                wait_n   <= wait_n - 32'd1;
                auto_hit <= auto_on && wait_n == 32'd0;
                if (accept) begin
                    cfirst   <= win - back_n;
                    trg_sub  <= sub;
                    real_trg <= fire;
                    lane_b   <= fire && fire_b;
                    remain   <= dw0 ? after : post_n;
                    state    <= dw0 && after0 ? DONE : POST;
                    // the trigger's window is the delay's first; a delay of one window ends with it
                    dly      <= !dw0 && !(win_end && dw1);
                    dleft    <= win_end ? dwin - 24'd1 : dwin;
                    d1       <= win_end ? dw2 : dw1;
                end
            end
            POST: if (dly) begin
                if (win_end) begin
                    dleft <= dleft - 24'd1;
                    d1    <= dleft == 24'd2;
                    if (d1) dly <= 1'b0;
                end
            end else begin
                remain <= after;
                if (after0) state <= DONE;
            end
            default: ;
        endcase

        if (stop && state != DONE) {state, waiting} <= {IDLE, 1'b0};
        if (start) begin
            state <= IDLE;
            refused <= div_w == 24'd0 || mode_w[1:0] == 2'd3 || trg_w[6:4] == 3'd7 || (mode_w[2] && mode_w[5]) ||
                       (!mode_w[6] && (total > SIZE || post_w == 16'd0 ||  // roll uses no PRE, POST and DELAY
                                       (pair_w && (pre_w[0] || post_w[0] || delay_w[0]))));
            {auto_on, src, peak} <= {mode_w[4], mode_w[3] && mode_w[0], mode_w[2]};
            {roll, hires} <= mode_w[6:5];
            n_split <= !mode_w[6] && {1'b0, pre_w} + {1'b0, post_w} <= SIZE >> 1;
            shift   <= shift_w;
            rnd     <= shift_w == 5'd0 ? 34'sd0 : 34'sd1 <<< (shift_w - 5'd1);
            written <= 32'd0;
            {cnt, cnt_hi} <= 48'd0;
            cfirst  <= {AW{1'b0}};
            {we, more, hgo, hgo1, hgo2} <= 5'b00000;   // nothing of the last capture is written into this one
            one    <= mode_w[1:0] != 2'd0;
            ilv    <= mode_w[1:0] == 2'd2;
            full   <= mode_w[1:0] == 2'd2 && !mode_w[2] && div_w == 24'd1;
            div    <= div_w;
            pre_n  <= pre_w;
            post_n <= post_w;
            remain <= post_w;
            back_n <= pre_w[AW-1:0] - delay_w[AW-1:0];
            dwin   <= dwin_w;
            {dw0, dw1, dw2} <= {dwin_w == 24'd0, dwin_w == 24'd1, dwin_w == 24'd2};
            wait_n <= wait_w;
            trg    <= trg_w;
            level  <= level_w;
            hyst   <= hyst_w;
            level2 <= level2_w;
            cond   <= cond_w;
            t1     <= t1_w;
            t2     <= t2_w;
            hold   <= hold_w;
            count  <= count_w;
            win    <= {AW{1'b0}};
            prep   <= 3'd7;
            real_trg  <= 1'b0;
            auto_hit  <= 1'b0;
            force_now <= 1'b0;
        end
        w_begin <= go_w;
        if (begin_now) state <= PREP;
        if (begin_now || waiting) waiting <= clash && !start && !(stop && state != DONE);
        if (go_w) begin
            wsplit <= n_split;
            wbank  <= n_bank;
            if (!n_split || !rec_ok || !rec_split) begin                    // the shown record is written over
                rec_ok <= roll;                                             // roll shows the ring as it fills
                {first, rec_split, rec_bank, rec_wrap} <= {{AW{1'b0}}, 3'b000};
                {rec_one, rec_hires, rec_src, rec_peak} <= {one, hires, src, peak};
                rec_len <= SIZE[AW:0];
            end
        end
        ready_d <= ready;
        rec_new <= (ready && !ready_d) || (go_w && (!n_split || !rec_ok || !rec_split));
        if (ready && !ready_d) begin                                        // complete: shown and read from now
            first <= wsplit ? {wbank, cfirst[AW-2:0]} : cfirst;
            {rec_ok, rec_split, rec_bank} <= {1'b1, wsplit, wbank};
            {rec_one, rec_hires, rec_src, rec_peak} <= {one, hires, src, peak};
            rec_len <= tot_n[AW:0];
        end

        case (ra)
            `R_ACQ_MODE:   rd <= {9'd0, mode_w};
            `R_ACQ_SHIFT:  rd <= {11'd0, shift_w};
            `R_ACQ_COUNT0: rd <= cnt[15:0];
            `R_ACQ_COUNT1: rd <= cnt_hi;
            `R_ACQ_DIV0:   rd <= div_w[15:0];
            `R_ACQ_DIV1:   rd <= {8'd0, div_w[23:16]};
            `R_ACQ_PRE:    rd <= pre_w;
            `R_ACQ_POST:   rd <= post_w;
            `R_ACQ_DELAY0: rd <= delay_w[15:0];
            `R_ACQ_DELAY1: rd <= {8'd0, delay_w[23:16]};
            `R_ACQ_WAIT0:  rd <= wait_w[15:0];
            `R_ACQ_WAIT1:  rd <= wait_w[31:16];
            `R_ACQ_STATUS: rd <= {10'd0, refused, real_trg, ready, state};
            `R_ACQ_FRAC:   rd <= {7'd0, lane_b, back};
            `R_ACQ_SUB0:   rd <= trg_sub[15:0];
            `R_ACQ_SUB1:   rd <= {7'd0, trg_sub[24:16]};
            `R_TRG_MODE:   rd <= {3'd0, trg_w};
            `R_TRG_LEVEL2: rd <= {{8{level2_w[7]}}, level2_w};
            `R_TRG_COND:   rd <= {14'd0, cond_w};
            `R_TRG_T1_0:   rd <= t1_w[15:0];
            `R_TRG_T1_1:   rd <= t1_w[31:16];
            `R_TRG_T2_0:   rd <= t2_w[15:0];
            `R_TRG_T2_1:   rd <= t2_w[31:16];
            `R_TRG_HOLD0:  rd <= hold_w[15:0];
            `R_TRG_HOLD1:  rd <= hold_w[31:16];
            `R_TRG_COUNT:  rd <= count_w;
            `R_TRG_LEVEL:  rd <= {{8{level_w[7]}}, level_w};
            `R_TRG_HYST:   rd <= {8'd0, hyst_w};
            default:       rd <= 16'd0;
        endcase

        if (rst) begin
            state  <= IDLE;
            waiting <= 1'b0;
            mode_w <= 7'd0;
            shift_w <= 5'd0;
            written <= 32'd0;
            cnt     <= 32'd0;
            cnt_hi  <= 16'd0;
            hgo   <= 1'b0;
            hgo1  <= 1'b0;
            hgo2  <= 1'b0;
            div_w  <= 24'd1;
            pre_w  <= 16'd0;
            post_w <= SIZE[15:0];
            delay_w <= 24'd0;
            dly    <= 1'b0;
            wait_w <= 32'd2500000;          // 20 ms
            trg_w  <= 13'd0;
            level2_w <= 8'd0;
            cond_w <= 2'd0;
            t1_w   <= 32'd0;
            t2_w   <= 32'd0;
            hold_w <= 32'd0;
            count_w <= 16'd1;
            level_w <= 8'd0;
            hyst_w  <= 8'd12;               // stock's
            refused   <= 1'b0;
            real_trg  <= 1'b0;
            lane_b    <= 1'b0;
            trg_sub   <= 25'd0;
            force_now <= 1'b0;
            start <= 1'b0;
            stop  <= 1'b0;
            we    <= 1'b0;
            more  <= 1'b0;
            {first, cfirst, rec_ok, rec_wrap} <= {{(2 * AW){1'b0}}, 2'b00};
            prep  <= 3'd7;
            fresh <= 1'b1;
        end
    end
endmodule
