// Where a trigger was among the 1 GSa/s samples. From the plain edge trigger's own sample (wide), or for the kinds that
// watch one sample in eight, the first of the last eight that reached the level; then how far before it the signal
// crossed, in 1/256 sample. One sample a clock, then a long division: done within 30 clocks of go.
module trig_fine (
    input                   clk,
    input                   rst,
    input                   go,         // a trigger taken: all of the inputs are its own. Never while busy
    input                   real_trg,   // not a forced one
    input                   level_ok,   // it crossed a level (not a timeout)
    input                   gen,        // the generator's cycle: known to a clock only
    input                   wide,
    input            [2:0]  lane,       // wide: the sample that crossed
    input                   down_w,     // and which way
    input signed     [7:0]  prev,       // else: the two samples the trigger compared, and
    input signed     [7:0]  cur,
    input signed     [7:0]  at,         // the level
    input            [63:0] now,        // the trigger lane's samples in the trigger's clock, and the clock before
    input            [63:0] last,
    output reg              busy,
    output reg              done,       // one clock: place is this trigger's
    output reg signed [11:0] place      // the crossing past the clock's first sample, 1/256 sample: -2048 to 1792
);
    reg  [71:0]       s;                // nine samples, the oldest at the bottom
    reg               w, down, seek, sub, len;
    reg               look, hit;        // two clocks a sample: compared, then taken (timing)
    initial {look, hit} = 2'b10;
    reg  [2:0]        k, want;
    reg  signed [9:0] lv;               // the level, before the AC coupling's mean was taken off
    reg  [3:0]        bits;
    reg  [8:0]        num, den;
    reg  signed [3:0] p;                // the sample at or past the level: -7 to 7
    reg  [7:0]        back;
    wire signed [7:0] s0 = s[7:0], s1 = s[15:8];
    wire signed [9:0] x0 = $signed({{2{s0[7]}}, s0}), x1 = $signed({{2{s1[7]}}, s1});
    wire              here = w ? k == want : k == 3'd7 || (down ? x1 <= lv : x1 >= lv);
    wire signed [9:0] over = down ? lv - x1 : x1 - lv, span = down ? x0 - x1 : x1 - x0;
    wire [9:0]        dif = {num, 1'b0} - {1'b0, den};
    wire              one = !dif[9];
    wire              unused = &{1'b0, over[9], span[9]};
    initial {s, w, down, seek, sub, len, k, want, lv, bits, num, den, p, back, busy, done, place} = 141'd0;
    always @(posedge clk) begin
        done <= 1'b0;
        sub  <= 1'b0;
        look <= !look || !seek;
        hit  <= here;
        if (seek && !look) begin
            k <= k + 3'd1;
            s <= {8'd0, s[71:8]};
            if (hit) {seek, sub, s} <= {1'b0, 1'b1, s};
            if (hit) p <= w ? $signed({1'b0, k}) : $signed({1'b0, k}) - 4'sd7;
        end
        if (sub) {num, den, bits} <= {over[8:0], span[8:0], 4'd8};
        if (bits != 4'd0) begin
            bits <= bits - 4'd1;
            num  <= one ? dif[8:0] : {num[7:0], 1'b0};
            back <= {back[6:0], one};
            if (bits == 4'd1) len <= 1'b1;
        end
        if (len) begin
            {len, busy, done} <= 3'b001;
            place <= $signed({p, 8'd0}) - $signed({4'd0, back});
        end
        if (go) begin
            {busy, seek, len} <= {1'b1, real_trg && level_ok && !gen, !(real_trg && level_ok && !gen)};
        end
        // Loaded in every clock but a trigger's own next ones, so that go, which comes late, has little to steer (timing)
        if (!busy) begin
            {w, want} <= {wide, lane};
            {k, back, bits, sub} <= 16'd0;
            p    <= real_trg && gen ? -4'sd4 : 4'sd0;
            down <= wide ? down_w : cur < prev;
            s    <= wide ? {now, last[63:56]} : {now[7:0], last};
            // the coupling's mean, back again: the raw sample less what the trigger saw of it
            lv   <= wide ? $signed({{2{at[7]}}, at}) : $signed({{2{at[7]}}, at}) + $signed({{2{now[7]}}, now[7:0]})
                                                       - $signed({{2{cur[7]}}, cur});
        end
        if (rst) {busy, seek, sub, len, bits, done} <= 9'd0;
    end
endmodule
