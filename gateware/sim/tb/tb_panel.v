// fh_top with the panel model on its balls. The resident loader's register writes (+writes, from src/lcd.c) and a frame
// must give that frame on the panel with stock's timing, without a write to F8. Then layers, reset, backlight, buzzer and
// the probe output, and every output at its safe level when the clock is gone.
`timescale 1ns/1ps
`include "fh_regs.vh"
module tb_panel;
    reg clk10;
    initial clk10 = 0;
    always #50 clk10 = !clk10;
    wire [7:0]  a;
    wire [15:0] d, rgb;
    wire        ne, noe, nwe, px_clk, hs, vs, de, rst_n, cs, scl, sda, light, buzz, comp;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));
    fh_top dut (.clk_10m(clk10), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe), .bus_nwe(nwe),
                .adc_a(8'd0), .adc_b(8'd0), .adc_clk_a(), .adc_clk_b(), .fe_att(), .fe_gain(), .fe_dc(), .fe_bwl(),
                .fe_pos(), .lcd_clk(px_clk), .lcd_hsync(hs), .lcd_vsync(vs), .lcd_de(de), .lcd_rgb(rgb),
                .lcd_reset(rst_n), .lcd_cs(cs), .lcd_scl(scl), .lcd_sda(sda), .backlight(light), .buzzer(buzz),
                .probe_comp(comp));
    panel_model lcd (.px_clk(px_clk), .hsync(hs), .vsync(vs), .de(de), .rgb(rgb), .reset(rst_n), .cs(cs), .scl(scl),
                     .sda(sda));

    // 48 setup writes: stock waits 5 ms after each, here 60 us, a little more than a transfer takes
    reg [23:0] list [0:127];
    reg [15:0] frame [0:19199], want [0:76799], v;
    reg [8*256-1:0] name;
    integer errors, i, count, sent, bad, last, out;
    realtime t0, high, period;

    wire safe = {px_clk, hs, vs, de, rgb, rst_n, cs, scl, sda, light, buzz, comp} === {20'd0, 4'b0011, 3'b000};
    task check(input ok, input [8*48-1:0] what);
        if (!ok) begin
            errors = errors + 1;
            $display("%0s: wrong at %0t", what, $realtime);
        end
    endtask
    task compare(input black);
        begin
            last = lcd.frames;
            wait (lcd.frames == last + 2);        // the first may have been half shown at the change
            bad = 0;
            for (i = 0; i < 76800; i = i + 1) if (lcd.picture[i] !== (black ? 16'd0 : want[i])) bad = bad + 1;
            if (bad != 0) $display("%0d pixels wrong", bad);
            errors = errors + bad;
        end
    endtask
    `define MEASURE(line) begin \
        @(negedge line); \
        @(posedge line) t0 = $realtime; \
        @(negedge line) high = $realtime - t0; \
        @(posedge line) period = $realtime - t0; end

    initial begin
        errors = 0;
        #1 check(safe, "before the first clock");
        if (!$value$plusargs("writes=%s", name)) $fatal(1, "no +writes");
        $readmemh(name, list);
        if (!$value$plusargs("frame=%s", name)) $fatal(1, "no +frame");
        $readmemh(name, frame);
        if (!$value$plusargs("want=%s", name)) $fatal(1, "no +want");
        $readmemh(name, want);
        if (!$value$plusargs("out=%s", name)) $fatal(1, "no +out");
        out = $fopen(name, "w");
        wait (dut.lock === 1'b1);
        check(safe, "in reset");
        wait (dut.rst === 1'b0);
        t0 = $realtime;
        @(posedge rst_n) check($realtime - t0 > 0.76e6 && $realtime - t0 < 0.78e6, "the panel's reset");
        sent = 0;
        for (i = 0; list[i] !== 24'hFFFFFF; i = i + 1) begin
            mcu.write(list[i][23:16], list[i][15:0]);
            if (list[i][23:16] == `R_PANEL_SETUP) begin
                sent = sent + 1;
                #60000 check(lcd.words == sent && lcd.word[sent - 1] === list[i][15:0], "a setup word");
            end
        end
        check(sent == 48, "the number of setup words");
        mcu.write(`R_LCD_WRITE, 16'd1);
        for (i = 0; i < 19200; i = i + 1) mcu.write(`R_LCD_DATA, frame[i]);
        mcu.write(`R_LCD_WRITE, 16'd0);
        compare(0);
        for (i = 0; i < 76800; i = i + 1) $fwrite(out, "%h\n", lcd.picture[i]);
        $fclose(out);

        mcu.write(`R_LAYERS, 16'd2);              // the MCU's frame off
        compare(1);
        mcu.write(`R_LAYERS, 16'd3);
        mcu.read(`R_LAYERS, v);
        check(v === 16'd3, "layers read back");

        // Two setup writes at once: the second waits; a third one before it has started replaces it
        sent = lcd.words;
        mcu.write(`R_PANEL_SETUP, 16'h1234);
        #5000 mcu.write(`R_PANEL_SETUP, 16'h5678);
        mcu.write(`R_PANEL_SETUP, 16'h9ABC);
        mcu.read(`R_PANEL_SETUP, v);
        check(v === 16'd1, "setup port busy");
        #120000 mcu.read(`R_PANEL_SETUP, v);
        check(v === 16'd0 && lcd.words == sent + 2 && lcd.word[sent] === 16'h1234 && lcd.word[sent + 1] === 16'h9ABC,
              "setup words close together");

        // The first list's backlight is 300
        `MEASURE(light)
        check(high == 300 * 12 * 8 && period == 1001 * 12 * 8, "backlight at 300");
        mcu.write(`R_BACKLIGHT, 16'd2000);
        #200000 `MEASURE(light)
        check(high == 1000 * 12 * 8 && period == 1001 * 12 * 8, "backlight at its limit");
        mcu.read(`R_BACKLIGHT, v);
        check(v === 16'd1000, "backlight read back");
        mcu.write(`R_BACKLIGHT, 16'd0);
        #200000 count = 0;
        fork : dark
            #200000 disable dark;
            forever @(light) count = count + 1;
        join
        check(count == 0 && light === 1'b0, "backlight at 0");
        mcu.write(`R_BACKLIGHT, 16'd500);
        check(buzz === 1'b0, "buzzer off");
        mcu.write(`R_BUZZER, 16'd1);
        `MEASURE(buzz)
        check(high == 250000 && period == 500000, "buzzer");
        `MEASURE(comp)
        check(high == 500000 && period == 1000000, "probe output");

        mcu.write(`R_PANEL_RESET, 16'd1);         // the main image resets the panel again
        t0 = $realtime;
        #1000 check(rst_n === 1'b0, "reset by F8");
        @(posedge rst_n) check($realtime - t0 > 0.76e6 && $realtime - t0 < 0.78e6, "the length of F8's reset");
        check(lcd.errors == 0, "the panel's timing");

        lcd.synced = 0;                           // the model stops judging
        force clk10 = 1'b0;                       // no reference: the PLL unlocks, and its output may stop anywhere
        wait (dut.lock === 1'b0);
        force dut.clk = 1'b0;
        #10 check(safe, "with the clock gone");

        if (errors == 0) $display("PASS panel");
        else $display("FAIL panel: %0d", errors);
        $finish;
    end
endmodule
