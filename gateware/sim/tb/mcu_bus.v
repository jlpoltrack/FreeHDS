// Model of the GD32's EXMC as fpga.c sets it up (async SRAM, one timing for reads and writes): tasks for single
// accesses with every phase in ns. Data is driven hold_ns past NWE and is garbage outside its window, as are the
// address lines between accesses, so a slave that samples at the wrong moment fails.
`timescale 1ns/1ps
module mcu_bus (
    output reg [7:0] a,
    inout     [15:0] d,
    output reg       ne,
    output reg       noe,
    output reg       nwe
);
    real setup_ns, strobe_ns, hold_ns, gap_ns;   // address to strobe, strobe low, NWE to the end, NE high between
    real sample_ns;                               // reads are sampled this long before NOE rises
    reg        noe_with_ne;                       // NOE falls with NE (EXMC mode 1), not after the setup time (mode A)
    reg [15:0] dq;
    reg        drive;
    assign d = drive ? dq : 16'hzzzz;
    initial begin
        a = 8'h00;
        ne = 1;
        noe = 1;
        nwe = 1;
        drive = 0;
        dq = 0;
        // Stock's and FreeHDS's: 5, 10, 1 and 2 HCLK of 8.33 ns
        setup_ns = 41.7;
        strobe_ns = 83.3;
        hold_ns = 8.3;
        gap_ns = 16.7;
        sample_ns = 10.0;
        noe_with_ne = 1;
    end
    task write(input [7:0] addr, input [15:0] data);
        begin
            a = addr;
            ne = 0;
            dq = $random;
            drive = 1;
            #(setup_ns) nwe = 0;
            dq = data;
            #(strobe_ns) nwe = 1;
            #(hold_ns) ne = 1;
            drive = 0;
            a = $random;
            #(gap_ns);
        end
    endtask
    task read(input [7:0] addr, output [15:0] data);
        begin
            a = addr;
            ne = 0;
            if (noe_with_ne) noe = 0;
            #(setup_ns) noe = 0;
            #(strobe_ns - sample_ns) data = d;
            #(sample_ns) noe = 1;
            ne = 1;
            a = $random;
            #(gap_ns);
        end
    endtask
endmodule
