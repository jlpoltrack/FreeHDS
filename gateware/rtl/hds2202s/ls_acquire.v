// Captures: windows of samples into a ring until DELAY + POST words from the trigger's on are in (roll: without end);
// one a start, or with REPEAT one after another, every setting taken at the start. docs/gateware-registers.md: formats.
// Segments: each record in a slot of its own, with a table entry. A region is (mask, base): addresses wrap in the mask.
// acquire.v's counterpart for the HDS2202S: a clock brings eight samples of each lane, with ACQ_FAST a record keeps up to
// all of them. Without interleaved lanes (nor averaging where LS_AVERAGE is 0): a start that asks for one is refused.
`include "ls_regs.vh"
// ORDERS as acquire.v's, 1 or 3: high resolution is here only with CIC2, and its plain sum then comes from cic.v too
module ls_acquire #(parameter AW = 15, parameter [2:0] ORDERS = `FH_HIRES_ORDERS, parameter AVERAGE = `LS_AVERAGE) (
    input                   clk,
    input                   rst,
    input                   wr,
    input             [7:0] wa,
    input            [15:0] wd,
    input             [7:0] ra,
    input                   rd_end,         // a read has ended: ACQ_COUNT's halves
    input                   rd_busy,        // a read is under way at ra
    input                   gen_cycle,      // the generator's cycle, a source of triggers
    output reg              trg_out,        // one clock: a capture took a real or a forced trigger
    input                   p_busy,         // a trace pass reads the region below
    input          [AW-1:0] p_mask,
    input          [AW-1:0] p_base,
    output reg       [15:0] rd,
    input            [63:0] s_a,        // each lane's samples, the clock's oldest in bits 7:0
    input            [63:0] s_b,
    output reg              we,
    output reg        [1:0] wlg,        // 2^wlg words are written: one from wdata, more from wwide (ls_record_mem.v)
    output         [AW-1:0] waddr,
    output           [15:0] wdata,
    output reg      [127:0] wwide,
    // The record shown and read: the last complete one, kept in its half of the ring while the next fits the other
    output reg     [AW-1:0] first,      // the ring address of its oldest word
    output reg              rec_ok,     // there is one
    output reg     [AW-1:0] rec_mask,   // readers' addresses wrap inside its region
    output reg     [AW-1:0] rec_base,
    output reg              rec_one,    // its format, for the traces
    output reg              rec_hires,
    output reg              rec_src,
    output reg              rec_peak,
    output reg        [8:0] rec_unit,   // a count in its points: 256, or the samples a high-resolution value takes if fewer
    output           [7:0]  hyst_now,   // TRG_HYST as written, for the frequency counters
    output reg       [AW:0] rec_len,    // its words (roll: the ring's)
    output reg              rec_wrap,   // roll, the ring written through: its words run on across its end
    output reg              rec_new,    // one clock: the shown record changed (completed, or a begin wrote over it)
    output reg              w_begin,    // one clock: a capture begins writing, into the region below
    output         [AW-1:0] w_mask,
    output         [AW-1:0] w_base,
    output signed    [10:0] rec_place,  // the shown record's trigger past its word's start, 1/256 point (ls_trig_place.v)
    output                  rec_placed, // it is: a few clocks after the record completed
    output                  more_to_come,   // captures repeat: the shown record isn't the last
    output                  v_req,      // averaging's reads: record_port's third side
    output         [AW-1:0] v_addr,
    input                   v_gnt,
    input                   v_val,
    input            [15:0] rdata
);
    localparam IDLE = 3'd0, PREP = 3'd1, FILL = 3'd2, ARMED = 3'd3, POST = 3'd4, DONE = 3'd5;
    localparam [16:0] SIZE = 17'd1 << AW;
    localparam [AW-1:0] ALL = {AW{1'b1}}, HALF = ALL >> 1;
    reg  rec_split, rec_bank;               // it sits in half rec_bank

    // As written, and as the running capture uses them
    reg [9:0]  mode_w;                      // bit 8: segments, 9: averaging
    // Faster than DIV 1: 250, 500 or 1000 MSa/s (1-3), every clock a window of 1 to 8 words (docs/hds2202s.md). With
    // eight the trigger's place is told among the clock's eight samples, and plain edges are looked for in all of them
    reg        eight_w, eight;
    reg [1:0]  fast_w, fast;
    wire       eight_n = eight_w || fast_w != 2'd0;
    localparam CIC = ORDERS != 3'b001;
    reg [5:0]  shift_w, shift;
    reg [1:0]  order_w;                     // the filter: 0 the plain sum, 1 CIC2
    reg        hires, cic2, cic_bad;
    reg        settles, settle;             // CIC2: a window fills it before the first word
    reg [23:0] div_w, div;
    reg [15:0] pre_w, post_w;
    reg [23:0] delay_w;
    reg [31:0] wait_w;
    reg [12:0] trg_w, trg;                  // bits 1:0 edge, 2 channel, 3 generator, 6:4 kind, 12:8 AC
    reg [7:0]  level_w, level, hyst_w, hyst, level2_w, level2;
    assign hyst_now = hyst_w;
    reg [1:0]  cond_w, cond;
    reg [31:0] t1_w, t1, t2_w, t2, hold_w, hold;
    reg [15:0] count_w, count;
    reg        one, peak, src, auto_on, roll;
    reg        repeats, cont;               // a capture after each; this one follows the last by itself
    reg        wsplit, wbank, ready_d;      // this capture writes half wbank only; the last clock's ready
    reg [AW-1:0] wmask, wbase;              // its region
    reg [AW-1:0] cfirst, wpos;              // its oldest word, to be wrapped, and the write address
    assign waddr = wpos;
    reg        wall;                        // this begin gives up all of the memory, whatever it writes first
    assign {w_mask, w_base} = {wmask | {AW{wall}}, wbase & ~{AW{wall}}};

    // Segments: as written, as the run uses them, and the table
    reg [7:0]  n_w, n, n_less;              // N; one less
    reg [2:0]  k_w, k, rec_k;               // the slot's words: 128 << k; the shown segment's
    reg        ring_w, ring, seg, seg_bad, rec_seg;
    reg [7:0]  slot;                        // the next capture's, and where it starts
    reg [AW-1:0] sbase;
    reg        slot_end, last_one;          // slot is N, the spare one's number; N captures are in, and no ring
    reg [47:0] now, stamp;                  // clocks since the run's first window; at the trigger's sample
    reg        now_clr, acc1;
    reg        ent, ent_we, ent_end;        // an entry's words 1-7 are written; we is an entry's; all of it is in
    reg [2:0]  ent_i;
    reg [7:0]  ent_slot, kept, newest, kept_s, newest_s;    // _s: still while SEG_DONE is read
    reg [31:0] segs, segs_s, segs_rd;       // segments complete; _rd: as that read ended
    reg [AW-1:0] show_first, show_base;
    reg [10:0] show_place;
    reg        show_real, showing, placed_show;     // rec_place is SEG_PLACE's
    reg [7:0]  n_max;
    always @(*)                             // N + 1 slots and entries of 8 words in 32K
        case (k_w)
            3'd0:    n_max = 8'd239;
            3'd1:    n_max = 8'd123;
            3'd2:    n_max = 8'd62;
            3'd3:    n_max = 8'd30;
            3'd4:    n_max = 8'd14;
            3'd5:    n_max = 8'd6;
            3'd6:    n_max = 8'd2;
            default: n_max = 8'd0;
        endcase
    wire [16:0] smask = (17'd128 << k_w) - 17'd1;
    reg  [16:0] slot_c;                     // a slot's words, and N's limit: a clock on, as total is
    reg  [7:0]  n_lim;
    initial {slot_c, n_lim} = {17'd128, 8'd239};
    always @(posedge clk) {slot_c, n_lim} <= {17'd128 << k_w, n_max};
    wire [22:0] show_at = {15'd0, wd[7:0]} << ({1'b0, rec_k} + 4'd7);
    wire [AW+10:0] entry = {ALL, ~slot, 3'd0};
    wire        unused_seg = &{1'b0, smask[16:AW], show_at[22:AW], entry[AW+10:AW]};

    // Averaging, as acquire.v's: captures into the upper half, two samples a word; after each, average.v brings the record,
    // in the lower, nearer to it. Without it avg_w and avg are 0, and all that hangs on them goes
    wire       avg_w = AVERAGE != 0 && mode_w[9];
    reg [2:0]  al_w, al;                    // log2 N
    reg        a1_w, a1_n, avg_r, avg_bad;  // stop with N in; the running capture is averaged
    wire       avg = AVERAGE != 0 && avg_r;
    reg        walking, v_go, v_done_d;     // from a capture's end to its walk's; the walk starts; a clock after its end
    reg [15:0] pre_h;                       // the capture's PRE: half the record's words, and 4 points for the walk's start
    wire [15:0] pre_c = avg_w ? pre_h : pre_w;
    wire [2:0] margin = !avg_w ? 3'd0 : mode_w[0] ? 3'd2 : 3'd4;     // those points' words
    wire [23:0] delay_c = avg_w ? {1'b0, delay_w[23:1]} : delay_w;
    wire       v_we, v_done, v_full;
    wire [AW-1:0] v_waddr;
    wire [15:0] v_wdata, v_count;
    initial {al_w, al, a1_w, a1_n, avg_r, avg_bad, walking, v_go, v_done_d, pre_h} = 29'd0;

    reg [31:0] written;                     // words since the start
    reg [31:0] cnt;                         // written, still while COUNT0 is read
    reg [15:0] cnt_hi;                      // and its high half, as COUNT0's read ends

    reg [2:0]  prep;
    reg [2:0]  state;
    reg        start, stop, force_now, refused, real_trg;
    reg [16:0] total;
    reg        started;                     // one clock after start: refused is known
    reg        begin_now;                   // started, not refused, and no stop or start now, whose own comes a clock later: found a clock
                                            // ahead (timing)
    wire       refuses;
    reg [24:0] sub, trg_sub;        // clocks since the window's first
    // One register a state, and what much hangs on: run is any of FILL, ARMED, POST (timing). state is theirs, for STATUS
    reg        run, s_prep, s_fill, s_armed, s_post, s_done;
    reg        goes;                        // a start, or the next capture of a run begins

    // Serial triggers, kind 7: the receiver's hit goes the generator's cycle's way, a rise from -64 to 64 seen as an edge.
    // Its setup is the captures', taken at a start; one that changes the frame, bit time, channel or polarity restarts it
    reg [15:0] ser_w, ser;
    reg [7:0]  ser_lev, ser_hyst;
    reg        ser_on, ser_inv, ser_diff, ser_bad, ser_rst;
    wire       ser_hit;
    wire       ser_kind = trg_w[6:4] == 3'd7;
    initial {level, hyst} = 16'd0;         // serial sets a bit of each: TD would start those at 1
    initial {ser_w, ser, ser_lev, ser_hyst, ser_on, ser_inv, ser_diff, ser_bad, ser_rst} = 53'd0;
    trig_uart uart_i (.clk(clk), .rst(rst || !ser_on || ser_rst), .s(trg[2] ? s_b[7:0] : s_a[7:0]), .inv(ser_inv),
                      .level(ser_lev), .hyst(ser_hyst), .setup(ser), .cond(cond), .bit_time(t2), .idle(t1),
`ifdef FH_I2C_LINES
                      .s2(trg[2] ? s_a[7:0] : s_b[7:0]), .level2(level2),
