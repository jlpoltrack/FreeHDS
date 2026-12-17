// Edge trigger on the undecimated samples. A crossing counts once the signal has been at least HYST on the other side
// since the capture's start. fire comes 3 clocks after its sample. back = how far before that sample the signal passed
// the level, in 1/256 of the time between two samples; 10 clocks after accept.
module trigger (
    input                   clk,
    input                   clear,      // forget what the signal did before
    input             [1:0] edge_sel,   // 0 rising, 1 falling, 2 and 3 either
    input                   src,        // the lane to watch, unless ilv
    input                   ilv,        // both lanes are one signal, a 4 ns before b
    input signed      [7:0] level,
    input             [7:0] hyst,       // 0 counts as 1
    input signed      [7:0] s_a,
    input signed      [7:0] s_b,
    output reg              fire,
    output reg              fire_b,     // with fire: the crossing is in lane b
    input                   accept,
    output reg        [7:0] back,
    output                  busy
);
    // Limits past the ADC's range can't be reached: such a trigger never fires
    wire signed [9:0] lev = {{2{level[7]}}, level};
    wire signed [9:0] gap = hyst == 8'd0 ? 10'sd1 : $signed({2'b00, hyst});
    reg signed  [9:0] below, above;
    always @(posedge clk) begin
        below <= lev - gap;
        above <= lev + gap;
    end

    reg signed [7:0] a1, b1, a2, b2, last;
    wire signed [9:0] a1x = {{2{a1[7]}}, a1}, b1x = {{2{b1[7]}}, b1};
    reg a_ge, a_le, a_lo, a_hi, b_ge, b_le, b_lo, b_hi;
    always @(posedge clk) begin
        a1   <= (src && !ilv) ? s_b : s_a;
        b1   <= s_b;
        a2   <= a1;
        b2   <= b1;
        last <= ilv ? b2 : a2;
        a_ge <= a1 >= level;
        a_le <= a1 <= level;
        a_lo <= a1x <= below;
        a_hi <= a1x >= above;
        b_ge <= b1 >= level;
        b_le <= b1 <= level;
        b_lo <= b1x <= below;
        b_hi <= b1x >= above;
    end

    // up: was far enough below, so the next crossing upwards counts; dn the same for downwards
    reg  up, dn;
    wire up_a = a_lo || (up && !a_ge), dn_a = a_hi || (dn && !a_le);
    wire up_b = b_lo || (up_a && !b_ge), dn_b = b_hi || (dn_a && !b_le);
    wire rise = edge_sel != 2'd1, fall = edge_sel != 2'd0;
    wire hit_a = (rise && up && a_ge) || (fall && dn && a_le);
    wire hit_b = ilv && ((rise && up_a && b_ge) || (fall && dn_a && b_le));
    reg signed [7:0] prev, cur;
    always @(posedge clk) begin
        up     <= !clear && (ilv ? up_b : up_a);
        dn     <= !clear && (ilv ? dn_b : dn_a);
        fire   <= !clear && (hit_a || hit_b);
        fire_b <= !hit_a;
        prev   <= hit_a ? last : a2;
        cur    <= hit_a ? a2 : b2;
    end

    // back = 256 x (cur - level) / (cur - prev), by long division; the first is always the smaller
    reg  [3:0] bits;
    reg  [7:0] num;
    reg  [8:0] den;
    wire       down = cur < prev;
    wire [8:0] over = down ? {level[7], level} - {cur[7], cur} : {cur[7], cur} - {level[7], level};
    wire [8:0] step = down ? {prev[7], prev} - {cur[7], cur} : {cur[7], cur} - {prev[7], prev};
    wire       one = {num, 1'b0} >= den;
    wire [8:0] rest = {num, 1'b0} - (one ? den : 9'd0);
    reg  [7:0] over1;
    reg  [8:0] step1;
    reg        begins, real1;
    assign busy = begins || bits != 4'd0;
    always @(posedge clk) begin
        over1  <= over[7:0];
        step1  <= step;
        real1  <= fire;
        begins <= accept && !clear;
        if (begins) begin
            num  <= over1;
            den  <= step1;
            bits <= real1 ? 4'd8 : 4'd0;
            back <= 8'd0;
        end else if (bits != 4'd0) begin
            bits <= bits - 4'd1;
            num  <= rest[7:0];
            back <= {back[6:0], one};
        end
        if (clear) begin
            bits <= 4'd0;
            back <= 8'd0;
        end
    end
    wire unused = &{1'b0, over[8], rest[8]};
endmodule
