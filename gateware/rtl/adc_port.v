// The ADC's pads: its two clocks, off until the MCU turns them on, and its two data bytes. Interleaved, half B's clock
// runs half a period late, so b is 4 ns after a. Whether data arrives clear of our clock edge is for the board to show.
`include "fh_regs.vh"
module adc_port (
    input             clk,
    input             rst,
    input             wr,
    input             wr_hw,        // writes while unlocked
    input      [7:0]  wa,
    input      [1:0]  wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    input      [7:0]  pin_a,
    input      [7:0]  pin_b,
    output reg        clk_on,       // half A's clock, and half B's in step with it
    output reg        clk_late,     // half B's clock half a period late instead
    output reg signed [7:0] s_a,
    output reg signed [7:0] s_b
);
    (* iob = "true" *) reg [7:0] a1, b1;
    reg        binary, test;
    reg [15:0] count;
    initial {clk_late, clk_on} = 2'b00;     // the ADC's clock is off from configuration on
    always @(posedge clk) begin
        a1 <= pin_a;
        b1 <= pin_b;
        count <= count + 16'd1;     // the test pattern: {b, a} counts clocks
        s_a <= test ? count[7:0] : {a1[7] ^ binary, a1[6:0]};
        s_b <= test ? count[15:8] : {b1[7] ^ binary, b1[6:0]};
        if (wr_hw && wa == `R_ADC_CLOCK) {clk_late, clk_on} <= wd;
        if (wr && wa == `R_ADC_DATA) {test, binary} <= wd;
        rd <= ra == `R_ADC_CLOCK ? {14'd0, clk_late, clk_on} : ra == `R_ADC_DATA ? {14'd0, test, binary} :
              ra == `R_ADC_LIVE ? {s_b, s_a} : 16'd0;
        if (rst) begin
            {clk_late, clk_on} <= 2'b00;
            {test, binary} <= 2'b00;
            count <= 16'd0;
        end
    end
endmodule
