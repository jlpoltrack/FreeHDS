// A clock on a pad, through the pad's DDR register on that clock: high in the first half of each period, or with late in
// the second. on and late are taken over in the pad's own clock; without the PLL's lock the pad is low at once.
module clock_out (
    input  clk,
    input  alive,
    input  on,
    input  late,
    output pin
);
    reg [1:0] d;
    initial d = 2'b00;
    always @(posedge clk) d <= {on && late, on && !late};
    EG_LOGIC_ODDR #(.ASYNCRST("ENABLE")) ddr (.q(pin), .clk(clk), .d0(d[0]), .d1(d[1]), .rst(!alive));
endmodule
