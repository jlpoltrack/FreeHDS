// fh_top through its pads, with the PLL and multi-boot models: clock and reset, the system registers, the reload
// request, and the whole path from the MCU's frame to the pixel outputs.
`timescale 1ns/1ps
`include "fh_regs.vh"
`include "build_id.vh"
`ifndef TB_DUT
`define TB_DUT fh_top
`define TB_MODULE tb_top
`define TB_PASS "PASS top"
`endif
module `TB_MODULE;
    wire [1:0] adc_off;
    reg clk10;
    initial clk10 = 0;
    always #50 clk10 = !clk10;
    wire [7:0]  a;
    wire [15:0] d, px_rgb;
    wire        ne, noe, nwe, px_strobe, de;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));
    // The converters', front end's, generator's, buzzer's and meter's balls: fh_top's outputs, fh_bench_top's inputs
    wire        adc_clk_a, adc_clk_b, dac_clk, gen_off, gen_range, gen_offset, buzzer, probe_comp;
    wire [1:0]  fe_att, fe_dc, fe_bwl, fe_pos, meter;
    wire [5:0]  fe_gain;
    wire [13:0] dac_d;
    `TB_DUT dut (.clk_10m(clk10), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe), .bus_nwe(nwe),
                 .adc_a(8'd0), .adc_b(8'd0), .adc_clk_a(adc_clk_a), .adc_clk_b(adc_clk_b), .adc_off(adc_off),
                 .fe_att(fe_att), .fe_gain(fe_gain), .fe_dc(fe_dc), .fe_bwl(fe_bwl), .fe_pos(fe_pos), .dac_d(dac_d),
                 .dac_clk(dac_clk), .gen_off(gen_off), .gen_range(gen_range), .gen_offset(gen_offset),
                 .lcd_clk(px_strobe), .lcd_de(de), .lcd_rgb(px_rgb), .lcd_hsync(), .lcd_vsync(), .lcd_reset(),
                 .lcd_cs(), .lcd_scl(), .lcd_sda(), .backlight(), .buzzer(buzzer), .probe_comp(probe_comp),
                 .meter(meter));
    defparam dut.lcd.CLKS = 5;                   // 4 ms a frame; tb_panel has the real clock
    defparam dut.lcd.RISE = 1;
    defparam dut.lcd.FALL = 3;

    integer errors, i;
    reg [15:0] v;
    realtime   t0;
    task expect_reg(input [7:0] idx, input [15:0] want);
        begin
            mcu.read(idx, v);
            if (v !== want) begin
                errors = errors + 1;
                $display("register %h: %h, expected %h", idx, v, want);
            end
        end
    endtask

    // Pixel n of a frame shows value (n + n / 320) % 16; the MCU packs four a word in stock's order
    function [3:0] pix(input integer n);
        pix = (n + n / 320) % 16;
    endfunction
    integer px_n, px_bad, frames;
    reg     counting;
    always @(posedge dut.clk) begin
        if (dut.start) begin
            if (counting && px_n == 76800) frames = frames + 1;
            px_n = 0;
        end
    end
    always @(posedge px_strobe) begin
        if (de && counting) begin
            v = pix(px_n);
            v = v == 1 ? 16'hFFFF : v < 3 ? 16'h0000 : 16'h1000 + v;
            if (px_rgb !== v) px_bad = px_bad + 1;
            px_n = px_n + 1;
        end
    end

    initial begin
        errors = 0;
        counting = 0;
        px_n = 0;
        px_bad = 0;
        frames = 0;
        // The bus stays quiet until the PLL has locked, and is never driven by us
        #500 if (dut.oe !== 1'b0) errors = errors + 1;
        wait (dut.lock === 1'b1);
        #1000 expect_reg(`R_READY, 16'h0000);     // not before writes are taken
        wait (dut.rst === 1'b0);
        @(posedge dut.clk) t0 = $realtime;
        repeat (1000) @(posedge dut.clk);
        if ($realtime - t0 < 7999.0 || $realtime - t0 > 8001.0) begin
            errors = errors + 1;
            $display("clock: 1000 periods took %0.3f ns", $realtime - t0);
        end
        expect_reg(`R_ID0, 16'h4648);
        expect_reg(`R_ID1, 16'h4453);
        expect_reg(`R_VERSION, 16'h0001);
        expect_reg(`R_BUILD0, `FH_BUILD_ID & 32'hFFFF);
        expect_reg(`R_BUILD1, `FH_BUILD_ID >> 16);
        expect_reg(`R_STATUS, 16'h0001);
        expect_reg(`R_READY, 16'h0001);
        expect_reg(`R_SCRATCH, 16'h0000);
        mcu.write(`R_SCRATCH, 16'hA5C3);
        expect_reg(`R_SCRATCH, 16'hA5C3);
        expect_reg(8'hE0, 16'h0000);              // an index without a register
        mcu.write(8'hE0, 16'hFFFF);
        expect_reg(`R_UNLOCK, 16'h0000);          // locked from reset, and only the key for this map opens it
        mcu.write(`R_UNLOCK, 16'h5A02);
        expect_reg(`R_STATUS, 16'h0001);
        mcu.write(`R_UNLOCK, 16'h5A01);
        expect_reg(`R_UNLOCK, 16'h0001);
        expect_reg(`R_STATUS, 16'h0003);
        mcu.write(`R_UNLOCK, 16'h0001);
        expect_reg(`R_STATUS, 16'h0001);
        mcu.write(`R_UNLOCK, 16'h5A01);
        mcu.write(`R_ID0, 16'h1234);
        expect_reg(`R_ID0, 16'h4648);
        expect_reg(`R_SCRATCH, 16'hA5C3);

        for (i = 0; i < 13; i = i + 1) mcu.write(`R_PALETTE + i, 16'h1003 + i);
        for (i = 0; i < 13; i = i + 1) expect_reg(`R_PALETTE + i, 16'h1003 + i);
        mcu.write(`R_LCD_WRITE, 16'd1);
        for (i = 0; i < 76800; i = i + 4)
            mcu.write(`R_LCD_DATA, {pix(i + 2), pix(i + 3), pix(i), pix(i + 1)});
        mcu.write(`R_LCD_WRITE, 16'd0);
        @(posedge dut.start);
        @(negedge dut.clk) counting = 1;
        px_n = 0;
        wait (frames == 2);
        counting = 0;
        if (px_bad != 0) $display("pixels wrong: %0d", px_bad);
        errors = errors + px_bad;

        // Reload: nothing by itself, nothing with a wrong key, once with the right one
        if (dut.reload.mboot.reloads != 0 || dut.reload.mboot.glitches != 0) errors = errors + 1;
        mcu.write(`R_REBOOT_ADDR, 16'h0007);
        expect_reg(`R_REBOOT_ADDR, 16'h0007);
        mcu.write(`R_REBOOT_KEY, 16'h0001);
        #20000 if (dut.reload.mboot.reloads != 0 || dut.reload.rebootn !== 1'b1) errors = errors + 1;
        mcu.write(`R_REBOOT_KEY, `FH_REBOOT_KEY);
        #20000 if (dut.reload.mboot.reloads != 1 || dut.reload.mboot.addr !== 8'h07) begin
            errors = errors + 1;
            $display("reload: %0d times, address %h", dut.reload.mboot.reloads, dut.reload.mboot.addr);
        end
        if (dut.reload.mboot.glitches != 0) errors = errors + 1;

        // Without its reference the PLL unlocks and the design goes back into reset
        force clk10 = 1'b0;
        #2000 if (dut.rst !== 1'b1 || dut.core.unlocked !== 1'b0) errors = errors + 1;

`ifdef TB_SHUT                              // a shut group's ball floats here: nothing in the image drives it
        if ({adc_clk_a, adc_clk_b, adc_off, fe_att, fe_gain, fe_dc, fe_bwl, fe_pos, dac_d, dac_clk, gen_off, gen_range,
             gen_offset, buzzer, probe_comp, meter} !== {40{1'bz}}) errors = errors + 1;
`else
        if (adc_off !== 2'b00) errors = errors + 1;     // the ADC powered, as stock leaves it
`endif
        if (errors == 0) $display("%s", `TB_PASS);
        else $display("FAIL top: %0d", errors);
        $finish;
    end
endmodule
