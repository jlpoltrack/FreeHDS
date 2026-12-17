// Our clock on a pad, through the pad's DDR register: high in the first half of each period, or with late in the second.
module clock_out (
    input  clk,
    input  on,
    input  late,
    output pin
);
    EG_LOGIC_ODDR #(.ASYNCRST("DISABLE")) ddr (.q(pin), .clk(clk), .d0(on && !late), .d1(on && late), .rst(1'b0));
endmodule
