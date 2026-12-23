// Simulation model of Anlogic's EG_LOGIC_IDDRx2: four bits, one at each edge of sclk, q0 the oldest, given at pclk's rise. Which four go
// together is of no interest to adc_front.v. Not Anlogic's code.
`timescale 1ns/1ps
module EG_LOGIC_IDDRx2 #(parameter ASYNCRST = "ENABLE") (output reg q0, q1, q2, q3, input d, sclk, pclk, rst);
    reg [3:0] s;
    initial {s, q0, q1, q2, q3} = 8'd0;
    always @(sclk) s <= {d, s[3:1]};
    always @(posedge pclk) {q3, q2, q1, q0} <= s;
    wire unused = &{1'b0, rst};
endmodule
