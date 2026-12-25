// The plain edge trigger over all eight samples of a clock (1 GSa/s): what ls_trigger.v's stages 2 to 4 are for one sample.
// s comes a clock after the ADC's (as ls_trigger.v's a1); rise and fall say, for ls_trigger.v's sequencer, that the clock had
// a crossing, in step with its ea_n; a clock and a bit later lane and down: the first that counts, with ls_trigger.v's fire.
// Up: at level - gap or below arms, the next sample at level or above crosses. Down the other way round.
module trig_edge8 (
    input                   clk,
    input                   clear,
    input            [63:0] s,
    input signed     [7:0]  level,
    input signed     [9:0]  lo,         // level - gap, level + gap
    input signed     [9:0]  hi,
    input                   rok,        // rising (falling) crossings count
    input                   fok,
    output                  rise,
    output                  fall,
    output reg       [2:0]  lane,
    output reg              down
);
    reg [7:0] ge, le, below, above;                 // 2
    reg [7:0] ge3, le3, after_lo, after_hi;         // 3: a sample at or past the far limit came before it in this clock
    reg       set_up, keep_up, set_dn, keep_dn;     // what the clock leaves: armed anew; armed if it was before
    reg       up, dn;                               // 4
    reg [7:0] hit_r, hit_f;
    integer   i;
    function signed [9:0] value(input signed [7:0] v);
        value = $signed({{2{v[7]}}, v});
    endfunction
    function left(input [7:0] sets, input [7:0] clears);    // armed after the clock: set, and not cleared since
        integer k;
        begin
            left = 1'b0;
            for (k = 0; k < 8; k = k + 1) left = sets[k] || (left && !clears[k]);
        end
    endfunction
    initial begin
        {ge, le, below, above, ge3, le3, after_lo, after_hi} = 64'd0;
        {set_up, keep_up, set_dn, keep_dn, up, dn, hit_r, hit_f, lane, down} = 26'd0;
    end
    wire [7:0] r_n = ge3 & (after_lo | {8{up}}), f_n = le3 & (after_hi | {8{dn}});
    assign {rise, fall} = {|r_n, |f_n};
    wire [7:0] hit = (hit_r & {8{rok}}) | (hit_f & {8{fok}});
    wire       unused = &{1'b0, hit[7]};
    wire [2:0] first = hit[0] ? 3'd0 : hit[1] ? 3'd1 : hit[2] ? 3'd2 : hit[3] ? 3'd3 : hit[4] ? 3'd4 : hit[5] ? 3'd5 :
                       hit[6] ? 3'd6 : 3'd7;
    always @(posedge clk) begin
        for (i = 0; i < 8; i = i + 1) begin
            ge[i]    <= value(s[8 * i +: 8]) >= value(level);
            le[i]    <= value(s[8 * i +: 8]) <= value(level);
            below[i] <= value(s[8 * i +: 8]) <= lo;
            above[i] <= value(s[8 * i +: 8]) >= hi;
        end
        ge3 <= ge;
        le3 <= le;
        for (i = 0; i < 8; i = i + 1) begin
            after_lo[i] <= |(below & ~(8'hFF << i));
            after_hi[i] <= |(above & ~(8'hFF << i));
        end
        {set_up, keep_up, set_dn, keep_dn} <= {left(below, ge), ge == 8'd0, left(above, le), le == 8'd0};
        up    <= !clear && (set_up || (keep_up && up));
        dn    <= !clear && (set_dn || (keep_dn && dn));
        hit_r <= r_n;
        hit_f <= f_n;
        lane  <= first;
        down  <= !(hit_r[first] && rok);
    end
endmodule
