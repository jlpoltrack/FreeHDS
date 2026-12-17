// One capture: windows of samples into a ring, until POST words from the trigger's window on are in.
// A window is one word (two with peak detect on two channels) and lasts DIV clocks, or 2 x DIV where a word needs two
// samples. The samples are delayed to meet the trigger, so "this clock's sample" is the one fire speaks of.
// Every setting is taken over at the start. docs/gateware-registers.md has the formats.
`include "fh_regs.vh"
module acquire #(parameter AW = 15) (
    input                   clk,
    input                   rst,
    input                   wr,
    input             [7:0] wa,
    input            [15:0] wd,
    input             [7:0] ra,
    output reg       [15:0] rd,
    input signed      [7:0] s_a,
    input signed      [7:0] s_b,
    output reg              we,
    output reg     [AW-1:0] waddr,
    output reg       [15:0] wdata,
    output reg     [AW-1:0] first       // the ring address of the record's oldest word
);
    localparam IDLE = 3'd0, PREP = 3'd1, FILL = 3'd2, ARMED = 3'd3, POST = 3'd4, DONE = 3'd5;
    localparam [16:0] SIZE = 17'd1 << AW;

    // As written, and as the running capture uses them
    reg [4:0]  mode_w;
    reg [23:0] div_w, div;
    reg [15:0] pre_w, post_w;
    reg [31:0] wait_w;
    reg [2:0]  trg_w, trg;
    reg [7:0]  level_w, level, hyst_w, hyst;
    reg        one, ilv, peak, src, auto_on;

    reg [2:0]  state, prep;
    reg        start, stop, force_now, refused, real_trg, lane_b;
    reg [16:0] total;
    reg        started;                     // one clock after start: refused is known
    wire       begin_now = started && !refused;
    reg [24:0] sub, trg_sub;        // clocks since the window's first
    wire       run = state == FILL || state == ARMED || state == POST;

    wire       fire, fire_b, busy;
    wire [7:0] back;
    reg        auto_hit;
    wire accept = state == ARMED && !stop && (fire || force_now || auto_hit);
    trigger trg_i (.clk(clk), .clear(state == PREP), .edge_sel(trg[1:0]), .src(trg[2]), .ilv(ilv), .level(level),
                   .hyst(hyst), .s_a(s_a), .s_b(s_b), .fire(fire), .fire_b(fire_b), .accept(accept), .back(back),
                   .busy(busy));

    // The trigger's 3 clocks; lo and hi are the smaller and larger of both lanes when they are one signal
    reg signed [7:0] a1, b1, a2, b2, a, b, lo, hi;
    wire signed [7:0] x2 = src ? b2 : a2;
    wire b_less = b2 < a2;
    always @(posedge clk) begin
        a1 <= s_a;
        b1 <= s_b;
        a2 <= a1;
        b2 <= b1;
        a  <= one ? x2 : a2;
        b  <= b2;
        lo <= (ilv && b_less) ? b2 : one ? x2 : a2;
        hi <= (ilv && !b_less) ? b2 : one ? x2 : a2;
    end

    // Windows
    reg  [23:0]   left;
    reg           last, half, fresh, full, twice;   // last clock of a half window; fresh: the half's first
    reg  [AW-1:0] win;                      // the ring address of this window's first word
    wire          pair = peak && !one;      // two words a window
    wire          win_end = last && (half || !twice);
    wire [1:0]    words = pair ? 2'd2 : 2'd1;
    reg  [15:0]   pre_n, post_n;
    reg  [15:0]   need, remain;             // words still to come before arming, and from the trigger's window on
    wire [15:0]   step = {14'd0, win_end ? words : 2'd0};
    wire [15:0]   after = (state == ARMED ? post_n : remain) - step;
    reg  [31:0]   wait_n;

    initial begin                           // as the reset sets them
        div_w  = 24'd1;
        post_w = SIZE[15:0];
        wait_w = 32'd2500000;
        hyst_w = 8'd12;
        prep   = 3'd7;
        fresh  = 1'b1;
    end

    // Peak detect
    reg signed [7:0] amin, amax, bmin, bmax, held;
    wire       open = fresh && !half;
    wire signed [7:0] alo = (open || lo < amin) ? lo : amin, ahi = (open || hi > amax) ? hi : amax;
    wire signed [7:0] blo = (open || b < bmin) ? b : bmin,   bhi = (open || b > bmax) ? b : bmax;
    reg        more;
    reg [15:0] second;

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
            `R_ACQ_MODE:  mode_w <= wd[4:0];
            `R_ACQ_DIV0:  div_w[15:0] <= wd;
            `R_ACQ_DIV1:  div_w[23:16] <= wd[7:0];
            `R_ACQ_PRE:   pre_w <= wd;
            `R_ACQ_POST:  post_w <= wd;
            `R_ACQ_WAIT0: wait_w[15:0] <= wd;
            `R_ACQ_WAIT1: wait_w[31:16] <= wd;
            `R_TRG_MODE:  trg_w <= wd[2:0];
            `R_TRG_LEVEL: level_w <= wd[7:0];
            `R_TRG_HYST:  hyst_w <= wd[7:0];
            default: ;
        endcase
        total <= {1'b0, pre_w} + {1'b0, post_w};

        // The memory's write side
        we   <= 1'b0;
        more <= 1'b0;
        if (more) begin
            we    <= 1'b1;
            waddr <= waddr + 1'b1;
            wdata <= second;
        end
        if (run) begin
            if (fresh && !half) held <= a;
            if (peak ? win_end : (fresh && (half || !twice))) begin
                we    <= 1'b1;
                waddr <= win;
                wdata <= peak ? (one ? {ahi, alo} : {blo, alo}) : twice ? {a, held} : {b, a};
                more  <= pair;
            end
            second <= {bhi, ahi};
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
                prep  <= prep - 3'd1;
                twice <= (one && !full) || peak;
                fresh <= 1'b1;
                half  <= 1'b0;
                last  <= div == 24'd1;
                left  <= div - 24'd1;
                sub   <= 25'd0;
                need  <= pre_n;
                if (prep == 3'd0) state <= pre_n == 16'd0 ? ARMED : FILL;
            end
            FILL: if (win_end) begin
                need <= need - step;
                if (need == step) state <= ARMED;
            end
            ARMED: begin
                wait_n   <= wait_n - 32'd1;
                auto_hit <= auto_on && wait_n == 32'd0;
                if (accept) begin
                    first    <= win - pre_n[AW-1:0];
                    trg_sub  <= sub;
                    real_trg <= fire;
                    lane_b   <= fire && fire_b;
                    remain   <= after;
                    state    <= after == 16'd0 ? DONE : POST;
                end
            end
            POST: begin
                remain <= after;
                if (after == 16'd0) state <= DONE;
            end
            default: ;
        endcase

        if (stop && state != DONE) state <= IDLE;
        if (start) begin
            state <= IDLE;
            refused <= total > SIZE || post_w == 16'd0 || div_w == 24'd0 || mode_w[1:0] == 2'd3 ||
                       (mode_w[2] && mode_w[1:0] == 2'd0 && (pre_w[0] || post_w[0]));
            {auto_on, src, peak} <= {mode_w[4], mode_w[3] && mode_w[0], mode_w[2]};
            one    <= mode_w[1:0] != 2'd0;
            ilv    <= mode_w[1:0] == 2'd2;
            full   <= mode_w[1:0] == 2'd2 && !mode_w[2] && div_w == 24'd1;
            div    <= div_w;
            pre_n  <= pre_w;
            post_n <= post_w;
            wait_n <= wait_w;
            trg    <= trg_w;
            level  <= level_w;
            hyst   <= hyst_w;
            win    <= {AW{1'b0}};
            prep   <= 3'd7;
            real_trg  <= 1'b0;
            auto_hit  <= 1'b0;
            force_now <= 1'b0;
        end
        if (begin_now) state <= PREP;

        case (ra)
            `R_ACQ_MODE:   rd <= {11'd0, mode_w};
            `R_ACQ_DIV0:   rd <= div_w[15:0];
            `R_ACQ_DIV1:   rd <= {8'd0, div_w[23:16]};
            `R_ACQ_PRE:    rd <= pre_w;
            `R_ACQ_POST:   rd <= post_w;
            `R_ACQ_WAIT0:  rd <= wait_w[15:0];
            `R_ACQ_WAIT1:  rd <= wait_w[31:16];
            `R_ACQ_STATUS: rd <= {10'd0, refused, real_trg, state == DONE && !busy, state};
            `R_ACQ_FRAC:   rd <= {7'd0, lane_b, back};
            `R_ACQ_SUB0:   rd <= trg_sub[15:0];
            `R_ACQ_SUB1:   rd <= {7'd0, trg_sub[24:16]};
            `R_TRG_MODE:   rd <= {13'd0, trg_w};
            `R_TRG_LEVEL:  rd <= {{8{level_w[7]}}, level_w};
            `R_TRG_HYST:   rd <= {8'd0, hyst_w};
            default:       rd <= 16'd0;
        endcase

        if (rst) begin
            state  <= IDLE;
            mode_w <= 5'd0;
            div_w  <= 24'd1;
            pre_w  <= 16'd0;
            post_w <= SIZE[15:0];
            wait_w <= 32'd2500000;          // 20 ms
            trg_w  <= 3'd0;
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
            first <= {AW{1'b0}};
            prep  <= 3'd7;
            fresh <= 1'b1;
        end
    end
endmodule
