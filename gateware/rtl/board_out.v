// Backlight, buzzer and the probe compensation's square wave: buzzer and probe at stock's frequencies, the backlight's
// PWM at 10.41 kHz against stock's 9.99 (docs/gateware-registers.md).
`include "fh_regs.vh"
module board_out (
    input             clk,
    input             rst,
    input             live,         // low, clock or not: every output low
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    output reg        pin_light,    // high for BACKLIGHT of 1,001 steps, 10.4 kHz
    output reg        pin_buzzer,   // 2 kHz while BUZZER's bit 0 is 1
    output reg        pin_comp      // 1 kHz, always
);
    localparam [14:0] QUARTER = 15'd31_250;         // of a millisecond
    reg [9:0]  duty, run, count;
    reg [3:0]  step;
    reg        beep;
    reg [14:0] n;
    reg [1:0]  quarter;
    wire       over = count == 10'd1000;
    initial begin
        {duty, run, count} = 30'd0;
        step = 4'd0;
        beep = 1'b0;
        n = 15'd0;
        quarter = 2'd0;
        {pin_light, pin_buzzer, pin_comp} = 3'b000;
    end
    always @(posedge clk) begin
        step <= step == 4'd11 ? 4'd0 : step + 4'd1;
        if (step == 4'd11) begin
            count <= over ? 10'd0 : count + 10'd1;
            if (over) run <= duty;                  // a period is never cut by a new value
        end
        n <= n == QUARTER - 15'd1 ? 15'd0 : n + 15'd1;
        if (n == QUARTER - 15'd1) quarter <= quarter + 2'd1;
        if (wr && wa == `R_BACKLIGHT) duty <= wd > 16'd1000 ? 10'd1000 : wd[9:0];
        if (wr && wa == `R_BUZZER) beep <= wd[0];
        rd <= ra == `R_BACKLIGHT ? {6'd0, duty} : ra == `R_BUZZER ? {15'd0, beep} : 16'd0;
        if (rst) begin
            duty <= 10'd0;
            run  <= 10'd0;
            beep <= 1'b0;
        end
    end
    always @(posedge clk or negedge live)
        if (!live) {pin_light, pin_buzzer, pin_comp} <= 3'b000;
        else begin
            pin_light  <= count < run;
            pin_buzzer <= beep && quarter[0];
            pin_comp   <= quarter[1];
        end
endmodule
