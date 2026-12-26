// The HDS2202S's image through its pads, as the firmware will start it: the serial words to the ADC and the sample
// clock's chip, the ADC's PLL, the core onto the ADC's clock, records at 1 GSa/s with every sample in its place, and
// what happens when that clock goes away.
`timescale 1ns/1ps
`include "ls_regs.vh"
`include "build_id.vh"

// What a chip on a serial port takes in: bits at the clock's rise while selected; wrong counts breaches of the timing
module ls_rx #(parameter BITS = 24) (input sclk, sdat, sel_n, output reg [BITS-1:0] got, output integer words, wrong);
    integer  n;
    realtime moved, rose;
    reg [BITS-1:0] w;
    initial begin
        n = 0;
        words = 0;
        wrong = 0;
        {got, w} = 0;
    end
    initial begin
        moved = 0;
        rose = 0;
    end
    always @(sdat) begin
        if (!sel_n && sclk) wrong = wrong + 1;
        moved = $realtime;
    end
    always @(negedge sel_n) begin
        if (sclk) wrong = wrong + 1;
        n = 0;
    end
    always @(posedge sclk) if (!sel_n) begin
        if ($realtime - moved < 1500 || $realtime - rose < 3100) wrong = wrong + 1;
        rose = $realtime;
        w = {w[BITS-2:0], sdat};
        n = n + 1;
    end
    always @(posedge sel_n) if ($realtime > 0) begin
        if (n != BITS || sclk) wrong = wrong + 1;
        got = w;
        words = words + 1;
    end
endmodule

module tb_ls;
    reg clk10;
    initial clk10 = 0;
    always #50.05 clk10 = !clk10;       // 0.1 % from the ADC's clock, a hundred times the board's: slips come soon
    wire [7:0]  a;
    wire [15:0] d;
    wire        ne, noe, nwe, asclk, asdat, csclk, csdat, csel, dac_clk;
    wire [1:0]  asel;
    wire [2:0]  ctl;
    wire [18:0] fe;
    wire [13:0] dac;
    integer     dac_edges;
    initial dac_edges = 0;
    always @(dac_clk) dac_edges = dac_edges + 1;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));

    // The ADC: 500 MHz when it runs, a sample of each channel at both edges, each channel its own pattern
    reg        ck, on;
    integer    n;
    reg [7:0]  la, lb;
    function [31:0] mix(input [31:0] k);
        reg [31:0] x;
        begin
            x = k * 32'h9E3779B1;
            x = (x ^ (x >> 15)) * 32'h85EBCA77;
            mix = x ^ (x >> 13);
        end
    endfunction
    function [7:0] ch1(input integer k); ch1 = mix(k) >> 3; endfunction
    function [7:0] ch2(input integer k); ch2 = mix(k) >> 17; endfunction
    initial begin
        {ck, on, la, lb} = 0;
        n = 0;
    end
    always #1 if (on) ck = !ck;
    always @(ck) begin
        n = n + 1;
        #0.5 {lb, la} = {ch1(n), ch2(n)};
    end

    hds2202s_top dut (.clk_10m(clk10), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe), .bus_nwe(nwe),
        .adc_ck(ck), .adc_la(la), .adc_lb(lb), .pair_h4(1'b0), .adc_sclk(asclk), .adc_sdat(asdat), .adc_sel_n(asel), .chip_sclk(csclk),
        .chip_sdat(csdat), .chip_sel_n(csel), .adc_ctl(ctl), .fe_att(fe[1:0]), .fe_gain(fe[7:2]), .fe_dc(fe[9:8]),
        .fe_bwl(fe[11:10]), .fe_pos(fe[13:12]), .dac_d(dac), .dac_clk(dac_clk), .gen_off(fe[14]), .gen_range(fe[15]), .gen_offset(fe[16]),
        .lcd_clk(), .lcd_hsync(), .lcd_vsync(), .lcd_de(), .lcd_rgb(), .lcd_reset(), .lcd_cs(), .lcd_scl(), .lcd_sda(),
        .backlight(), .buzzer(), .probe_comp(), .meter(fe[18:17]));
    wire [23:0] got1, got2;
    wire [31:0] got3;
    wire integer words1, words2, words3, wrong1, wrong2, wrong3;
    ls_rx #(24) half1 (asclk, asdat, asel[0], got1, words1, wrong1);
    ls_rx #(24) half2 (asclk, asdat, asel[1], got2, words2, wrong2);
    ls_rx #(32) chip (csclk, csdat, csel, got3, words3, wrong3);

    // The core's clock may stretch when it changes, but no half of it may be shorter than either clock's
    realtime edge_at;
    integer  shorts;
    initial begin
        edge_at = 0;
        shorts = 0;
    end
    always @(dut.clk) begin
        if ($realtime - edge_at < 3.9 && edge_at > 0) shorts = shorts + 1;
        edge_at = $realtime;
    end

    integer    errors, i, j, k, at, tries, end_at;
    reg [15:0] v, w, earlier_;
    task check(input ok, input [40*8-1:0] what);
        if (!ok) begin
            errors = errors + 1;
            $display("%0s: %h at %0.1f us", what, v, $realtime / 1000);
        end
    endtask
    task until_bits(input [7:0] idx, input [15:0] mask, input [15:0] want, input integer most);
        begin
            v = ~want;
            for (tries = 0; (v & mask) !== want && tries < most; tries = tries + 1) mcu.read(idx, v);
            check((v & mask) === want, "waited in vain");
        end
    endtask
    task serial(input [7:0] idx, input [15:0] high, input [15:0] low);
        begin
            mcu.write(`R_LS_LOW, low);
            mcu.write(idx, high);
            until_bits(`R_LS_CTL, 16'h8000, 16'h0000, 3000);
        end
    endtask
    // The sample number a record's byte is, looked for near the last one sent
    function integer place(input integer ch, input integer b0, b1, b2, b3, b4, b5, input integer step);
        integer p;
        begin
            place = -1;
            for (p = n; p > n - 2000000 && p > 0 && place < 0; p = p - 1)
                if ((ch == 1 ? ch1(p) : ch2(p)) == b0[7:0] && (ch == 1 ? ch1(p + step) : ch2(p + step)) == b1[7:0] &&
                    (ch == 1 ? ch1(p + 2 * step) : ch2(p + 2 * step)) == b2[7:0] &&
                    (ch == 1 ? ch1(p + 3 * step) : ch2(p + 3 * step)) == b3[7:0] &&
                    (ch == 1 ? ch1(p + 4 * step) : ch2(p + 4 * step)) == b4[7:0] &&
                    (ch == 1 ? ch1(p + 5 * step) : ch2(p + 5 * step)) == b5[7:0]) place = p;
        end
    endfunction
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
    integer bad;
    reg [7:0]       idx;
    reg [8*256-1:0] regs;
    task record(input [15:0] mode, input [15:0] rate, input integer step, input integer total);
        begin
            mcu.write(`R_ACQ_MODE, mode);
            mcu.write(`R_ACQ_FAST, rate);
            mcu.write(`R_ACQ_PRE, 16'd100);
            mcu.write(`R_ACQ_POST, total - 100);
            mcu.write(`R_TRG_LEVEL, 16'd20);
            mcu.write(`R_ACQ_CMD, 16'd1);
            until_bits(`R_ACQ_STATUS, 16'h003F, 16'h001D, 20000);
            end_at = -1;
            bad = 0;
            for (k = 0; k < 2; k = k + 1) begin
                words(k ? total - 400 : 0, 400);
                if (mode[0]) begin              // one channel: two samples a word
                    at = place(mode[3] ? 2 : 1, byte_[0], byte_[1], byte_[2], byte_[3], byte_[4], byte_[5], step);
                    for (i = 0; i < 800; i = i + 1)
                        if (byte_[i] !== (mode[3] ? ch2(at + i * step) : ch1(at + i * step))) bad = bad + 1;
                    if (k && at != end_at + 2 * step * (total - 400)) bad = bad + 1;
                end else begin                  // two: CH1 low
                    at = place(1, byte_[0], byte_[2], byte_[4], byte_[6], byte_[8], byte_[10], step);
                    for (i = 0; i < 400; i = i + 1)
                        if (byte_[2 * i] !== ch1(at + i * step) || byte_[2 * i + 1] !== ch2(at + i * step)) bad = bad + 1;
                    if (k && at != end_at + step * (total - 400)) bad = bad + 1;
                end
                if (at < 0) bad = bad + 1;
                end_at = at;
            end
            v = bad;
            check(bad == 0, "samples out of place");
            $display("mode %h, rate %0d: %0d words, 800 read, %0d wrong", mode, rate, total, bad);
        end
    endtask

    // Averages through the whole image: Auto's captures replace the average, so it is one capture's samples x 256
    task averages(input two);
        begin
            mcu.write(`R_TRG_MODE, 16'h0008);       // the generator's cycle, which is off: never
            mcu.write(`R_ACQ_WAIT0, 16'd2000);
            mcu.write(`R_ACQ_WAIT1, 16'd0);
            mcu.write(`R_AVG_SHIFT, 16'd5);
            mcu.write(`R_ACQ_MODE, two ? 16'h0210 : 16'h0211);
            mcu.write(`R_ACQ_FAST, 16'd3);
            mcu.write(`R_ACQ_PRE, 16'd8000);
            mcu.write(`R_ACQ_POST, 16'd8000);
            mcu.write(`R_ACQ_CMD, 16'd1);
            #900000 mcu.write(`R_ACQ_CMD, 16'd2);
            v = 16'd1;                              // a capture was dropped, or the walk under way ends
            for (tries = 0; v[3:0] !== 4'h0 && v[3:0] !== 4'hD && tries < 2000; tries = tries + 1) mcu.read(`R_ACQ_STATUS, v);
            check(tries < 2000 && !v[5], "averages that don't stop");
            mcu.write(`R_RD_POS, 16'd0);
            for (j = 0; j < 400; j = j + 1) begin
                mcu.read(`R_RD_DATA, w);
                check(w[7:0] === 8'd0, "an average of one capture");
                byte_[j] = w[15:8] ^ 8'h80;
            end
            bad = 0;
            at = two ? place(1, byte_[0], byte_[2], byte_[4], byte_[6], byte_[8], byte_[10], 1) :
                       place(1, byte_[0], byte_[1], byte_[2], byte_[3], byte_[4], byte_[5], 1);
            for (i = 0; i < 400; i = i + 1)
                if (byte_[i] !== (!two ? ch1(at + i) : i % 2 ? ch2(at + i / 2) : ch1(at + i / 2))) bad = bad + 1;
            v = bad;
            check(bad == 0 && at >= 0, "averages out of place");
            $display("averages, %0d channels at 1 GSa/s: 400 read, %0d wrong", 1 + two, bad);
            mcu.write(`R_TRG_MODE, 16'h0000);
            mcu.write(`R_AVG_SHIFT, 16'd0);
        end
    endtask

    initial begin
        #60000000 $display("FAIL ls: no end");
        $finish;
    end
    initial begin
        errors = 0;
        // Before anything is asked for: the ports at rest, F9's lines as after stock's configuration
        #1000 check({asclk, asdat, asel, csclk, csdat, csel, ctl} === 10'b0011001001, "the lines at power-up");
        wait (dut.rst === 1'b0);
        #100;
        mcu.read(`R_FEATURES, v);
        check(v === `LS_FEATURES && (v | 16'h6000) === (`LS_AVERAGE != 0 ? 16'h7DFF : 16'h7D7F), "FEATURES");  // no curve (bit 9)
        // Every index's start value, for start_model.py to hold against docs/gateware-registers.md
        while (v !== 16'h0001) mcu.read(`R_READY, v);
        #100000;
        if ($value$plusargs("regs=%s", regs)) begin
            j = $fopen(regs, "r");
            while ($fscanf(j, "%h\n", idx) == 1) begin
                mcu.read(idx, v);
                $display("reg %h %h", idx, v);
            end
            $fclose(j);
        end
        // Locked, nothing moves
        mcu.write(`R_LS_CTL, 16'h0007);
        mcu.write(`R_LS_CLOCK, 16'h0003);
        mcu.write(`R_LS_CHIP, 16'h1234);
        #5000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h00FF) === 16'h0000 && words3 == 0 && ctl === 3'b001, "locked, and yet");
        mcu.write(`R_UNLOCK, 16'h5A01);
        mcu.write(`R_LS_CTL, 16'h0007);
        mcu.write(`R_LS_CHIP, 16'h1234);
        #5000 check(words3 == 0 && ctl === 3'b001 && csel === 1'b1, "group 1 shut, and yet");
        mcu.write(`R_OPEN, 16'h0002);

        // The words, each only to its own chip
        serial(`R_LS_CHIP, 16'h8001, 16'h0005);
        check(got3 === 32'h80010005 && words3 == 1 && words1 == 0 && words2 == 0, "the clock chip's first word");
        serial(`R_LS_CHIP, 16'h0C00, 16'hA5C3);
        check(got3 === 32'h0C00A5C3 && words3 == 2, "its second");
        serial(`R_LS_ADC, 16'h0129, 16'hF101);
        check(got1 === 24'h29F101 && words1 == 1 && words2 == 0, "a word to CH1's half");
        serial(`R_LS_ADC, 16'h0080, 16'h0001);
        check(got2 === 24'h800001 && words1 == 1 && words2 == 1 && words3 == 2, "a word to CH2's half");
        for (i = 0; i < 6; i = i + 1) begin
            w = $random;
            serial(`R_LS_ADC, {7'd0, i[0], w[7:0]}, ~w);
            check((i[0] ? got1 : got2) === {w[7:0], ~w}, "a random word");
        end
        check(wrong1 + wrong2 + wrong3 == 0 && words1 == 4 && words2 == 4, "the serial ports' timing");
        for (i = 0; i < 8; i = i + 1) begin
            mcu.write(`R_LS_CTL, i);
            #100 check(ctl === {i[2:1], !i[0]}, "F9's lines");
        end
        mcu.write(`R_LS_CTL, 16'h0002);

        // No clock from the ADC: asked for and not taken
        mcu.write(`R_LS_CLOCK, 16'h0003);
        #250000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0073) === 16'h0003, "taken without a clock");
        mcu.write(`R_LS_CLOCK, 16'h0000);
        #1000 on = 1;
        #1000 mcu.write(`R_LS_CLOCK, 16'h0001);
        until_bits(`R_LS_CLOCK, 16'h0073, 16'h0031, 3000);
        mcu.read(`R_LS_CLOCK, w);
        #200000 mcu.read(`R_LS_CLOCK, v);
        check(v[15:8] !== w[15:8], "no slip with two clocks");
        mcu.write(`R_LS_CLOCK, 16'h0003);
        until_bits(`R_LS_CLOCK, 16'h00F3, 16'h00F3, 3000);
        earlier_ = v;
        mcu.read(`R_ADC_LIVE, v);

        record(16'h0001, 16'd3, 1, 32736);      // CH1 at 1 GSa/s, 65,472 samples
        record(16'h0009, 16'd3, 1, 32736);      // CH2
        record(16'h0000, 16'd3, 1, 32736);      // both, 32,736 of each
        record(16'h0001, 16'd2, 2, 5000);
        record(16'h0000, 16'd1, 4, 5000);
        record(16'h0001, 16'd0, 8, 5000);       // 125 MSa/s, as before
        mcu.read(`R_LS_CLOCK, v);
        check(v === earlier_, "slips on the ADC's clock");

        // The test pattern: samples counted
        mcu.write(`R_ADC_DATA, 16'h0002);
        mcu.write(`R_ACQ_MODE, 16'h0010);
        mcu.write(`R_ACQ_FAST, 16'd3);
        mcu.write(`R_ACQ_CMD, 16'd1);
        until_bits(`R_ACQ_STATUS, 16'h002F, 16'h000D, 20000);
        mcu.write(`R_RD_POS, 16'd0);
        mcu.read(`R_RD_DATA, w);
        for (i = 1; i < 300; i = i + 1) begin
            mcu.read(`R_RD_DATA, v);
            check(v === w + i[15:0], "the test pattern");
        end
        mcu.write(`R_ADC_DATA, 16'h0000);

        // The clock stops: the core is back on its own, the bus still answers, and it stays until asked anew
        on = 0;
        #20000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0073) === 16'h0003, "after the clock stopped");
        mcu.write(`R_SCRATCH, 16'h1357);
        mcu.read(`R_SCRATCH, v);
        check(v === 16'h1357, "the bus after it");
        on = 1;
        #300000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0040) === 16'h0000, "taken again unasked");
        mcu.write(`R_LS_CLOCK, 16'h0000);
        #2000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0073) === 16'h0000, "off");
        mcu.write(`R_LS_CLOCK, 16'h0003);
        until_bits(`R_LS_CLOCK, 16'h00F3, 16'h00F3, 6000);
        // What this image leaves out is refused: high resolution above 125 MSa/s, as peak too, or where CIC2 isn't built,
        // averaging (built in: with no N), two lanes as one signal
        for (i = 0; i < 5; i = i + 1) begin
            mcu.write(`R_ACQ_FAST, i == 0 ? 16'd1 : 16'd0);
            mcu.write(`R_ACQ_MODE, i == 0 || (i == 1 && `FH_HIRES_ORDERS == 1) ? 16'h0021 : i == 1 ? 16'h0025 : i == 2 ? 16'h0201 :
                                   i == 3 ? 16'h0002 : 16'h0200);
            mcu.write(`R_ACQ_CMD, 16'd1);
            #1000 mcu.read(`R_ACQ_STATUS, v);
            check((v & 16'h002F) === 16'h0020, "a mode it lacks taken");
        end
        if (`LS_AVERAGE != 0) begin
            averages(1'b0);
            averages(1'b1);
        end
        record(16'h0000, 16'd3, 1, 5000);
        mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h00F3) === 16'h00F3, "still on the ADC's clock");
        check(shorts == 0, "short halves of the core's clock");
        // The generator on, and the core's clock gone altogether, its PLL stuck at a level: it is off by itself, and
        // back with the clock, which the PLL's reset gives
        mcu.write(`R_OPEN, 16'h0012);
        mcu.write(`R_GEN_OFF, 16'd0);
        mcu.write(`R_GEN_ON, 16'd1);
        #1000 check(fe[14] === 1'b0, "the generator on");
        i = dac_edges;
        #1000 check(dac_edges > i + 200, "the DAC's clock");
        wait (dut.pick.t == 10'd5);             // its reset is 50 us away: half the time it would come at once
        dut.front.pll.stuck = 1'b1;
        #1500 check(fe[14] === 1'b1 && dac === 14'h2000, "the generator without a clock");
        i = dac_edges;
        #1000 check(dac_edges === i, "the DAC's clock without one");
        #120000 shorts = 0;                     // the PLL's first pulse ends the stop: one edge, whatever its length
        check(fe[14] === 1'b0, "the generator with the clock again");
        mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0042) === 16'h0000, "the ADC's clock after it");
        mcu.read(`R_SCRATCH, v);
        check(v === 16'h1357, "the core after it");
        // The lock closed under it: first the core off the ADC's clock, then its PLL
        mcu.write(`R_UNLOCK, 16'h0000);
        #3000 mcu.read(`R_LS_CLOCK, v);
        check((v & 16'h0073) === 16'h0000 && ctl === 3'b001, "locked again");
        check(shorts == 0, "short halves of the core's clock");
        if (errors != 0) $display("FAIL ls: %0d errors", errors);
        else $display("PASS ls");
        $finish;
    end
endmodule
