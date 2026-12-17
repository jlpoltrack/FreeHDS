// Samples to 16-bit record words. s_a/s_b come one clock ahead of the trigger's fire; pend and half describe the sample
// that fire belongs to: it goes into the word (pend) places after the capture's write pointer, second half if half.
//   two channels:  sample {B, A};  peak {Bmin, Amin} then {Bmax, Amax};  high resolution A16 then B16
//   one channel:   sample {later, earlier};  peak {max, min};  high resolution one 16-bit sample
// One sample per channel every div clocks; interleaved at div 1: two a clock. A peak pair covers 2 x div clocks.
module decimator (
    input                   clk,
    input                   restart,    // the next clock's sample opens a new window
    input                   run,
    input             [1:0] mode,       // 0 sample, 1 peak detect, 2 high resolution (div >= 2)
    input                   one,
    input                   one_ch,     // the channel when one is set without interleave
    input                   ilv,
    input            [31:0] div,        // >= 1
    input signed      [7:0] s_a,
    input signed      [7:0] s_b,
    input                   fire_lane,
    output reg              we,
    output reg       [15:0] word,
    output            [1:0] pend,
    output                  half
);
    wire peak = mode == 2'd1, hires = mode == 2'd2;
    wire full = ilv && div == 32'd1 && mode == 2'd0;

    // log2 of the samples averaged: the largest power of two in div, at most 1024
    reg [3:0] k;
    integer i;
    always @(posedge clk) begin
        k <= 4'd0;
        for (i = 1; i <= 10; i = i + 1) if ((div >> i) != 32'd0) k <= i[3:0];
    end

    wire signed [7:0] x = (one && !ilv && one_ch) ? s_b : s_a;
    wire signed [8:0] xh = ilv ? {s_a[7], s_a} + {s_b[7], s_b} : {x, 1'b0};
    reg signed [7:0]  a, b, lo, hi;
    reg signed [18:0] ha, hb;
    always @(posedge clk) begin
        a  <= x;
        b  <= s_b;
        lo <= (ilv && s_b < s_a) ? s_b : x;
        hi <= (ilv && s_b > s_a) ? s_b : x;
        ha <= $signed({{10{xh[8]}}, xh}) <<< (4'd10 - k);
        hb <= $signed({{11{s_b[7]}}, s_b}) <<< (4'd11 - k);
    end

    reg [31:0] left;            // clocks left in this window of div
    reg        last;            // left == 0, registered
    reg        phase;           // second window of a peak pair, second sample of a one-channel word
    reg [10:0] n;               // samples still to average
    reg        fresh;           // first clock of a window
    reg signed [18:0] sa, sb;
    reg signed [7:0]  amin, amax, bmin, bmax, first;
    wire       open = fresh && (!peak || !phase);
    wire signed [18:0] na = fresh ? ha : n != 11'd0 ? sa + ha : sa;
    wire signed [18:0] nb = fresh ? hb : n != 11'd0 ? sb + hb : sb;
    wire signed [7:0] nlo = (open || lo < amin) ? lo : amin;
    wire signed [7:0] nhi = (open || hi > amax) ? hi : amax;
    wire signed [7:0] blo = (open || b < bmin) ? b : bmin;
    wire signed [7:0] bhi = (open || b > bmax) ? b : bmax;
    reg        second;          // a second word follows this clock's
    reg [15:0] word2;
    assign pend = {1'b0, we} + {1'b0, second};
    assign half = one && !hires && (full ? fire_lane : phase);

    always @(posedge clk) begin
        we <= 1'b0;
        second <= 1'b0;
        if (second) begin
            we <= 1'b1;
            word <= word2;
        end
        if (restart) begin
            left  <= div - 32'd1;
            last  <= div == 32'd1;
            phase <= 1'b0;
            fresh <= 1'b1;
            n     <= 11'd1 << k;
        end else if (run) begin
            fresh <= last;
            left  <= last ? div - 32'd1 : left - 32'd1;
            last  <= last ? div == 32'd1 : left == 32'd1;
            n     <= last ? 11'd1 << k : n != 11'd0 ? n - 11'd1 : n;
            sa    <= na;
            sb    <= nb;
            amin  <= nlo;
            amax  <= nhi;
            bmin  <= blo;
            bmax  <= bhi;
            if (full) begin
                we   <= 1'b1;
                word <= {b, a};
            end else if (last) begin
                if (hires) begin
                    we     <= 1'b1;
                    word   <= na[18:3];
                    word2  <= nb[18:3];
                    second <= !one;
                end else if (peak) begin
                    phase <= !phase;
                    if (phase) begin
                        we     <= 1'b1;
                        word   <= one ? {nhi, nlo} : {blo, nlo};
                        word2  <= {bhi, nhi};
                        second <= !one;
                    end
                end else if (one) begin
                    phase <= !phase;
                    first <= a;
                    we    <= phase;
                    word  <= {a, first};
                end else begin
                    we   <= 1'b1;
                    word <= {b, a};
                end
            end
        end
    end
endmodule
