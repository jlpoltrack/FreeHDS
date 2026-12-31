// The transform on its own memory: records of 16384 values from fft-in.hex, a pair a line, each through fft_core and
// fft_level; every level goes to fft-out.txt, which run.py compares with an exact transform.
`timescale 1ns / 1ps
module tb_fft;
    reg clk = 1'b0;
    always #4 clk = ~clk;
    reg  [31:0] in [0:8191];
    reg         start = 1'b0, first = 1'b1, hann = 1'b1, loading = 1'b0;
    reg  [1:0]  big = 2'd0;
    reg  [12:0] i = 13'd0;
    wire        busy, x_valid, valid;
    wire [4:0]  expo;
    wire [1:0]  we;
    wire [11:0] wa0, wa1, ra0, ra1, level;
    wire [31:0] wd0, wd1, rd0, rd1;
    wire signed [18:0] xr, xi;
    wire [31:0] w = in[i];
    fft_core core (.clk(clk), .rst(1'b0), .start(start), .big(big), .busy(busy), .expo(expo), .we(we), .waddr0(wa0),
                   .waddr1(wa1), .wdata0(wd0), .wdata1(wd1), .raddr0(ra0), .raddr1(ra1), .rdata0(rd0), .rdata1(rd1),
                   .x_valid(x_valid), .x_re(xr), .x_im(xi));
    fft_mem mem (.clk(clk), .we(loading ? {^i, ~^i} : we), .waddr0(loading ? i[12:1] : wa0), .waddr1(loading ? i[12:1] : wa1),
                 .wdata0(loading ? w : wd0), .wdata1(loading ? w : wd1), .raddr0(ra0), .raddr1(ra1), .rdata0(rd0), .rdata1(rd1));
    fft_level lev (.clk(clk), .first(first), .hann(hann), .expo(expo), .x_valid(x_valid), .x_re(xr), .x_im(xi),
                   .valid(valid), .level(level));
    integer out, runs, r, n, t0;
    reg [1023:0] dir, name;
    reg         failed = 1'b0;
    always @(posedge clk) if (valid) begin
        $fwrite(out, "%0d\n", level);
        n = n + 1;
    end
    initial begin
        if (!$value$plusargs("dir=%s", dir)) dir = ".";
        if (!$value$plusargs("runs=%d", runs)) runs = 1;
        $sformat(name, "%0s/fft-out.txt", dir);
        out = $fopen(name, "w");
        for (r = 0; r < runs; r = r + 1) begin
            $sformat(name, "%0s/fft-in%0d.hex", dir, r);
            $readmemh(name, in);
            hann = r != 1;
            big = 2'd0;
            first = 1'b1;
            n = 0;
            @(negedge clk) loading = 1'b1;
            repeat (8192) begin
                big = big | {w[31] != w[30] || w[15] != w[14], w[31] != w[30] || w[31] != w[29] || w[15] != w[14] || w[15] != w[13]};
                @(negedge clk) i = i + 13'd1;
            end
            loading = 1'b0;
            first = 1'b0;
            start = 1'b1;
            @(negedge clk) start = 1'b0;
            t0 = $time;
            while (busy && $time - t0 < 2000000) @(negedge clk);
            $display("run %0d: %0d clocks, exponent %0d", r, ($time - t0) / 8, expo);
            repeat (20) @(negedge clk);
            if (busy || n != 8192) begin
                failed = 1'b1;
                $display("FAIL run %0d: busy %b, %0d levels", r, busy, n);
            end
        end
        $fclose(out);
        if (!failed) $display("PASS fft");
        $finish;
    end
endmodule