`endif
                      .nth(count), .hit(ser_hit));

    wire       fire, busy;
    wire       unused_trg = &{1'b0, trg[7]};            // TRG_MODE's free bit
    // The generator's cycle, later by TRG_GEN_DELAY clocks, so that it comes with its own signal through the ADC
    // its last 64 clocks, the next one's place cyc_w: four of 16, which TD puts in LUT memory (64 x 1 took an ERAM9K)
    reg        cy0 [0:15], cy1 [0:15], cy2 [0:15], cy3 [0:15];
    reg [5:0]  cyc_at, cyc_w;
    wire [5:0] cyc_r = cyc_w + ~cyc_at; // cyc_at 0: the clock before
    wire [3:0] cyc_4 = {cy3[cyc_r[3:0]], cy2[cyc_r[3:0]], cy1[cyc_r[3:0]], cy0[cyc_r[3:0]]};
    integer    ci;
    reg        cyc_q, forced;
    initial begin
        {cyc_at, cyc_w, cyc_q, forced, trg_out} = 15'd0;
        for (ci = 0; ci < 16; ci = ci + 1) {cy0[ci], cy1[ci], cy2[ci], cy3[ci]} = 4'd0;
    end
    always @(posedge clk) begin
        if (cyc_w[5:4] == 2'd0) cy0[cyc_w[3:0]] <= gen_cycle;
        if (cyc_w[5:4] == 2'd1) cy1[cyc_w[3:0]] <= gen_cycle;
        if (cyc_w[5:4] == 2'd2) cy2[cyc_w[3:0]] <= gen_cycle;
        if (cyc_w[5:4] == 2'd3) cy3[cyc_w[3:0]] <= gen_cycle;
        cyc_w <= cyc_w + 6'd1;
        cyc_q <= cyc_4[cyc_r[5:4]];
        if (wr && wa == `R_TRG_GEN_DELAY) cyc_at <= wd[5:0];
        if (rst) cyc_at <= 6'd0;
    end
    wire [7:0] back;
    reg        auto_hit;
    wire accept = s_armed && !stop && (fire || force_now || auto_hit);
    // The trigger forgets until a clock before the first window: its pipeline is longer than the samples'. Not between
    // captures that repeat: holdoff, the AC mean and the Nth edge run on
    reg         clear;
    initial clear = 1'b1;
    always @(posedge clk) clear <= rst || (s_prep && prep[2:1] != 2'd0 && !cont);
    wire [63:0] w4_a, w4_b;                     // the samples four clocks later
    reg  [63:0] w5_x, w5_b;                     // five later, as a and b below: the record's
    wire        fine_busy, fine_done;
    wire signed [11:0] fine;
    reg  signed [11:0] fine_at;                 // as kept with the record
    reg  signed [3:0]  fine_wr;
    reg                fine_d, fine_e;
    reg  signed [11:0] fine_q;                  // as it came, a clock on, and its sample
    reg  signed [3:0]  fine_n;
    initial {fine_wr, fine_d, fine_e, fine_q, fine_n} = 22'd0;
    reg [63:0] w1_t, w5_t, w6_t;                // the trigger's lane one clock and five later; and the clock before that
    initial {w1_t, w5_t, w6_t} = 192'd0;
    always @(posedge clk) {w1_t, w5_t, w6_t} <= {trg[2] ? s_b : s_a, trg[2] ? w4_b : w4_a, w5_t};
    ls_trigger trg_i (.clk(clk), .clear(clear), .edge_sel(trg[1:0]), .src(trg[2]), .gen_src(trg[3]),
                      .gen_high(ser_on ? ser_hit : cyc_q), .kind(trg[6:4]), .cond(cond), .ac(trg[12:8]), .level(level),
                      .level2(level2), .hyst(hyst), .t1(t1), .t2(t2), .hold(hold), .count(count), .s_a(s_a[7:0]),
                      .s_b(s_b[7:0]), .eight(eight), .w_1(w1_t), .w_5(w5_t), .w_6(w6_t), .fine_busy(fine_busy),
                      .fine_done(fine_done), .fine(fine), .fire(fire), .accept(accept), .back(back), .busy(busy));

    // The trigger's 5 clocks: lo and hi are the smallest and largest of the watched lane's eight samples, b_lo and b_hi lane
    // b's. The samples wait in LUT memory
    reg [127:0] w1, late [0:3];
    reg [1:0]   late_at;
    wire [1:0]  late_rd = late_at + 2'd1;
    assign {w4_b, w4_a} = late[late_rd];
    wire signed [7:0] a = w5_x[7:0], b = w5_b[7:0];
    wire signed [7:0] lo, hi, b_lo, b_hi;
    samples8 all8 (.clk(clk), .src(src), .s_a(w1[63:0]), .s_b(w1[127:64]), .xmin(lo), .xmax(hi), .bmin(b_lo), .bmax(b_hi));
    initial begin
        for (ci = 0; ci < 4; ci = ci + 1) late[ci] = 128'd0;
        {w1, late_at, w5_x, w5_b} = 258'd0;
    end
    always @(posedge clk) begin
        w1 <= {s_b, s_a};
        late[late_at] <= w1;
        late_at <= late_rd;
        w5_x  <= src ? w4_b : w4_a;
        w5_b  <= w4_b;
    end
    // Fast: a clock's words where ls_record_mem.v takes them, the word for address n at n modulo 8. Two lanes a word, or
    // one lane's two samples, the older low; samples 8 >> fast apart
    reg [127:0] packed8;
    reg         fast_on;                        // fast isn't 0; and fast less one: both a clock late, long before a window
    reg [1:0]   rate;
    reg         one_p;                          // one, as late
    integer     pi;
    initial {fast_on, rate, one_p} = 4'd0;
    always @(posedge clk) {fast_on, rate, one_p} <= {fast != 2'd0, fast - {1'b0, one}, one};
    // Address 0's word, which a clock of one word writes: its high byte's choice from flags of its own, a gate from each (timing)
    reg  [3:0]  p0;
    initial p0 = 4'b1000;
    always @(posedge clk) p0 <= {!one, one && fast == 2'd3, one && fast == 2'd2, one && fast <= 2'd1};
    wire [15:0] packed0 = {({8{p0[3]}} & w5_b[7:0]) | ({8{p0[2]}} & w5_x[15:8]) | ({8{p0[1]}} & w5_x[23:16]) | ({8{p0[0]}} & w5_x[39:32]),
                           w5_x[7:0]};
    always @(*)
        for (pi = 0; pi < 8; pi = pi + 1) begin
            packed8[16 * pi +: 8] = rate == 2'd3 ? w5_x[8 * pi +: 8] : rate == 2'd2 ? w5_x[8 * (2 * (pi % 4)) +: 8] :
                                    rate == 2'd1 ? w5_x[8 * (4 * (pi % 2)) +: 8] : w5_x[7:0];
            packed8[16 * pi + 8 +: 8] =
                one_p ? (rate == 2'd2 ? w5_x[8 * (2 * (pi % 4) + 1) +: 8] : rate == 2'd1 ? w5_x[8 * (4 * (pi % 2) + 2) +: 8] : w5_x[39:32]) :
                      (rate == 2'd3 ? w5_b[8 * pi +: 8] : rate == 2'd2 ? w5_b[8 * (2 * (pi % 4)) +: 8] : w5_b[8 * (4 * (pi % 2)) +: 8]);
        end

    reg           rec_real, placed_d, rep_bad;
    reg  [3:0]    bad;                      // why a start would be refused, whatever its kind; looked up ahead as the kinds' own (timing)
    reg  [15:0]   records;

    // Windows
    reg  [23:0]   left;
    // What these come to is looked up ahead: DIV less one, DIV 1, DIV up to 16; and left below 16, a clock late
    reg  [23:0]   div_l;
    reg           div_1, div_16, left_16;
    initial {div_l, div_1, div_16, left_16} = 27'd3;
    reg           last, half, fresh, twice;   // last clock of a half window; fresh: the half's first
    reg  [AW-1:0] win;                      // the ring address of this window's first word
    wire          pair = (peak || hires) && !one;   // two words a window
    // It ends a window: last && (half || !twice), found with them a clock ahead, as much hangs on it (timing)
    reg           win_end;
    initial win_end = 1'b0;
    wire          last_n = last ? div_1 : left_16 && left[3:0] == 4'd1, half_n = last ? twice && !half : half;
    wire          twice_n = hires ? !one : (one && fast == 2'd0) || peak;
    reg  [1:0]    lgw;                      // fast: a window's words, 2^lgw
    reg  [3:0]    words;                    // a window's, from the settings: known long before the first
    initial words = 4'd1;
    always @(posedge clk) words <= fast != 2'd0 ? 4'd1 << lgw : pair ? 4'd2 : 4'd1;
    wire [AW-1:0] win_next = win + {{(AW-4){1'b0}}, words};
    reg  [15:0]   pre_n, post_n;
    reg  [15:0]   tot_n;                      // the record's words: at most SIZE, more is refused
    reg           waiting;                    // a begun capture waits in PREP for the pass reading where it would write
    reg           paused;                     // ACQ_CMD bit 3: the next capture of a run waits, nothing cleared
    reg           n_split;                    // the capture fits half the ring: set at its start, off the bus's path
    wire          n_bank  = n_split && rec_ok && rec_split && !rec_bank;
    reg  [AW-1:0] n_mask;                     // the region it will write
    wire [AW-1:0] n_base  = seg ? sbase : {n_bank || avg, {(AW - 1){1'b0}}};
    wire          empties = (seg || avg) && !cont;    // a run of segments or averages begins
    // whether the regions meet is a clock late (timing): in a pass's first clock and a begin's own they are taken to, and
    // the begin waits the clock it takes to know
    reg           meet;
    initial meet = 1'b1;
    always @(posedge clk) meet <= !p_busy || ((n_base ^ p_base) & ~n_mask & ~p_mask) == {AW{1'b0}};
    wire          clash   = paused || (p_busy && (empties || begin_now || meet));
    // the shown record is written over, or all of the memory given up
    wire          loses   = empties || (!seg && !avg && (!n_split || !rec_ok || !rec_split));
    // a waiting begin goes when the pass is done; a new start or a stop drops it
    wire          go_w    = (begin_now || (waiting && !start && !(stop && !s_done))) && !clash;
    reg  [15:0]   need, remain;             // words still to come before arming, and from the trigger's window on
    // The delay, in windows: DELAY words before POST's count begins; dly while they run (state POST)
    reg  [23:0]   dwin, dleft;
    reg           dw0, dw1, d1, dly;        // dwin is 0, 1; dleft is 1
    reg  [AW-1:0] back_n;                   // PRE less DELAY: the trigger's word less the record's first
    wire          pair_w = (mode_w[2] || mode_w[5]) && mode_w[1:0] == 2'd0;
    // From the settings as written, a clock on (timing): a start is written three clocks after one at the least. One
    // lane's words hold two of its samples
    reg  [1:0]    lgw_w;
    initial lgw_w = 2'd0;
    always @(posedge clk) lgw_w <= mode_w[0] ? fast_w - 2'd1 : fast_w;
    wire [23:0]   dwin_w = fast_w != 2'd0 ? delay_c >> lgw_w : pair_w ? {1'b0, delay_w[23:1]} : delay_c;
    // Fast: POST windows from the trigger's on that hold POST words wherever in its window the trigger's word is, the
    // delay's rest past whole windows with them; averaging's margin too
    wire [2:0]    lgm_w = fast_w == 2'd0 ? 3'd0 : (3'd1 << (fast_w - {1'b0, mode_w[0]})) - 3'd1;   // 1 << 3 is 0: 7
    reg  [4:0]    extra;                        // these two, a clock after their settings
    initial extra = 5'd0;
    always @(posedge clk) extra <= {2'b0, lgm_w} + {2'b0, delay_c[2:0] & lgm_w} + {2'b0, margin};
    reg  [15:0]   post_x;
    // need counts down in FILL, remain from the trigger's window on; one window more ends them: found a clock ahead
    reg           need_last, at_last;
    wire [4:0]    twice_w = {words, 1'b0};
    wire          after0 = win_end && at_last;
    reg  [AW-1:0] cwin;                     // the window the trigger fell in; cfirst follows a clock later
    // The states. A stop leaves DONE alone; a start goes through IDLE, a capture that follows from DONE to PREP
    wire          idles   = rst || start || (stop && !s_done);
    wire          prepped = s_prep && prep == 3'd0;             // fast: pre_n is never 0
    reg           pre_n_0;                  // pre_n is 0
    wire          filled  = s_fill && win_end && !roll && (settle ? pre_n_0 : need_last);
    wire          ends    = (accept && dw0 && after0) || (s_post && !dly && after0);
    wire          pre_0   = pre_n_0 && !roll && !settles;
    wire          to_armed = !idles && !begin_now && (filled || (prepped && pre_0) || (s_armed && !accept));
    wire          to_fill  = !idles && !begin_now && ((s_fill && !filled) || (prepped && !pre_0));
    wire          to_post  = !idles && !begin_now && !ends && (accept || s_post);
    initial {run, s_prep, s_fill, s_armed, s_post, s_done, pre_n_0, need_last, at_last, cwin} = {9'd0, {AW{1'b0}}};
    always @(posedge clk) begin
        s_prep  <= !rst && (begin_now || (!idles && s_prep && !prepped));
        s_fill  <= to_fill;
        s_armed <= to_armed;
        s_post  <= to_post;
        s_done  <= !idles && !begin_now && (ends || s_done);
        run     <= to_fill || to_armed || to_post;
        pre_n_0 <= pre_n == 16'd0;
    end
    always @(*)
        state = s_prep ? PREP : s_fill ? FILL : s_armed ? ARMED : s_post ? POST : s_done ? DONE : IDLE;
    // The trigger's place within its window, once known: whole words onto cfirst, the rest stays with the record
    reg  [1:0]    lgs;                      // fast: a word's samples, 2^lgs, long before it is asked (timing)
    initial lgs = 2'd3;
    always @(posedge clk) lgs <= 2'd3 - fast + {1'b0, one};
    wire signed [3:0]  fine_s = fine[11:8] + {3'd0, fine[7:0] != 8'd0};     // the sample at or past the crossing
    wire signed [3:0]  fine_w = fine_n >>> lgs;
    wire [2:0]    fine_r = fine_n[2:0] & ((3'd1 << lgs) - 3'd1);
    reg  [31:0]   wait_n;

    initial rd = 16'd0;
    initial begin                           // as the reset sets them
        div_w  = 24'd1;
        post_w = SIZE[15:0];
        wait_w = 32'd2500000;
        hyst_w = 8'd12;
        count_w = 16'd1;
        prep   = 3'd7;
        fresh  = 1'b1;
        {delay_w, dwin, dleft, dw0, dw1, d1, dly} = {72'd0, 4'b1000};
        back_n = {AW{1'b0}};
    end

    // Peak detect
    reg signed [7:0] amin, amax, bmin, bmax, held;
    wire       open = fresh && !half;
    function signed [8:0] less(input signed [7:0] x, input signed [7:0] y);     // below 0 where x < y, by the carry chain (timing)
        less = {x[7], x} - {y[7], y};
    endfunction
    wire signed [7:0] alo = (open || less(lo, amin) < 9'sd0) ? lo : amin, ahi = (open || less(amax, hi) < 9'sd0) ? hi : amax;
    wire signed [7:0] blo = (open || less(b_lo, bmin) < 9'sd0) ? b_lo : bmin, bhi = (open || less(bmax, b_hi) < 9'sd0) ? b_hi : bmax;
    reg        more;
    reg [15:0] second;
    // What is written, or a window's lowest and highest instead: apart, as the last sample's compares are behind them (timing)
    reg [15:0] wdata1, w_peak;
    reg        w_two;
    initial {w_peak, w_two} = 17'd0;
    assign wdata = w_two ? w_peak : wdata1;

    // High resolution, a sample in eight as the triggers have them: cic.v's values, in the ring's order from cpos on
    wire          c_we, c_busy;
    wire [15:0]   c_q;
    reg  [AW-1:0] cpos;
    wire [AW-1:0] cpos_next = cpos + 1'b1;
    generate if (CIC) begin : filter
        cic #(.W(48), .ORDERS(ORDERS)) cic_i (
            .clk(clk), .kill(goes), .a({a[7], a}), .b(b), .strobe(hires && ((run && win_end) || prepped)),
            .take(run && !settle), .two(!one), .order({1'b0, cic2}), .shift(shift), .we(c_we), .q(c_q), .busy(c_busy));
    end else begin : no_filter
        assign {c_we, c_q, c_busy} = 18'd0;
        wire unused_c = &{1'b0, shift, cic2};
    end endgenerate
    // CIC2 takes windows from 3 clocks, its differences' time, to below 2^20, what its sums hold. unit_w: N^2 of a window of N, below 256
    wire [24:0]   win_w = mode_w[0] ? {1'b0, div_w} : {div_w, 1'b0};
    reg  [8:0]    unit_w;
    always @(*)
        if (!CIC || !mode_w[5]) unit_w = 9'd256;
        else if (!order_w[0]) unit_w = win_w[24:8] == 17'd0 ? {1'b0, win_w[7:0]} : 9'd256;
        else if (win_w[24:4] != 21'd0) unit_w = 9'd256;
        else case (win_w[3:0])
            4'd3:    unit_w = 9'd9;
            4'd4:    unit_w = 9'd16;
            4'd5:    unit_w = 9'd25;
            4'd6:    unit_w = 9'd36;
            4'd7:    unit_w = 9'd49;
            4'd8:    unit_w = 9'd64;
            4'd9:    unit_w = 9'd81;
            4'd10:   unit_w = 9'd100;
            4'd11:   unit_w = 9'd121;
            4'd12:   unit_w = 9'd144;
            4'd13:   unit_w = 9'd169;
            4'd14:   unit_w = 9'd196;
            4'd15:   unit_w = 9'd225;
            default: unit_w = 9'd256;
        endcase
    reg  [8:0]    unit;
    initial begin
        {shift_w, shift, order_w, hires, cic2, cic_bad, settles, settle, cpos} = {19'd0, {AW{1'b0}}};
        {unit, rec_unit, rec_hires} = {9'd256, 9'd256, 1'b0};
    end

    // Every word written, and a clock more; rise in its first clock. A reset ends s_done, and with it this (timing)
    reg           ready, rise;
    wire          ready_n = s_done && !(eight ? fine_busy || fine_done || fine_d : busy) && !more && !c_busy &&
                            !start && !begin_now;
    initial {ready, rise} = 2'b00;
    always @(posedge clk) begin
        ready <= ready_n;
        rise  <= ready_n && !ready;
    end
    wire signed [10:0] t_place;
    wire          t_ok;
    assign rec_place  = placed_show ? show_place : t_place;
    assign more_to_come = repeats;
    // Averaging's walk; and a record is complete: a capture, or a run's first average (later ones change the same record)
    generate if (AVERAGE != 0) begin : averaging
        wire unused_v;
        average #(.AW(AW)) avg_i (.clk(clk), .rst(rst), .restart(begin_now && !cont), .go(v_go), .real_trg(real_trg), .two(!one),
                                  .log2n(al), .first(cfirst[AW-2:0]), .place(t_place[10:7]), .total(tot_n[AW-1:0]), .req(v_req),
                                  .addr(v_addr), .gnt(v_gnt), .val(v_val), .rdata(rdata), .we(v_we), .waddr(v_waddr),
                                  .wdata(v_wdata), .busy(unused_v), .done(v_done), .count(v_count), .full(v_full));
        wire unused_avg = &{1'b0, unused_v};
    end else begin : no_average
        assign {v_req, v_addr, v_we, v_waddr, v_wdata, v_done, v_count, v_full} = {(2 * AW + 36){1'b0}};
        wire unused_v = &{1'b0, v_gnt, v_val, rdata, al, a1_n, pre_h, avg_bad};
    end endgenerate
    wire          whole = avg ? v_done && !rec_ok : rise;
    // placed_show || t_ok, a clock late as it comes true but not as it ends: a record in, or the shown one given up (timing)
    reg           placed_q;
    initial placed_q = 1'b0;
    always @(posedge clk) placed_q <= !rst && ((t_ok && !rise) || (placed_show && !whole && !(go_w && loses)));
    assign rec_placed = placed_q;
    // The trigger's place in the record just completed; a point takes DIV clocks, or peak detect's with one channel 2 DIV
    ls_trig_place trg_at (.clk(clk), .rst(rst), .go(rise), .sub(trg_sub), .back(back),
                      .per((peak || hires) && twice ? {div, 1'b0} : {1'b0, div}), .eight(eight),
                      .fine(fine_at), .fast(fast), .place(t_place),
                      .ok(t_ok));
    initial begin
        second = 16'd0;
        {we, wlg, wpos, wdata1, wwide} = {3'b0, {AW{1'b0}}, 144'd0};
        {eight_w, eight, fast_w, fast, lgw, post_x, fine_at} = 36'd0;
        {first, cfirst, rec_ok, rec_split, rec_bank, rec_one, rec_src, rec_peak} = {{(2 * AW){1'b0}}, 6'd0};
        rec_len = {(AW + 1){1'b0}};
        {rec_new, w_begin, waiting, n_split, rec_wrap} = 5'b00000;
        {wsplit, wbank, wall, ready_d, paused} = 5'd0;
        {cnt, cnt_hi} = 48'd0;
        {start, stop, goes, started, begin_now} = 5'd0;
        {repeats, cont, rec_real, placed_d, records} = 20'd0;
        {n_mask, wmask, wbase, rec_mask, rec_base} = {{AW{1'b0}}, ALL, {AW{1'b0}}, ALL, {AW{1'b0}}};
        {n_w, n, n_less, k_w, k, rec_k, ring_w, ring, seg, seg_bad, rec_seg} = 38'd0;
        {slot, sbase, slot_end, last_one, now, stamp, now_clr, acc1} = {8'd0, {AW{1'b0}}, 100'd0};
        {ent, ent_we, ent_end, ent_i, ent_slot, kept, newest, kept_s, newest_s} = 46'd0;
        {segs, segs_s, segs_rd, show_first, show_base} = {96'd0, {(2 * AW){1'b0}}};
        {show_place, show_real, showing, placed_show} = 14'd0;
        tot_n = 16'd0;
    end
    wire start_n = wr && wa == `R_ACQ_CMD && wd[0] && !rst, stop_n = wr && wa == `R_ACQ_CMD && wd[1] && !rst;
    assign refuses = bad != 4'd0 || (mode_w[7] && rep_bad) || (mode_w[8] && seg_bad) || (mode_w[9] && (AVERAGE == 0 || avg_bad));
    wire again_n = (avg ? v_done_d && !(a1_n && v_full) : rise && !last_one) && repeats && !start && !stop && !rst;
    always @(posedge clk) begin
        start   <= start_n;
        stop    <= stop_n;
        goes    <= start_n || (again_n && !stop_n);
        started <= goes && !rst;
        begin_now <= goes && !rst && !(start ? refuses : refused) && !stop_n && !start_n;
        v_done_d <= v_done;
        v_go     <= walking && t_ok && !placed_d && !v_go;
        if (v_done || (begin_now && !cont)) walking <= 1'b0;
        else if (avg && rise) walking <= 1'b1;
        if (wr && wa == `R_ACQ_CMD) paused <= wd[3];     // so a start or a stop ends it
        if (wr) case (wa)
            `R_ACQ_CMD: if (wd[2]) force_now <= 1'b1;
            `R_ACQ_MODE:  mode_w <= wd[9:0];
            `R_AVG_SHIFT: {a1_w, al_w} <= {wd[8], wd[2:0]};
            `R_ACQ_FAST:  {eight_w, fast_w} <= wd[2:0];
            `R_SEG_SETUP: {ring_w, k_w, n_w} <= wd[11:0];
            `R_SEG_FIRST: show_first <= wd[AW-1:0];
            `R_SEG_PLACE: {show_real, show_place} <= {wd[15], wd[10:0]};
            `R_ACQ_SHIFT: if (CIC) {order_w, shift_w} <= {wd[9:8], wd[5:0]};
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
            `R_TRG_SERIAL: ser_w <= wd;
            `R_TRG_LEVEL: level_w <= wd[7:0];
            `R_TRG_HYST:  hyst_w <= wd[7:0];
            default: ;
        endcase
        // serial: a protocol and a type there are, bits of 8 clocks or more (I2C: bytes of 8 bits), no AC coupling and no generator
        ser_bad <= ser_w[10:8] == 3'd0 || trg_w[3] || trg_w[12:8] != 5'd0 ||
                   (ser_w[15] ? `FH_I2C == 0 || ser_w[10:8] == 3'd7 || ser_w[12:11] != 2'd3
                              : ser_w[10:8] > 3'd5 || t2_w[31:11] == 21'd0);
        ser_diff <= {t2_w, ser_w[15:11], trg_w[2], trg_w[0]} != {t2, ser[15:11], trg[2], ser_inv};
        // Fast records start and end within windows of up to 8 words, and may start a window early: 32 words are kept free
        total <= {1'b0, pre_w} + {1'b0, post_w} + (fast_w != 2'd0 ? 17'd32 : 17'd0);
        post_x <= (avg_w ? {1'b0, post_w[15:1]} : post_w) + {11'd0, extra};
        pre_h  <= {1'b0, pre_w[15:1]} + {13'd0, margin};
        // repeated: within half the ring, DIV below 256
        rep_bad <= mode_w[6] || total > SIZE >> 1 || div_w[23:8] != 16'd0;

        // averaged: a plain sample mode, within half the ring
        avg_bad <= mode_w[2] || mode_w[8:5] != 4'd0 || total > SIZE >> 1 || al_w == 3'd0 || al_w > 3'd5;

        cic_bad <= order_w[1] || (order_w[0] && (win_w < 25'd3 || win_w[24:20] != 5'd0));
        bad[0] <= div_w == 24'd0 || mode_w[1] || (mode_w[5] && (!CIC || mode_w[2] || cic_bad));     // no interleaved lanes here
        bad[1] <= fast_w != 2'd0 && (div_w != 24'd1 || mode_w[2] || mode_w[5] || mode_w[6]);
        bad[2] <= (ser_kind && ser_bad) || (trg_w[3] && ((trg_w[6:4] != 3'd0 && trg_w[6:4] != 3'd6) || trg_w[12:8] != 5'd0));
        bad[3] <= !mode_w[6] && (total > SIZE || post_w == 16'd0 ||     // roll uses no PRE, POST and DELAY
                                 ((pair_w || avg_w) && (pre_w[0] || post_w[0] || delay_w[0])));

        // segments: N in its limit, the record in a slot; neither roll nor repeat
        seg_bad <= mode_w[6] || mode_w[7] || n_w < 8'd2 || n_w > n_lim || total > slot_c;

        {dw0, dw1} <= {dwin == 24'd0, dwin == 24'd1};       // set at a start, clocks before PREP's last takes them

        // The memory's write side
        we   <= 1'b0;
        wlg  <= 2'd0;
        more <= 1'b0;
        wwide <= packed8;
        if (more) begin
            we    <= 1'b1;
            wpos  <= {wpos[AW-1:1], 1'b1};          // a pair starts at an even address
            wdata1 <= second;
        end
        if (c_we) begin
            we     <= 1'b1;
            wpos   <= cpos;
            wdata1 <= c_q;
            cpos   <= (cpos_next & wmask) | (cpos & ~wmask);
        end
        if (we && !ent_we) written <= written + {28'd0, 4'd1 << wlg};
        if (roll && written[AW]) rec_wrap <= 1'b1;      // every address written; cleared as a capture writes over
        if (!(rd_busy && ra == `R_ACQ_COUNT0) || rd_end) cnt <= written;    // held only through 1E's own read
        if (ra == `R_ACQ_COUNT0 && rd_end) cnt_hi <= cnt[31:16];
        {div_l, div_1, div_16} <= {div - 24'd1, div == 24'd1, div_l[23:4] == 20'd0};
        w_peak <= one ? {ahi, alo} : {blo, alo};
        w_two  <= 1'b0;
        if (run) begin
            if (fresh && !half) held <= a;
            if (!hires && (peak ? win_end : (fresh && (half || !twice)))) begin
                we    <= 1'b1;
                wpos  <= win;
                wlg   <= lgw;
                wdata1 <= fast_on ? packed0 : twice ? {a, held} : {b, a};
                w_two  <= peak;
                more  <= pair;
            end
            second <= {bhi, ahi};
            amin <= alo;
            amax <= ahi;
            bmin <= blo;
            bmax <= bhi;

            fresh <= last;
            last    <= last_n;
            win_end <= last_n && (half_n || !twice);
            left    <= last ? div_l : left - 24'd1;
            left_16 <= last ? div_16 : left[23:4] == 20'd0;
            half  <= half_n;
            sub   <= win_end ? 25'd0 : sub + 25'd1;
            if (win_end && !settle) win <= (win_next & wmask) | (win & ~wmask);
            if (win_end) settle <= 1'b0;
        end

        if (s_prep) begin                           // the trigger's limits and the samples settle
            ser_rst <= 1'b0;
            if (!waiting) prep <= prep - 3'd1;
            twice <= twice_n;
            fresh <= 1'b1;
            half  <= 1'b0;
            last  <= div_1;
            win_end <= div_1 && !twice_n;
            {left, left_16} <= {div_l, div_16};
            sub   <= 25'd0;
            settle <= settles;
            need  <= pre_n;
            need_last <= pre_n[15:4] == 12'd0 && pre_n[3:0] <= words;
            at_last   <= remain[15:4] == 12'd0 && remain[3:0] <= words;
            {dleft, d1, dly} <= {dwin, dw1, 1'b0};
        end
        if (s_fill && win_end && !roll && !settle) begin
            need <= need - {12'd0, words};
            need_last <= need[15:5] == 11'd0 && need[4:0] <= twice_w;
        end
        if (s_armed) begin
            wait_n   <= wait_n - 32'd1;
            auto_hit <= auto_on && wait_n == 32'd0;
            {cwin, trg_sub} <= {win, sub};              // as the trigger comes; then they stay
            if (accept) begin
                real_trg <= fire;
                // the trigger's window is the delay's first; a delay of one window ends with it
                dly      <= !dw0 && !(win_end && dw1);
            end
        end
        if (s_post && dly && win_end && d1) dly <= 1'b0;
        if (win_end && ((dw0 && accept) || (s_post && !dly))) begin
            remain  <= remain - {12'd0, words};
            at_last <= remain[15:5] == 11'd0 && remain[4:0] <= twice_w;
        end
        if (win_end && (accept || (s_post && dly))) begin
            dleft <= dleft - 24'd1;
            d1    <= dleft == 24'd2;
        end
        if (acc1) cfirst <= cwin - back_n;

        if (stop) repeats <= 1'b0;
        if (stop && !s_done) waiting <= 1'b0;
        if (goes) begin
            cont    <= !start;
            written <= 32'd0;
            {cnt, cnt_hi} <= 48'd0;
            cfirst  <= {AW{1'b0}};
            {we, more} <= 2'b00;   // nothing of the last capture is written into this one
            remain  <= start ? post_x : post_n;
            wait_n  <= wait_w;
            prep    <= 3'd7;
            real_trg  <= 1'b0;
            auto_hit  <= 1'b0;
            force_now <= 1'b0;
        end
        if (start) begin
            repeats <= mode_w[8:7] != 2'd0 || avg_w;
            {avg_r, a1_n, al} <= {mode_w[9], a1_w, al_w};
            refused <= refuses;
            tot_n  <= pre_w + post_w;
            {eight, fast, lgw} <= {eight_n, fast_w, fast_w == 2'd0 ? 2'd0 : lgw_w};
            {auto_on, src, peak} <= {mode_w[4] && !mode_w[8], mode_w[3] && mode_w[0], mode_w[2]};
            {roll, hires} <= {mode_w[6], mode_w[5] && CIC};
            {settles, cic2} <= {2{mode_w[5] && CIC && order_w[0]}};
            {unit, shift} <= {unit_w, shift_w};
            n_split <= !mode_w[6] && !mode_w[8] && total <= SIZE >> 1;
            n_mask  <= mode_w[8] ? smask[AW-1:0] :
                       !mode_w[6] && total <= SIZE >> 1 ? HALF : ALL;
            {seg, ring, k, n, n_less} <= {mode_w[8], ring_w, k_w, n_w, n_w - 8'd1};
            {slot, sbase} <= {8'd0, {AW{1'b0}}};
            one    <= mode_w[1:0] != 2'd0;
            div    <= div_w;
            pre_n  <= pre_c + (fast_w != 2'd0 ? 16'd8 : 16'd0);     // a trigger may be up to a window early
            post_n <= post_x;
            back_n <= pre_c[AW-1:0] - delay_c[AW-1:0];
            dwin   <= dwin_w;
            trg    <= ser_kind ? {9'd0, 1'b1, trg_w[2], 2'd0} : trg_w;
            level  <= ser_kind ? 8'd64 : level_w;
            hyst   <= ser_kind ? 8'd1 : hyst_w;
            ser_rst <= ser_rst || ser_diff;
            {ser_on, ser_inv, ser, ser_lev, ser_hyst} <= {ser_kind, trg_w[0], ser_w, level_w, hyst_w};
            level2 <= level2_w;
            cond   <= cond_w;
            t1     <= t1_w;
            t2     <= t2_w;
            hold   <= hold_w;
            count  <= count_w;
        end
        // The fine place: what stays with the record, then its whole words onto cfirst: ready comes three after fine_done
        {fine_d, fine_q, fine_n} <= {fine_done && !start, fine, fine_s};
        if (fine_d) fine_at <= fast != 2'd0 ? $signed({1'b0, fine_r, 8'd0}) - $signed({4'd0, 8'd0 - fine_q[7:0]}) : fine_q;
        {fine_e, fine_wr} <= {fine_d && fast_on && !start, fine_w};
        if (fine_e) cfirst <= cfirst + {{(AW - 4){fine_wr[3]}}, fine_wr};
        w_begin <= go_w;
        if (go_w && avg) {show_place, show_real} <= 12'd0;                  // an average's own place
        if (begin_now || waiting) waiting <= clash && !start && !(stop && !s_done);
        if (go_w) begin
            wsplit <= n_split;
            wbank  <= n_bank;
            {wmask, wbase, win, wall} <= {n_mask, n_base, n_base, empties};
            cpos <= n_base;
            if (loses) begin
                rec_ok <= roll;                                             // roll shows the ring as it fills
                {rec_seg, rec_mask, rec_base, placed_show} <= {1'b0, ALL, {AW{1'b0}}, 1'b0};
                {first, rec_split, rec_bank, rec_wrap} <= {{AW{1'b0}}, 3'b000};
                {rec_one, rec_hires, rec_src, rec_peak, rec_unit} <= {one, hires, src, peak, unit};
                rec_len <= SIZE[AW:0];
            end
        end
        ready_d <= ready;
        rec_new <= whole || (go_w && loses) || showing;
        if (showing) begin
            first <= show_base | (show_first & rec_mask);
            {rec_base, rec_real, placed_show} <= {show_base, show_real, 1'b1};
        end
        if (v_go) {cfirst, wbase, wbank} <= {(2 * AW + 1){1'b0}};           // the record is in the lower half
        if (whole) begin                                                   // complete: shown and read from now
            first <= wbase | (cfirst & wmask);
            {rec_seg, rec_k, rec_mask, rec_base, placed_show} <= {seg, k, wmask, wbase, avg};
            {rec_ok, rec_split, rec_bank} <= {1'b1, wsplit, wbank};
            {rec_one, rec_hires, rec_src, rec_peak, rec_unit} <= {one, hires || avg, src, peak, unit};
            rec_len <= tot_n[AW:0];
        end
        if (avg ? v_done : rise) rec_real <= real_trg;
        // Segments: the stamp, and each one's entry in the 8 clocks after its last word; the next capture's first word is
        // 12 after it. SEG_DONE's three numbers change together between the two
        forced  <= force_now;
        trg_out <= acc1 && (real_trg || forced);
        acc1    <= accept;                  // a clock late, as now runs
        now_clr <= s_prep && !cont;
        now     <= now_clr ? 48'd0 : now + 48'd1;
        if (acc1) stamp <= now;
        slot_end <= slot == n;
        last_one <= seg && !ring && slot == n_less;
        ent_we  <= 1'b0;
        ent_end <= ent && ent_i == 3'd7;
        if (seg && rise && !start) begin
            {ent, ent_we, we, ent_i} <= 6'b111001;
            wpos     <= entry[AW-1:0];
            wdata1   <= {{(16 - AW){1'b0}}, cfirst & wmask};
            ent_slot <= slot;
            {slot, sbase} <= slot_end ? {8'd0, {AW{1'b0}}} : {slot + 8'd1, sbase + wmask + 1'b1};
        end else if (ent && !start) begin
            {ent_we, we} <= 2'b11;
            ent   <= ent_i != 3'd7;
            ent_i <= ent_i + 3'd1;
            wpos  <= {wpos[AW-1:3], ent_i};
            case (ent_i)
                3'd1:    wdata1 <= stamp[15:0];
                3'd2:    wdata1 <= stamp[31:16];
                3'd3:    wdata1 <= stamp[47:32];
                3'd4:    wdata1 <= trg_sub[15:0];
                3'd5:    wdata1 <= {rec_real, 6'd0, trg_sub[24:16]};
                3'd6:    wdata1 <= eight ? {{4{fine_at[11]}}, fine_at} : {8'd0, back};
                default: wdata1 <= 16'd0;
            endcase
        end
        if (ent_end) begin
            {newest, segs} <= {ent_slot, segs + 32'd1};
            if (kept != n) kept <= kept + 8'd1;
        end
        if (!(rd_busy && ra == `R_SEG_DONE) || rd_end) {kept_s, newest_s, segs_s} <= {kept, newest, segs};
        if (ra == `R_SEG_DONE && rd_end) segs_rd <= segs_s;
        if ((rise && last_one) || (avg && v_done_d && a1_n && v_full)) repeats <= 1'b0;     // N are in
        if (AVERAGE != 0 && v_we) begin
            {ent_we, we} <= 2'b11;              // not one of the capture's words
            {wpos, wdata1} <= {v_waddr, v_wdata};
        end
        // a refused start leaves what is held, and stays refused
        if (started && refused) repeats <= 1'b0;
        if (start) {ent, ent_end} <= 2'b00;
        if (begin_now && !cont) {kept, newest, segs} <= 48'd0;
        showing <= wr && wa == `R_SEG_SHOW && rec_seg && !ent && !ent_end && !start && !started && !waiting &&
                   (!(s_prep || run || s_done) || (s_done && ready_d && !repeats));
        show_base <= show_at[AW-1:0];

        placed_d <= t_ok;
        if (avg ? whole : t_ok && !placed_d) records <= records + 16'd1;

        case (ra)
            `R_ACQ_MODE:   rd <= {6'd0, mode_w};
            `R_AVG_SHIFT:  rd <= AVERAGE != 0 ? {7'd0, a1_w, 5'd0, al_w} : 16'd0;
            `R_AVG_COUNT:  rd <= v_count;
            `R_SEG_SETUP:  rd <= {4'd0, ring_w, k_w, n_w};
            `R_SEG_DONE:   rd <= {newest_s, kept_s};
            `R_SEG_COUNT0: rd <= segs_rd[15:0];
            `R_SEG_COUNT1: rd <= segs_rd[31:16];
            `R_ACQ_RECORDS: rd <= records;
            `R_ACQ_PLACE:  rd <= {rec_real, 4'd0, rec_place};
            `R_ACQ_COUNT0: rd <= cnt[15:0];
            `R_ACQ_COUNT1: rd <= cnt_hi;
            `R_ACQ_SHIFT:  rd <= {6'd0, order_w, 2'd0, shift_w};
            `R_ACQ_DIV0:   rd <= div_w[15:0];
            `R_ACQ_DIV1:   rd <= {8'd0, div_w[23:16]};
            `R_ACQ_PRE:    rd <= pre_w;
            `R_ACQ_POST:   rd <= post_w;
            `R_ACQ_DELAY0: rd <= delay_w[15:0];
            `R_ACQ_DELAY1: rd <= {8'd0, delay_w[23:16]};
            `R_ACQ_WAIT0:  rd <= wait_w[15:0];
            `R_ACQ_WAIT1:  rd <= wait_w[31:16];
            `R_ACQ_STATUS: rd <= {10'd0, refused, real_trg, ready && (!avg || (ready_d && !walking && !repeats)), state};
            `R_ACQ_FRAC:   rd <= eight ? {{4{fine_at[11]}}, fine_at} : {8'd0, back};
            `R_ACQ_FAST:   rd <= {13'd0, eight_w, fast_w};
            `R_ACQ_SUB0:   rd <= trg_sub[15:0];
            `R_ACQ_SUB1:   rd <= {7'd0, trg_sub[24:16]};
            `R_TRG_MODE:   rd <= {3'd0, trg_w};
            `R_TRG_GEN_DELAY: rd <= {10'd0, cyc_at};
            `R_TRG_LEVEL2: rd <= {{8{level2_w[7]}}, level2_w};
            `R_TRG_COND:   rd <= {14'd0, cond_w};
            `R_TRG_T1_0:   rd <= t1_w[15:0];
            `R_TRG_T1_1:   rd <= t1_w[31:16];
            `R_TRG_T2_0:   rd <= t2_w[15:0];
            `R_TRG_T2_1:   rd <= t2_w[31:16];
            `R_TRG_HOLD0:  rd <= hold_w[15:0];
            `R_TRG_HOLD1:  rd <= hold_w[31:16];
            `R_TRG_COUNT:  rd <= count_w;
            `R_TRG_SERIAL: rd <= ser_w;
            `R_TRG_LEVEL:  rd <= {{8{level_w[7]}}, level_w};
            `R_TRG_HYST:   rd <= {8'd0, hyst_w};
            default:       rd <= 16'd0;
        endcase

        if (rst) begin
            {ser_w, ser_on, ser_rst} <= 18'd0;
            {waiting, paused} <= 2'd0;
            mode_w <= 10'd0;
            {order_w, shift_w} <= 8'd0;
            {a1_w, al_w, avg_r, walking, v_go, v_done_d} <= 8'd0;
            {eight_w, fast_w, eight, fast} <= 6'd0;
            {ring_w, k_w, n_w, ring, seg, rec_seg} <= 15'd0;
            {kept, newest, segs, kept_s, newest_s, segs_s, segs_rd} <= 128'd0;
            {ent, ent_we, ent_end, showing, placed_show} <= 5'd0;
            {repeats, cont, rec_real, placed_d, records} <= 20'd0;
            written <= 32'd0;
            cnt     <= 32'd0;
            cnt_hi  <= 16'd0;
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
            trg_sub   <= 25'd0;
            force_now <= 1'b0;
            we    <= 1'b0;
            more  <= 1'b0;
            {first, cfirst, rec_ok, rec_wrap} <= {{(2 * AW){1'b0}}, 2'b00};
            prep  <= 3'd7;
            fresh <= 1'b1;
        end
    end
endmodule
