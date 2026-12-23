// vertical.v against stock's arithmetic worked out in integers: random settings and samples, the extremes, and that it
// changes nothing from reset on.
`timescale 1ns/1ps
`include "fh_regs.vh"
module tb_vertical;
    reg clk, rst, wr;
    always #4 clk = !clk;
    reg  [7:0]  wa, ra;
    reg  [15:0] wd;
    wire [15:0] rd;
    reg  [1:0]  gnd;
    reg  signed [7:0] in_a, in_b;
    wire signed [7:0] out_a, out_b;
    reg  [63:8] more_a, more_b;     // the clock's seven other samples
    wire [63:0] all_a, all_b;
    assign out_a = all_a[7:0];
    assign out_b = all_b[7:0];
    vertical #(.EIGHT(1)) dut (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd), .gnd(gnd), .in_a({more_a, in_a}),
                  .in_b({more_b, in_b}),
                  .out_a(all_a), .out_b(all_b));
    // Built for one sample a clock: the first one's result, eight times
    wire [63:0] one_a, one_b;
    wire [15:0] one_rd;
    vertical one (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(one_rd), .gnd(gnd), .in_a({8{in_a}}), .in_b({8{in_b}}),
                  .out_a(one_a), .out_b(one_b));

    function integer floor1024(input integer v);
        floor1024 = v >= 0 ? v / 1024 : -((-v + 1023) / 1024);
    endfunction
    function integer model(input integer s, input integer off, input integer clip, input integer trim, input integer g,
                           input integer pos);
        integer v;
        begin
            v = s + off;
            if (v > clip) v = clip;
            if (v < -clip) v = -clip;
            v = floor1024(v * trim);
            if (v > 127) v = 127;
            if (v < -128) v = -128;
            model = g ? pos : v;
        end
    endfunction
    function integer s8(input [7:0] v);
        s8 = v[7] ? v - 256 : v;
    endfunction

    integer errors, round, i, seed, ta, tb, clipped, scaled, grounds;
    reg [15:0] off, clip, pos;
    task set(input [7:0] idx, input [15:0] v);
        begin
            @(negedge clk);
            wa = idx;
            wd = v;
            wr = 1;
            @(negedge clk) wr = 0;
            ra = idx;
            @(negedge clk);
            if (rd !== v || one_rd !== v) begin
                errors = errors + 1;
                $display("%h reads %h, written %h", idx, rd, v);
            end
        end
    endtask
    task run(input integer count);
        integer wa_, wb_, j;
        begin
            for (i = 0; i < count; i = i + 1) begin
                @(negedge clk);
                in_a = i < 256 ? i : $unsigned($random(seed));
                in_b = i < 256 ? 255 - i : $unsigned($random(seed));
                more_a = {$random(seed), $random(seed)};
                more_b = {$random(seed), $random(seed)};
                repeat (5) @(negedge clk);          // its latency, exactly
                for (j = 1; j < 8; j = j + 1) begin
                    wa_ = model(s8(more_a[8 * j +: 8]), s8(off[7:0]), clip[7:0], ta, gnd[0], s8(pos[7:0]));
                    wb_ = model(s8(more_b[8 * j +: 8]), s8(off[15:8]), clip[15:8], tb, gnd[1], s8(pos[15:8]));
                    if (all_a[8 * j +: 8] !== wa_[7:0] || all_b[8 * j +: 8] !== wb_[7:0]) errors = errors + 1;
                end
                wa_ = model(in_a, s8(off[7:0]), clip[7:0], ta, gnd[0], s8(pos[7:0]));
                wb_ = model(in_b, s8(off[15:8]), clip[15:8], tb, gnd[1], s8(pos[15:8]));
                if (out_a !== wa_[7:0] || out_b !== wb_[7:0] || one_a !== {8{wa_[7:0]}} || one_b !== {8{wb_[7:0]}}) begin
                    errors = errors + 1;
                    if (errors < 10)
                        $display("A %0d -> %0d, not %0d; B %0d -> %0d, not %0d", in_a, out_a, wa_, in_b, out_b, wb_);
                end
                if (!gnd[0] && wa_ != in_a) scaled = scaled + 1;
                if (in_a + s8(off[7:0]) > clip[7:0]) clipped = clipped + 1;
            end
        end
    endtask
    initial begin
        {clk, rst, wr, wa, ra, wd, gnd, in_a, in_b, more_a, more_b} = 0;
        errors = 0;
        seed = 3;
        grounds = 0;
        clipped = 0;
        scaled = 0;
        rst = 1;
        repeat (4) @(negedge clk);
        rst = 0;
        {off, clip, pos, ta, tb} = {16'h0000, 16'h8080, 16'h0000, 32'd1024, 32'd1024};
        run(256);
        if (scaled != 0) $display("not transparent from reset on");
        errors = errors + scaled;
        for (round = 0; round < 60; round = round + 1) begin
            // trims: the unit's are near 944; round 3's offset is stock's -9 for half B
            ta = round == 0 ? 2047 : round == 1 ? -2048 : 850 + $unsigned($random(seed)) % 300;
            tb = round == 0 ? -2048 : round == 1 ? 2047 : 850 + $unsigned($random(seed)) % 300;
            off = round == 2 ? 16'h7F80 : round == 3 ? 16'hF700 : $unsigned($random(seed));
            clip = round < 2 ? 16'h8080 : round == 3 ? 16'h7676 : $unsigned($random(seed)) & 16'h7F7F;
            pos = $unsigned($random(seed));
            gnd = $unsigned($random(seed)) % 4 == 0 ? $unsigned($random(seed)) : 0;
            if (gnd != 0) grounds = grounds + 1;
            set(`R_VRT_TRIM_A, ta);
            set(`R_VRT_TRIM_B, tb);
            set(`R_VRT_OFFSET, off);
            set(`R_VRT_CLIP, clip);
            set(`R_VRT_POS, pos);
            run(600);
        end
        if (clipped < 500) errors = errors + 1;     // or the clip was never tried
        if (grounds < 5) begin                     // the random rounds must vary, ground among them
            $display("FAIL vertical: ground set in only %0d rounds", grounds);
            errors = errors + 1;
        end
        if (errors == 0) $display("PASS vertical (%0d samples clipped)", clipped);
        else $display("FAIL vertical: %0d", errors);
        $finish;
    end
endmodule
