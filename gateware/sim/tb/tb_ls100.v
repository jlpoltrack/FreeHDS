// The HDS2102's image through its pads (docs/hds2102.md), what it has beside the HDS2202S's, whose bench is tb_ls: the ADC's clock
// going out, its PLL's new starts, four samples a clock made eight, and what the means between them may and may not touch.
`timescale 1ns/1ps
`include "ls_regs.vh"
`include "build_id.vh"
module tb_ls100;
    reg clk10;
    initial clk10 = 0;
    always #50 clk10 = !clk10;
    wire [7:0]  a;
    wire [15:0] d;
    wire        ne, noe, nwe;
    wire [1:0]  adc_clk;
    wire [2:0]  ctl;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));

    // The ADC: K3 is half of what comes on J6, once it is set up (on), or with own from an oscillator beside it, 0.8 % off
    // (a period whose 32nd is whole picoseconds: the PLL's model rounds to them)
    reg        half, mine, on, own;
    wire       ck = on && (own ? mine : half);
    integer    n, sent;             // samples so far of each channel; the last one's number among the eight a clock
    integer    kind;                // 0 every sample another, 1 a level, 2 a sine of tone MHz, 3 one sample up in 1,001
    real       tone;
    reg [7:0]  la, lb;
    function [31:0] mix(input [31:0] k);
        reg [31:0] x;
        begin
            x = k * 32'h9E3779B1;
            x = (x ^ (x >> 15)) * 32'h85EBCA77;
            mix = x ^ (x >> 13);
        end
    endfunction
    function [7:0] real1(input integer k);
        real1 = kind == 0 ? mix(k) >> 3 : kind == 1 ? 8'd165 : kind == 2 ? 128 + $rtoi(60.0 * $sin(6.283185307 * tone * 0.002 * k)) :
                k % 1001 == 0 ? 8'd200 : 8'd128;
    endfunction
    function [7:0] real2(input integer k); real2 = kind == 0 ? mix(k) >> 17 : 8'd100; endfunction
    // What the core shall see: number m of eight a clock, a sample or the mean of its two neighbours
    function [7:0] eight(input integer ch, input integer m);
        reg [8:0] s;
        begin
            s = ch == 1 ? real1(m / 2) + real1(m / 2 + m % 2) : real2(m / 2) + real2(m / 2 + m % 2);
            eight = s[8:1];
        end
    endfunction
    initial begin
        {half, mine, on, own, la, lb} = 0;
        {n, sent, kind} = 0;
        tone = 0;
    end
    always @(posedge adc_clk[0]) half = !half;
    always #1.984 mine = !mine;
    always @(ck) if ($realtime > 0) begin
        n = n + 1;
        sent = 2 * n;
        #1 {lb, la} = {real1(n), real2(n)};
    end

    hds2102_top dut (.clk_10m(clk10), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe), .bus_nwe(nwe), .adc_ck(ck), .adc_la(la),
        .adc_lb(lb), .pair_h4(1'b0), .adc_clk(adc_clk), .adc_sclk(), .adc_sdat(), .adc_sel_n(), .chip_sclk(), .chip_sdat(), .chip_sel_n(),
        .adc_ctl(ctl), .fe_att(), .fe_gain(), .fe_dc(), .fe_bwl(), .fe_pos(), .dac_d(), .dac_clk(), .gen_off(), .gen_range(),
        .gen_offset(), .lcd_clk(), .lcd_hsync(), .lcd_vsync(), .lcd_de(), .lcd_rgb(), .lcd_reset(), .lcd_cs(), .lcd_scl(), .lcd_sda(),
        .backlight(), .buzzer(), .probe_comp(), .meter());

    // The clock out: its edges, both pads alike, no pulse shorter than its own
    integer  edges, thin;
    realtime rose;
    initial begin
        {edges, thin} = 0;
        rose = 0;
    end
    always @(adc_clk[0]) if ($realtime > 10) begin
        edges = edges + 1;
        if ($realtime - rose < 0.95) thin = thin + 1;
        rose = $realtime;
    end
    integer apart;
    initial apart = 0;
    always @(posedge dut.clk_500) #0.7 if (adc_clk[1] !== adc_clk[0]) apart = apart + 1;
    integer resets, had;
    initial resets = 0;
    always @(posedge dut.again_adc) resets = resets + 1;

    // Every mean another random byte, the samples as they are: what comes out the same doesn't look at the means
    reg  [63:0]  noise;
    wire [63:0]  s = dut.double_.s;
    wire [127:0] foul = {noise[63:56], s[63:56], noise[55:48], s[55:48], noise[47:40], s[47:40], noise[39:32], s[39:32],
                         noise[31:24], s[31:24], noise[23:16], s[23:16], noise[15:8], s[15:8], noise[7:0], s[7:0]};
    always @(posedge dut.clk) noise <= {$random, $random};

    integer    errors, i, j, k, at, tries, bad, end_at;
    reg [15:0] v, w, clean;
    task check(input ok, input [40*8-1:0] what);
        if (!ok) begin
            errors = errors + 1;
            if (errors < 30) $display("%0s: %h at %0.1f us", what, v, $realtime / 1000);
        end
    endtask
    task until_bits(input [7:0] idx, input [15:0] mask, input [15:0] want, input integer most);
        begin
            v = ~want;
            for (tries = 0; (v & mask) !== want && tries < most; tries = tries + 1) mcu.read(idx, v);
            check((v & mask) === want, "waited in vain");
        end
    endtask
    reg [7:0] byte_ [0:4095];
    task words(input [15:0] from, input integer count);     // their bytes, turned back to the ADC's code
        begin
            mcu.write(`R_RD_POS, from);
            for (j = 0; j < count; j = j + 1) begin
                mcu.read(`R_RD_DATA, w);
                {byte_[2 * j + 1], byte_[2 * j]} = w ^ 16'h8080;
            end
        end
    endtask
    // The place among the eight a clock of a record's first byte: STEP from byte to byte, STRIDE bytes apart
    function integer place(input integer ch, input integer stride, input integer step);
        integer p, q;
        begin
            place = -1;
            for (p = sent; p > sent - 1000000 && p > 0 && place < 0; p = p - 1) begin
                place = p;
                for (q = 0; q < 6; q = q + 1) if (eight(ch, p + q * step) !== byte_[stride * q]) place = -1;
            end
        end
    endfunction
    task capture(input [15:0] mode, input [15:0] rate, input [15:0] div, input integer pre, input integer total);
        begin
            mcu.write(`R_ACQ_MODE, mode);
            mcu.write(`R_ACQ_FAST, rate);
            mcu.write(`R_ACQ_DIV0, div);
            mcu.write(`R_ACQ_PRE, pre);
            mcu.write(`R_ACQ_POST, total - pre);
            mcu.write(`R_TRG_LEVEL, 16'd20);
            mcu.write(`R_ACQ_CMD, 16'd1);
            until_bits(`R_ACQ_STATUS, 16'h002F, 16'h000D, 20000);
        end
    endtask
    // A record at RATE, its first and last words in their places; at 500 MSa/s and below none of them a mean
    task record(input [15:0] mode, input [15:0] rate, input integer step, input integer total);
        begin
            capture(mode, rate, 16'd1, 100, total);
            bad = 0;
            end_at = -1;
            for (k = 0; k < 2; k = k + 1) begin
                words(k ? total - 400 : 0, 400);
                at = place(mode[3] ? 2 : 1, mode[0] ? 1 : 2, step);
                for (i = 0; i < 800; i = i + 1)
                    if (byte_[i] !== (mode[0] ? eight(mode[3] ? 2 : 1, at + i * step) : eight(1 + i % 2, at + i / 2 * step))) bad = bad + 1;
                if (at < 0 || (k && at != end_at + (mode[0] ? 2 : 1) * step * (total - 400))) bad = bad + 1;
                if (rate != 16'd3 && at % 2 != 0) bad = bad + 1;
                end_at = at;
            end
            v = bad;
            check(bad == 0, "samples out of place");
            $display("mode %h, rate %0d: %0d words, 800 read, %0d wrong%0s", mode, rate, total, bad, rate == 3 ? "" : ", none a mean");
        end
    endtask
    // One value of 100 words after the first few, or bad: a level, which only Auto takes, through high resolution, by the plain sum
    // (order 0) or CIC2 (0100, with its shift by 4)
    task hires(input [15:0] order, output [15:0] value);
        begin
            mcu.write(`R_ACQ_SHIFT, order);
            capture(16'h0031, 16'd0, 16'd16, 0, 200);
            mcu.write(`R_RD_POS, 16'd50);
            mcu.read(`R_RD_DATA, value);
            for (j = 0; j < 100; j = j + 1) begin
                mcu.read(`R_RD_DATA, v);
                check(v === value, "high resolution of a level");
            end
        end
    endtask
    // Averages at 500 MSa/s, as tb_ls's: Auto's captures replace the average, so it is one capture's samples x 256, no mean among them
    task averages(input two);
        begin
            mcu.write(`R_TRG_MODE, 16'h0008);       // the generator's cycle, which is off: never
            mcu.write(`R_AVG_SHIFT, 16'd5);
            mcu.write(`R_ACQ_MODE, two ? 16'h0210 : 16'h0211);
            mcu.write(`R_ACQ_FAST, 16'd2);
            mcu.write(`R_ACQ_DIV0, 16'd1);
            mcu.write(`R_ACQ_PRE, 16'd4000);
            mcu.write(`R_ACQ_POST, 16'd4000);
            mcu.write(`R_ACQ_CMD, 16'd1);
            #600000 mcu.write(`R_ACQ_CMD, 16'd2);
            v = 16'd1;
            for (tries = 0; v[3:0] !== 4'h0 && v[3:0] !== 4'hD && tries < 2000; tries = tries + 1) mcu.read(`R_ACQ_STATUS, v);
            check(tries < 2000 && !v[5], "averages that don't stop");
            mcu.write(`R_RD_POS, 16'd0);
            for (j = 0; j < 400; j = j + 1) begin
                mcu.read(`R_RD_DATA, w);
                check(w[7:0] === 8'd0, "an average of one capture");
                byte_[j] = w[15:8] ^ 8'h80;
            end
            at = place(1, two ? 2 : 1, 2);
            bad = at < 0 || at % 2 != 0;
            for (i = 0; i < 400; i = i + 1)
                if (byte_[i] !== (two ? eight(1 + i % 2, at + i / 2 * 2) : eight(1, at + i * 2))) bad = bad + 1;
            v = bad;
            check(bad == 0, "averages out of place");
            $display("averages, %0d channels at 500 MSa/s: 400 read, %0d wrong, none a mean", 1 + two, bad);
            mcu.write(`R_TRG_MODE, 16'h0000);
            mcu.write(`R_AVG_SHIFT, 16'd0);
        end
    endtask
    task counted(output integer f);         // CH1's counter over 1 ms, in kHz
        begin
            #2500000 mcu.write(`R_MEAS_IDX, 16'd65);
            mcu.read(`R_MEAS_DATA, v);
            mcu.read(`R_MEAS_DATA, w);
            f = {w, v};
            mcu.read(`R_MEAS_DATA, v);
            mcu.read(`R_MEAS_DATA, w);
            f = $rtoi(f * 125000.0 / {w, v} + 0.5);
        end
    endtask
    integer f1, f2, high;

    initial begin
        #80000000 $display("FAIL ls100: no end");
        $finish;
    end
    initial begin
        errors = 0;
        wait (dut.rst === 1'b0);
        #100;
        // The clock out: only with the group open and LS_CLOCK's bit 0
        mcu.write(`R_LS_CLOCK, 16'h0001);
        v = edges;
        #3000 check(edges == 0 && adc_clk === 2'b00, "a clock out while locked");
        mcu.write(`R_UNLOCK, 16'h5A01);
        mcu.write(`R_LS_CLOCK, 16'h0001);
        #3000 check(edges == 0, "a clock out while the group is shut");
        mcu.write(`R_OPEN, 16'h0002);
        #3000 check(edges == 0, "a clock out unasked");
        mcu.write(`R_LS_CLOCK, 16'h0001);
        #1000 i = edges;
        #10000 check(edges - i > 9990 && edges - i < 10010, "500 MHz out");
        // The ADC not set up yet: nothing on K3; its PLL starts anew now and then, and the clock out goes on
        mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0070) === 16'h0000, "locked to nothing");
        wait (dut.waits == 18'd100);
        force dut.waits = 18'h3FDF0;
        #100 release dut.waits;
        j = resets;
        #200000 i = edges;
        v = resets;
        check(resets == j + 1 && dut.again_adc === 1'b0 && dut.waits < 18'd2000, "its PLL's new start");
        #1000 check(edges - i > 990, "the clock out after it");
        on = 1;
        until_bits(`R_LS_CLOCK, 16'h0033, 16'h0031, 3000);
        mcu.write(`R_LS_CLOCK, 16'h0003);
        until_bits(`R_LS_CLOCK, 16'h00F3, 16'h00F3, 3000);
        clean = v;
        had = resets;

        // Every record's samples in their places
        record(16'h0001, 16'd2, 2, 32736);      // CH1 at 500 MSa/s, 65,472 samples
        record(16'h0009, 16'd2, 2, 32736);      // CH2
        record(16'h0000, 16'd2, 2, 32736);      // both at 500 MSa/s
        record(16'h0001, 16'd1, 4, 5000);
        record(16'h0000, 16'd1, 4, 5000);
        record(16'h0001, 16'd0, 8, 5000);
        record(16'h0000, 16'd0, 8, 5000);
        record(16'h0000, 16'd3, 1, 5000);       // never asked for on this board: it shows all eight, the means too
        mcu.read(`R_LS_CLOCK, v);
        check(v === clean, "slips on the ADC's clock");

        // One sample up in 1,001, 2 ns: the plain edge finds each, a record has it whole, and so has peak detect
        kind = 3;
        capture(16'h0001, 16'd6, 16'd1, 100, 1000);
        words(16'd80, 40);
        high = 0;
        for (i = 0; i < 80; i = i + 1) begin
            if (byte_[i] == 8'd200) high = high + 1;
            else if (byte_[i] != 8'd128) high = high + 100;
        end
        v = high;
        check(high == 1, "a pulse of one sample in a record");
        capture(16'h0005, 16'd0, 16'd100, 100, 1000);
        words(16'd0, 400);
        high = 0;
        for (i = 0; i < 800; i = i + 2) begin
            if (byte_[i + 1] == 8'd200) high = high + 1;
            else if (byte_[i + 1] != 8'd128 && byte_[i + 1] != 8'd164) high = high + 1000;  // 164: the mean before it, a window earlier
            if (byte_[i] != 8'd128) high = high + 1000;
        end
        v = high;
        check(high >= 318 && high <= 321, "pulses of one sample in peak detect");      // 400 windows of 800 samples
        $display("one sample up: whole in a record, %0d in 400 windows of peak detect, 319.7 sent", high);

        // The means made noise: high resolution and the counters don't see it, peak detect does
        kind = 1;
        mcu.write(`R_ACQ_WAIT0, 16'd2000);
        mcu.write(`R_ACQ_WAIT1, 16'd0);
        if (`LS_AVERAGE != 0) begin
            kind = 0;
            averages(1'b0);
            averages(1'b1);
            kind = 1;
        end
        #1000 hires(16'h0000, clean);
        force dut.lines = foul;
        hires(16'h0000, w);
        v = w;
        check(w === clean && clean !== 16'd0, "a mean in high resolution's sum");
        if ((`FH_HIRES_ORDERS & 2) != 0) begin
            release dut.lines;
            hires(16'h0104, clean);
            force dut.lines = foul;
            hires(16'h0104, w);
            v = w;
            check(w === clean && clean !== 16'd0, "a mean in high resolution's CIC2");
        end
        capture(16'h0015, 16'd0, 16'd100, 0, 200);
        words(16'd50, 10);
        check(byte_[1] > 8'd200 && byte_[0] < 8'd50, "no noise where it should be");
        release dut.lines;

        // The counters: one sample in four of the ADC's, so 120 MHz folds to 5; the means play no part
        mcu.write(`R_TRG_HYST, 16'd5);
        mcu.write(`R_FREQ_GATE, 16'd1);
        mcu.write(`R_FREQ_LEVEL, 16'd0);
        kind = 2;
        tone = 30.0;
        counted(f1);
        force dut.lines = foul;
        counted(f2);
        release dut.lines;
        v = f1;
        check(f1 > 29990 && f1 < 30010 && f2 > 29990 && f2 < 30010, "30 MHz counted");
        tone = 120.0;
        counted(f1);
        v = f1;
        check(f1 > 4990 && f1 < 5010, "120 MHz counted");
        $display("counters: 30 MHz as %0d kHz with the means made noise, 120 MHz as %0d kHz", f2, f1);
        check(resets == had, "a new start under a lock");

        // An ADC with an oscillator of its own would do as well: taken, and steady
        kind = 0;
        mcu.write(`R_LS_CLOCK, 16'h0000);
        #2000 own = 1;
        mcu.write(`R_LS_CLOCK, 16'h0001);
        #300000 mcu.write(`R_LS_CLOCK, 16'h0003);
        until_bits(`R_LS_CLOCK, 16'h00F3, 16'h00F3, 6000);
        record(16'h0000, 16'd2, 2, 5000);
        // K3 stops: the core is back on its own clock. Then the lock shut: no clock leaves
        on = 0;
        #20000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0073) === 16'h0003, "after the clock stopped");
        mcu.write(`R_SCRATCH, 16'h1357);
        mcu.read(`R_SCRATCH, v);
        check(v === 16'h1357, "the bus after it");
        mcu.write(`R_UNLOCK, 16'h0000);
        #3000 i = edges;
        #3000 check(edges == i && adc_clk === 2'b00, "a clock out after the lock");
        check(thin == 0 && apart == 0, "thin pulses of the clock out, or two clocks");
        if (errors != 0) $display("FAIL ls100: %0d errors", errors);
        else $display("PASS ls100");
        $finish;
    end
endmodule
