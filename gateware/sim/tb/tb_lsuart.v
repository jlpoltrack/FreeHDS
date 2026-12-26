// The UART trigger, I2C's refusals and the thin pen's bit in the HDS2202S's image, through its pads: traffic on the ADC's lines at 1 GSa/s,
// "FreeHDS " at 20 clocks a bit without a gap; the byte asked for triggers, alone, at 125 MSa/s and at 1 GSa/s.
`timescale 1ns/1ps
`include "ls_regs.vh"
module tb_lsuart;
    reg clk10 = 0;
    always #50.05 clk10 = !clk10;
    wire [7:0]  a;
    wire [15:0] d;
    wire        ne, noe, nwe;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));
    reg        ck = 0, on = 0;
    reg [7:0]  la = 8'h80, lb = 8'h80;
    integer    pos = 0;                             // samples into a round of 8 x 10 x 160
    reg [63:0] text = "FreeHDS ";
    wire [7:0] now_byte = text[63 - 8 * (pos / 1600) -: 8];
    wire [3:0] now_bit = (pos % 1600) / 160;
    reg        talk = 0;
    wire       high = !talk || now_bit == 9 || (now_bit != 0 && now_byte[now_bit - 1]);
    always #1 if (on) ck = !ck;
    always @(ck) begin
        pos = pos == 12799 ? 0 : pos + 1;
        #0.5 {lb, la} = {high ? 8'd158 : 8'd98, high ? 8'd168 : 8'd228};    // CH2 upside down about 70 counts
    end
    hds2202s_top dut (.clk_10m(clk10), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe), .bus_nwe(nwe),
        .adc_ck(ck), .adc_la(la), .adc_lb(lb), .pair_h4(1'b0), .adc_sclk(), .adc_sdat(), .adc_sel_n(), .chip_sclk(),
        .chip_sdat(), .chip_sel_n(), .adc_ctl(), .fe_att(), .fe_gain(), .fe_dc(),
        .fe_bwl(), .fe_pos(), .dac_d(), .dac_clk(), .gen_off(), .gen_range(), .gen_offset(),
        .lcd_clk(), .lcd_hsync(), .lcd_vsync(), .lcd_de(), .lcd_rgb(), .lcd_reset(), .lcd_cs(), .lcd_scl(), .lcd_sda(),
        .backlight(), .buzzer(), .probe_comp(), .meter());
    integer errors = 0, fired = 0, off, off_min, off_max, at, i, tries, rise, last;
    reg [15:0] v;
    task fail(input [8*50-1:0] what);
        begin
            errors = errors + 1;
            $display("FAIL lsuart: %0s (%h, %0d fired, %0d to %0d after, rise %0d)", what, v, fired, off_min, off_max, rise);
        end
    endtask
    always @(posedge dut.clk) if (dut.core.acq.accept && dut.core.acq.fire) begin
        fired = fired + 1;
        off = (pos - at + 12800) % 12800;
        if (off < off_min) off_min = off;
        if (off > off_max) off_max = off;
    end
    // Rounds of repeated captures: one trigger a round, always as long after the stop bit's middle, at sample want
    task lands(input [15:0] trg, input [15:0] serial, input [15:0] level, input [15:0] rate, input integer want);
        begin
            mcu.write(`R_ACQ_CMD, 16'd2);
            mcu.write(`R_ACQ_MODE, 16'h0080);
            mcu.write(`R_ACQ_FAST, rate);
            mcu.write(`R_TRG_MODE, trg);
            mcu.write(`R_TRG_SERIAL, serial);
            mcu.write(`R_TRG_LEVEL, level);
            mcu.write(`R_ACQ_CMD, 16'd1);
            repeat (40 * 1600) @(posedge dut.clk);
            {fired, off_min, off_max} = {32'd0, 32'd99999, -32'sd1};
            at = want;
            repeat (20 * 1600) @(posedge dut.clk);
            if (want < 0 ? fired != 0 : fired < 19 || fired > 21 || off_max - off_min > 8 || off_max > 320) fail("the byte");
            $display("rate %0d, mode %h: %0d triggers, %0d to %0d samples after the bit's middle", rate, trg, fired, off_min, off_max);
        end
    endtask
    // One capture of CH1; S ends with a low bit, so the line rises 10 clocks before the stop bit's middle, and the trigger is
    // 7 after it: 17 clocks, so 136 samples at 1 GSa/s
    task shown(input [15:0] rate, input integer want);
        begin
            mcu.write(`R_ACQ_CMD, 16'd2);
            mcu.write(`R_ACQ_MODE, 16'h0001);
            mcu.write(`R_ACQ_FAST, rate);
            mcu.write(`R_ACQ_CMD, 16'd1);
            v = 0;
            for (tries = 0; v[3:0] !== 4'hD && tries < 2000; tries = tries + 1) mcu.read(`R_ACQ_STATUS, v);
            if (v[5:0] !== 6'h1D) fail("no capture");
            mcu.write(`R_RD_POS, 16'd0);
            rise = -1;
            last = 0;
            for (i = 0; i < 100; i = i + 1) begin
                mcu.read(`R_RD_DATA, v);
                if (i > 0 && $signed(v[7:0]) > 0 && last < 0) rise = 2 * i;
                if ($signed(v[15:8]) > 0 && $signed(v[7:0]) < 0) rise = 2 * i + 1;
                last = $signed(v[15:8]);
            end
            if (rise < want - 8 || rise > want + 8) fail("the trigger's place in the record");
            $display("rate %0d: the stop bit rises at sample %0d of the record, the trigger at 200", rate, rise);
        end
    endtask
    initial begin
        {off_min, off_max, at, rise} = 0;
        wait (dut.rst === 1'b0);
        #100;
        mcu.write(`R_TRACE_INTERP, 16'd3);          // no curve here, but the thin pen
        mcu.read(`R_TRACE_INTERP, v);
        if (v !== 16'd2) fail("TRACE_INTERP");
        mcu.write(`R_UNLOCK, 16'h5A01);
        mcu.write(`R_OPEN, 16'h0002);
        on = 1;
        #1000 mcu.write(`R_LS_CLOCK, 16'h0001);
        for (tries = 0; (v & 16'h0073) !== 16'h0031 && tries < 3000; tries = tries + 1) mcu.read(`R_LS_CLOCK, v);
        mcu.write(`R_LS_CLOCK, 16'h0003);
        for (tries = 0; (v & 16'h00F3) !== 16'h00F3 && tries < 3000; tries = tries + 1) mcu.read(`R_LS_CLOCK, v);
        if ((v & 16'h00F3) !== 16'h00F3) fail("the ADC's clock");
        mcu.write(`R_ACQ_PRE, 16'd100);
        mcu.write(`R_ACQ_POST, 16'd100);
        mcu.write(`R_TRG_MODE, 16'h0070);
        mcu.write(`R_TRG_T2_0, 16'd2047);           // a bit below 8 clocks
        mcu.write(`R_TRG_SERIAL, 16'h1B53);
        mcu.write(`R_ACQ_CMD, 16'd1);
        #500 mcu.read(`R_ACQ_STATUS, v);
        if (v[5] !== 1'b1) fail("a bit below 8 clocks was taken");
        // I2C: a type there is, bytes of 8 bits, neither AC coupling nor the generator; or none in this image
        for (i = 0; i < 6; i = i + 1) begin
            mcu.write(`R_TRG_MODE, i == 3 ? 16'h0170 : i == 4 ? 16'h0078 : 16'h0070);
            mcu.write(`R_TRG_SERIAL, i == 0 ? 16'h9800 : i == 1 ? 16'h9F00 : i == 2 ? 16'h9100 : 16'h9900);
            mcu.write(`R_ACQ_CMD, 16'd1);
            #500 mcu.read(`R_ACQ_STATUS, v);
            if (v[5] !== (i < 5 || `FH_I2C == 0)) fail("an I2C setup's refusal");
            mcu.write(`R_ACQ_CMD, 16'd2);
        end
        mcu.write(`R_TRG_MODE, 16'h0070);
        mcu.write(`R_TRG_SERIAL, 16'h1B53);
        mcu.write(`R_TRG_T2_0, 16'd5120);
        mcu.write(`R_TRG_COUNT, 16'd0);
        mcu.write(`R_ACQ_CMD, 16'd1);
        repeat (400) @(posedge dut.clk);
        wait (pos == 0);
        talk = 1;
        lands(16'h0070, 16'h1B53, 16'd0, 16'd0, 11120);     // CH1's S
        shown(16'd0, 183);                          // 125 MSa/s
        lands(16'h0070, 16'h1B53, 16'd0, 16'd3, 11120);
        shown(16'd3, 64);                           // 1 GSa/s
        lands(16'h0075, 16'h1B72, 16'd70, 16'd3, 3120);     // CH2's r, inverted
        lands(16'h0070, 16'h1B7A, 16'd0, 16'd3, -1);        // z, which never comes
        if (errors == 0) $display("PASS lsuart");
        $finish;
    end
endmodule
