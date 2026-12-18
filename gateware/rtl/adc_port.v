// The ADC's clocks, off until the MCU turns them on, and its two data bytes, each taken on our rising or falling edge.
// Interleaved, half B's clock runs half a period late: b is 4 ns after a. Which edge and phase are clear is per unit.
`include "fh_regs.vh"
module adc_port (
    input             clk,
    input             rst,
    input             open,         // the lock's ADC group: shut, the clocks stop
    input             wr,
    input             wr_hw,        // writes while unlocked
    input      [7:0]  wa,
    input      [3:0]  wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    input      [7:0]  a_rise,       // from the pads' DDR registers
    input      [7:0]  a_fall,
    input      [7:0]  b_rise,
    input      [7:0]  b_fall,
    output reg        clk_on,       // half A's clock, and half B's in step with it
    output reg        clk_late,     // half B's clock half a period late instead
    output reg signed [7:0] s_a,
    output reg signed [7:0] s_b
);
    reg [7:0]  a1, b1;
    reg [1:0]  fall;
    reg        binary, test;
    reg [15:0] count;
    initial {fall, clk_late, clk_on} = 4'b0000;     // the ADC's clock is off from configuration on
    always @(posedge clk) begin
        a1 <= fall[0] ? a_fall : a_rise;
        b1 <= fall[1] ? b_fall : b_rise;
        count <= count + 16'd1;     // the test pattern: {b, a} counts clocks
        s_a <= test ? count[7:0] : {a1[7] ^ binary, a1[6:0]};
        s_b <= test ? count[15:8] : {b1[7] ^ binary, b1[6:0]};
        if (wr_hw && wa == `R_ADC_CLOCK) begin     // late is taken only while the clocks are off
            {fall, clk_on} <= {wd[3:2], wd[0]};
            if (!clk_on && open) clk_late <= wd[1];
        end
        if (wr && wa == `R_ADC_DATA) {test, binary} <= wd[1:0];
        rd <= ra == `R_ADC_CLOCK ? {12'd0, fall, clk_late, clk_on} : ra == `R_ADC_DATA ? {14'd0, test, binary} :
              ra == `R_ADC_LIVE ? {s_b, s_a} : 16'd0;
        if (rst || !open) {fall, clk_on} <= 3'b000;        // late only with the clocks off: kept until the next reset
        if (rst) clk_late <= 1'b0;
        if (rst) begin
            {test, binary} <= 2'b00;
            count <= 16'd0;
        end
    end
endmodule
