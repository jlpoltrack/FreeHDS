// Simulation model of Anlogic's multi-boot port: counts the reloads the chip would do (rebootn low for 2.5 us or
// more) and the address it would load from.
`timescale 1ns/1ps
module EG_LOGIC_MBOOT #(parameter ADDR_SOURCE_SEL = "STATIC", parameter [7:0] STATIC_ADDR = 8'h00) (
    input       rebootn,
    input [7:0] dynamic_addr
);
    integer   reloads, glitches;
    reg [7:0] addr;
    realtime  fell;
    initial begin
        reloads = 0;
        glitches = 0;
        addr = 8'h00;
        fell = -1;
        #0 if (rebootn !== 1'b1) glitches = 1;  // must be high from configuration on
    end
    always @(negedge rebootn) fell = $realtime;
    always @(posedge rebootn) if (fell >= 0) begin
        if ($realtime - fell >= 2500.0) begin
            reloads = reloads + 1;
            addr = ADDR_SOURCE_SEL == "DYNAMIC" ? dynamic_addr : STATIC_ADDR;
        end else glitches = glitches + 1;
    end
endmodule
