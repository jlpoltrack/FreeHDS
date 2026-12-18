// The frame path on its own: the picture in +frame (hex half-words as the firmware sends them) and +palette goes in over
// the bus; the pixel stream, taken with a ready that stutters, goes to +out as RGB565 for run.py to compare and turn into
// a PNG. Also the gate, a frame that is too long, a frame begun again, a start in the middle of a frame,
// and the frame read back and written again while the stream runs.
`timescale 1ns/1ps
`include "fh_regs.vh"
module tb_frame;
    reg clk, rst;
    initial begin
        clk = 0;
        rst = 1;
    end
    always #4 clk = !clk;
    wire [7:0]  a;
    wire [15:0] d, q, rgb;
    wire        ne, noe, nwe, oe, valid, hole, first, last, reboot;
    wire [7:0]  reboot_addr;
    reg         start, ready;
    assign d = oe ? q : 16'hzzzz;
    mcu_bus mcu (.a(a), .d(d), .ne(ne), .noe(noe), .nwe(nwe));
    fh_core dut (.clk(clk), .rst(rst), .pll_lock(1'b1), .alive(1'b1), .bus_a(a), .bus_d(d), .bus_ne(ne), .bus_noe(noe),
                 .bus_nwe(nwe), .adc_a_rise(8'd0), .adc_a_fall(8'd0), .adc_b_rise(8'd0),
                 .adc_b_fall(8'd0), .adc_clk_on(), .adc_clk_late(), .adc_step(), .adc_earlier(),
                 .adc_step_done(1'b1), .bus_q(q), .bus_oe(oe), .reboot(reboot), .reboot_addr(reboot_addr),
                 .px_start(start), .px_valid(valid), .px_ready(ready), .px_rgb(rgb), .px_hole(hole),
                 .px_first(first), .px_last(last), .px_x(9'd0), .px_y(8'd0), .px_below());

    reg [15:0] frame [0:19199];
    reg [15:0] pal [0:12];
    reg [8*256-1:0] name;
    integer out, i, n, errors, seed, stutter;
    always @(posedge clk) ready <= stutter == 0 || $urandom(seed) % 4 != 0;

    always @(posedge clk) if (dut.f_we && dut.f_wa >= 19200) errors = errors + 1;  // past the store's end

    reg [15:0] held;
    reg        waiting;
    always @(posedge clk) begin                   // a pixel not yet taken must not change
        if (waiting && valid && {rgb} !== held && !start) errors = errors + 1;
        waiting <= valid && !ready && !start;
        held <= rgb;
    end

    task send(input integer words, input integer salt);
        integer k;
        begin
            mcu.write(`R_LCD_WRITE, 16'd1);
            for (k = 0; k < words; k = k + 1) mcu.write(`R_LCD_DATA, k < 19200 ? frame[k] ^ salt : 16'h5555);
            mcu.write(`R_LCD_WRITE, 16'd0);
        end
    endtask
    task take(input integer write_out);           // one frame from the stream
        integer w, at, clocks;
        begin
            @(negedge clk) start = 1;
            @(negedge clk) start = 0;
            n = 0;
            clocks = 0;
            while (n < 76800 && clocks < 400000) begin
                @(posedge clk);
                clocks = clocks + 1;
                if (valid && ready) begin
                    at = (n / 4);
                    w = n % 4 == 0 ? frame[at][7:4] : n % 4 == 1 ? frame[at][3:0] : n % 4 == 2 ? frame[at][15:12] :
                        frame[at][11:8];
                    if (hole !== (w == 0) || first !== (n == 0) || last !== (n == 76799) ||
                        rgb !== (w == 1 ? 16'hFFFF : w < 3 ? 16'h0000 : pal[w - 3])) errors = errors + 1;
                    if (write_out) $fwrite(out, "%h\n", hole ? 16'h0000 : rgb);
                    n = n + 1;
                end
            end
            if (n != 76800) errors = errors + 1;
            if (stutter == 0 && clocks > 76800 + 8) errors = errors + 1;   // a pixel every clock
            repeat (10) @(posedge clk) if (valid) errors = errors + 1;     // and nothing after the last
        end
    endtask

    reg [15:0] got;
    task read_back(input integer words);
        integer k, bad;
        begin
            bad = 0;
            mcu.write(`R_LCD_WRITE, 16'd0);
            for (k = 0; k < words; k = k + 1) begin
                mcu.read(`R_LCD_DATA, got);
                if (got !== frame[k]) bad = bad + 1;
                if (k % 500 == 7) mcu.read(`R_ID0, got);   // reads elsewhere don't move it
            end
            mcu.read(`R_LCD_WRITE, got);
            if (got !== words) bad = bad + 1;     // gate closed, position after the last word read
            if (bad != 0) $display("read-back: %0d of %0d wrong", bad, words);
            errors = errors + bad;
        end
    endtask

    initial begin
        errors = 0;
        seed = 7;
        start = 0;
        stutter = 0;
        waiting = 0;
        if (!$value$plusargs("frame=%s", name)) $fatal(1, "no +frame");
        $readmemh(name, frame);
        if (!$value$plusargs("palette=%s", name)) $fatal(1, "no +palette");
        $readmemh(name, pal);
        if (!$value$plusargs("out=%s", name)) $fatal(1, "no +out");
        out = $fopen(name, "w");
        #100 rst = 0;
        #100;
        for (i = 0; i < 13; i = i + 1) mcu.write(`R_PALETTE + i, pal[i]);
        mcu.write(`R_PALETTE + 13, 16'h1357);     // stock's CD: no pixel value reaches it
        send(19200, 0);
        take(0);
        stutter = 1;
        take(1);
        $fclose(out);

        for (i = 0; i < 50; i = i + 1) mcu.write(`R_LCD_DATA, 16'hFFFF);   // gate at 0: nothing stored
        take(0);
        send(19210, 0);                           // ten words too many: the first rows stay
        take(0);
        send(700, 16'hFFFF);                      // given up after 700 words, then sent again
        send(19200, 0);
        take(0);
        @(negedge clk) start = 1;                 // a start in the middle of a frame
        @(negedge clk) start = 0;
        repeat (1234) @(posedge clk);
        take(0);
        fork                                      // the MCU reads the frame, then writes the same one, while it is shown
            begin
                read_back(19200);
                send(19200, 0);
            end
            repeat (6) take(0);
        join
        mcu.gap_ns = 8.4;                         // reads as close and as short as the bus slave allows
        mcu.read_ns = 115;
        read_back(3000);
        mcu.gap_ns = 16.7;
        mcu.read_ns = 141.7;
        mcu.write(`R_LCD_WRITE, 16'd1);           // reads with the gate open stay where they are
        mcu.write(`R_LCD_DATA, frame[0]);
        mcu.read(`R_LCD_DATA, got);
        mcu.read(`R_LCD_WRITE, got);
        if (got !== 16'h8001) errors = errors + 1;
        mcu.write(`R_LCD_WRITE, 16'd0);

        if (errors == 0) $display("PASS frame");
        else $display("FAIL frame: %0d", errors);
        $finish;
    end
endmodule
