// The ADC clock phase and our sampling edge, through fh_top with models of the PLL and the ADC: each step moves the
// ADC's clock by 125 ps the shorter way, a phase that puts its data change on our rising edge gives bad samples there and
// good ones on the falling edge, and the clocks stop at once without the PLL's lock.
`timescale 1ns/1ps
`include "fh_regs.vh"
module tb_adc;
    reg clk10;
    initial clk10 = 0;
    always #50 clk10 = !clk10;
    wire [7:0]  a, adc_a, adc_b;
    wire [15:0] d;
    wire        ne, noe, nwe, adc_clk_a, adc_clk_b;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));
    fh_top dut (.clk_10m(clk10), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe), .bus_nwe(nwe), .adc_a(adc_a),
                .adc_b(adc_b), .adc_clk_a(adc_clk_a), .adc_clk_b(adc_clk_b), .fe_att(), .fe_gain(), .fe_dc(), .fe_bwl(),
                .fe_pos(), .lcd_clk(), .lcd_hsync(), .lcd_vsync(), .lcd_de(), .lcd_rgb(), .lcd_reset(), .lcd_cs(),
                .lcd_scl(), .lcd_sda(), .backlight(), .buzzer(), .probe_comp());

    // The data change 3 ns after the ADC's edge, and are unsure for 1.5 ns around that
    reg [7:0] ramp;
    initial ramp = 0;
    always #4 ramp = ramp + 8'd1;
    adc_mxt2088 #(.DELAY_NS(3.0), .UNSURE_NS(1.5)) adc (.clk_a(adc_clk_a), .clk_b(adc_clk_b), .in_a(ramp), .in_b(ramp),
                                                         .d_a(adc_a), .d_b(adc_b));

    // Samples of half A that aren't the last one plus 2: two-channel mode, a code every 4 ns
    integer  bad, errors, i;
    reg [7:0] last;
    always @(posedge dut.clk) begin
        if (^dut.core.adc.s_a === 1'bx || dut.core.adc.s_a !== last + 8'd2) bad = bad + 1;
        last = dut.core.adc.s_a;
    end
    realtime ours, lag;
    always @(posedge dut.clk) ours = $realtime;
    always @(posedge adc_clk_a) lag = $realtime - ours;

    reg [15:0] v;
    task phase(input integer n, input integer steps);
        realtime t0;
        begin
            mcu.write(`R_ADC_PHASE, n);
            t0 = $realtime;
            v = 16'h8000;
            while (v[15]) mcu.read(`R_ADC_PHASE, v);
            if (v !== n) begin
                errors = errors + 1;
                $display("phase %0d reads %h", n, v);
            end
            // A step every 17 clocks: the shorter way round takes this long
            if ($realtime - t0 < steps * 136.0 || $realtime - t0 > steps * 136.0 + 500.0) begin
                errors = errors + 1;
                $display("phase %0d: %0.1f ns for %0d steps", n, $realtime - t0, steps);
            end
            repeat (4) @(posedge adc_clk_a);
            if (lag < n * 0.125 + 0.05 || lag > n * 0.125 + 0.15) begin
                errors = errors + 1;
                $display("phase %0d: the ADC's clock %0.3f ns after ours", n, lag);
            end
        end
    endtask
    task run(input integer worst, input integer least, input [8*24-1:0] what);
        begin
            repeat (20) @(posedge dut.clk);
            bad = 0;
            repeat (2000) @(posedge dut.clk);
            if (bad > worst || bad < least) begin
                errors = errors + 1;
                $display("%0s: %0d of 2000 samples bad", what, bad);
            end
        end
    endtask

    initial begin
        errors = 0;
        bad = 0;
        last = 0;
        wait (dut.rst === 1'b0);
        #100 mcu.write(`R_ADC_CLOCK, 16'd1);      // locked: nothing happens
        mcu.write(`R_ADC_PHASE, 16'd9);
        #2000 if (adc_clk_a !== 1'b0 || dut.core.phase.want !== 6'd0) errors = errors + 1;
        mcu.write(`R_UNLOCK, 16'h5A01);
        mcu.write(`R_ADC_CLOCK, 16'd1);
        phase(0, 0);
        run(0, 0, "phase 0, rising edge");
        phase(1, 1);
        phase(18, 17);                            // this unit's D0
        phase(63, 19);                            // the shorter way: down through 0
        phase(40, 23);
        run(2000, 1900, "phase 40, rising edge");
        mcu.write(`R_ADC_CLOCK, 16'd5);           // half A on the falling edge
        mcu.read(`R_ADC_CLOCK, v);
        if (v !== 16'd5) errors = errors + 1;
        run(0, 0, "phase 40, falling edge");
        phase(5, 29);
        mcu.write(`R_ADC_CLOCK, 16'd1);
        run(0, 0, "phase 5, rising edge");

        force clk10 = 1'b0;                       // the PLL's lock gone: the ADC's clocks low at once
        wait (dut.lock === 1'b0);
        #1 if (adc_clk_a !== 1'b0 || adc_clk_b !== 1'b0) errors = errors + 1;
        if (errors == 0) $display("PASS adc");
        else $display("FAIL adc: %0d", errors);
        $finish;
    end
endmodule
