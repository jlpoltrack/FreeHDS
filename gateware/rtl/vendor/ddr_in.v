// A byte through the pads' DDR input registers: what the rising edge took, and what the falling edge before it took.
module ddr_in (
    input        clk,
    input  [7:0] pin,
    output [7:0] rise,
    output [7:0] fall
);
    genvar i;
    generate for (i = 0; i < 8; i = i + 1) begin : bit_
        EG_LOGIC_IDDR #(.ASYNCRST("DISABLE"), .PIPEMODE("PIPED")) ddr (.q0(rise[i]), .q1(fall[i]), .clk(clk), .d(pin[i]),
                                                                       .rst(1'b0));
    end endgenerate
endmodule
