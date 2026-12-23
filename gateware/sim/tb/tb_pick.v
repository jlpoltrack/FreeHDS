// clock_pick with an ADC clock that is right, too slow, too fast, stops high, stops low, or loses its lock: which clock the core
// has, how soon it is back on its own, and that no half of its clock is ever short.
`timescale 1ns/1ps
module tb_pick;
    reg clk10, sys, adc, on, locked, want;
    real half;
    integer beats, errors, shorts, edges, i;
    realtime at, t0;
    wire clk, good, taken;
    initial begin
        {clk10, sys, adc, on, locked, want} = 0;
        half = 4.0;
        {beats, errors, shorts, edges} = 0;
        at = 0;
    end
    always #50 clk10 = !clk10;
    always #4.001 sys = !sys;
    integer left;                           // edges a PLL without a reference gives as it starts
    initial left = 0;
    always #(half) if (on || left > 0) begin
        adc = !adc;
        if (left > 0) left = left - 1;
    end
    wire kick;
    always @(negedge kick) if (!on) left = 100;
    always @(posedge adc) beats = beats + 1;
    clock_pick dut (.clk_10m(clk10), .clk_sys(sys), .clk_adc(adc), .locked(locked), .beat(beats[5]), .want(want), .clk(clk),
                    .good(good), .taken(taken), .kick(kick));
    always @(clk) begin
        if (at > 0 && $realtime - at < 3.7) shorts = shorts + 1;
        at = $realtime;
        edges = edges + 1;
    end
    task expect_(input g, input t, input [40*8-1:0] what);
        if (good !== g || taken !== t) begin
            errors = errors + 1;
            $display("%0s: good %b, taken %b", what, good, taken);
        end
    endtask
    task alive_;                            // the core's clock runs at 125 MHz
        begin
            edges = 0;
            #4000;
            if (edges < 990 || edges > 1010) begin
                errors = errors + 1;
                $display("%0d edges of the core's clock in 4 us at %0.1f us", edges, $realtime / 1000);
            end
        end
    endtask
    task fine;                              // asked anew with a right clock
        begin
            want = 0;
            half = 4.0;
            on = 1;
            locked = 1;
            #300000 expect_(1, 0, "right, not asked for");
            want = 1;
            #1000 expect_(1, 1, "right and asked for");
            alive_;
        end
    endtask
    initial begin
        #1000 alive_;
        want = 1;
        #250000 expect_(0, 0, "no clock");
        alive_;
        fine;
        for (i = 0; i < 8; i = i + 1) begin // stopped: at a high or a low level, whichever comes
            #($urandom % 97) on = 0;
            #2500 expect_(0, 0, "stopped");
            #110000 alive_;
            expect_(0, 0, "still stopped");
            fine;
        end
        locked = 0;
        #500 expect_(0, 0, "lock lost");
        locked = 1;
        #300000 expect_(1, 0, "and back, not asked anew");
        alive_;
        fine;
        half = 4.08;                        // 2 % slow
        #250000 expect_(0, 0, "2 percent slow");
        alive_;
        fine;
        half = 3.92;
        #250000 expect_(0, 0, "2 percent fast");
        alive_;
        fine;
        half = 4.004;                       // 0.1 %: fine
        #300000 expect_(1, 1, "0.1 percent slow");
        want = 0;
        #500 expect_(1, 0, "given back");
        alive_;
        if (shorts != 0) $display("%0d short halves", shorts);
        if (errors != 0 || shorts != 0) $display("FAIL pick: %0d errors", errors);
        else $display("PASS pick");
        $finish;
    end
endmodule
