// Simulation model of the ADC: each half samples its input on its own clock's rising edge and gives the code some
// clocks later, DELAY_NS after an edge. The input is a code already: what the testbench puts on in_a and in_b.
`timescale 1ns/1ps
module adc_mxt2088 #(parameter real DELAY_NS = 3.0) (
    input            clk_a,
    input            clk_b,
    input      [7:0] in_a,
    input      [7:0] in_b,
    output reg [7:0] d_a,
    output reg [7:0] d_b
);
    reg [31:0] pa, pb;
    always @(posedge clk_a) begin
        pa <= {pa[23:0], in_a};
        d_a <= #(DELAY_NS) pa[31:24];
    end
    always @(posedge clk_b) begin
        pb <= {pb[23:0], in_b};
        d_b <= #(DELAY_NS) pb[31:24];
    end
endmodule
