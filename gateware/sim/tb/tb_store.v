// frame_store alone: a word is there for the panel's read the clock after its write, and for any later one, in every
// block; frame_port.v keeps the two out of one clock (tb_frame.v watches that).
`timescale 1ns/1ps
module tb_store;
    reg clk = 0;
    always #4 clk = !clk;
    reg         we = 0, re = 0;
    reg  [14:0] wa = 0, ra = 0;
    reg  [15:0] wd = 0;
    wire [15:0] q, back;
    wire [14:0] at;
    frame_store dut (.clk(clk), .a_we(we), .a_addr(wa), .a_wdata(wd), .a_raddr(15'd0), .a_rdata(back), .a_at(at), .re(re),
                     .raddr(ra), .rdata(q));
    reg [15:0] copy [0:19199];
    integer i, gap, errors = 0;
    initial begin
        for (i = 0; i < 19200; i = i + 1) begin
            @(negedge clk) {we, wa, wd} = {1'b1, i[14:0], ~i[15:0]};
            copy[i] = ~i[15:0];
        end
        for (i = 0; i < 40000; i = i + 1) begin
            wa = i < 19200 ? i : $unsigned($random) % 19200;
            wd = $random;
            copy[wa] = wd;
            @(negedge clk) we = 1;
            @(negedge clk) we = 0;
            gap = i % 4;
            repeat (gap) @(negedge clk);
            ra = i % 5 == 4 ? $unsigned($random) % 19200 : wa;
            re = 1;
            @(negedge clk) re = 0;
            repeat (3) @(negedge clk);
            if (q !== copy[ra]) begin
                errors = errors + 1;
                if (errors < 8) $display("word %0d: %h, not %h, read %0d clocks after a write", ra, q, copy[ra], gap + 1);
            end
        end
        if (errors != 0) $display("FAIL store: %0d wrong", errors);
        else $display("PASS store");
        $finish;
    end
endmodule
