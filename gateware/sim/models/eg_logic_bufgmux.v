// Simulation model of Anlogic's clock switch as clock_pick.v uses it: each side lets go at its own clock's fall and takes over, at its
// own fall too, only once the other has. A side without a clock never lets go. Not Anlogic's code.
`timescale 1ns/1ps
module EG_LOGIC_BUFGMUX #(parameter INIT_OUT = "0", parameter PRESELECT_I0 = "TRUE", parameter PRESELECT_I1 = "FALSE") (
    output o, input i0, i1, s);
    reg q0, q1;
    initial begin
        q0 = 1'b1;
        q1 = 1'b0;
        if (INIT_OUT != "0" || PRESELECT_I0 != "TRUE" || PRESELECT_I1 != "FALSE") $fatal(1, "BUFGMUX model: only I0 first");
    end
    always @(negedge i0) q0 <= !s && !q1;
    always @(negedge i1) q1 <= s && !q0;
    assign o = (i0 && q0) || (i1 && q1);
endmodule
