// Backlight PWM, buzzer, the probe compensation square and the LCD panel's serial setup port.
`include "fh_regs.vh"
module lcd_misc #(
    parameter PWM_DIV   = 6,            // 125 MHz / 6 / 1000: 20.8 kHz backlight
    parameter BUZZ_HALF = 0,            // buzzer half period in clocks; 0: a plain level (a buzzer with its own drive)
    parameter COMP_HALF = 62500,        // 1 kHz
    parameter SPI_HALF  = 63            // about 1 MHz
) (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    output reg        backlight,
    output reg        buzzer,
    output reg        comp,
    output reg        panel_cs_n,
    output reg        panel_sck,
    output reg        panel_sda
);
    reg [9:0]  duty, pwm;
    reg [2:0]  pre;
    reg        beep;
    reg [16:0] tone;
    reg [15:0] comp_n;
    reg [15:0] sh, held;
    reg        pending;
    reg [4:0]  bits;
    reg [5:0]  half;
    always @(posedge clk) begin
        if (wr && wa == `R_BACKLIGHT) duty <= wd > 16'd1000 ? 10'd1000 : wd[9:0];
        if (wr && wa == `R_BUZZER) beep <= wd != 16'd0;

        pre <= pre == PWM_DIV[2:0] - 3'd1 ? 3'd0 : pre + 3'd1;
        if (pre == 3'd0) pwm <= pwm == 10'd999 ? 10'd0 : pwm + 10'd1;
        backlight <= pwm < duty;

        if (BUZZ_HALF == 0) buzzer <= beep;
        else if (!beep) begin
            buzzer <= 1'b0;
            tone <= 17'd0;
        end else if (tone == 17'd0) begin
            buzzer <= !buzzer;
            tone <= BUZZ_HALF[16:0] - 17'd1;
        end else tone <= tone - 17'd1;

        comp_n <= comp_n == 16'd0 ? COMP_HALF[15:0] - 16'd1 : comp_n - 16'd1;
        if (comp_n == 16'd0) comp <= !comp;

        // 16 bits, first the top one, changed at the falling clock; a write during a transfer waits its turn
        if (wr && wa == `R_PANEL) begin
            held <= wd;
            pending <= 1'b1;
        end
        if (bits == 5'd0) begin
            panel_sck <= 1'b0;
            if (half != 6'd0) half <= half - 6'd1;
            else begin
                panel_cs_n <= 1'b1;
                if (pending && panel_cs_n) begin
                    if (!(wr && wa == `R_PANEL)) pending <= 1'b0;
                    sh <= held;
                    panel_sda <= held[15];
                    panel_cs_n <= 1'b0;
                    bits <= 5'd16;
                    half <= SPI_HALF[5:0];
                end else half <= panel_cs_n ? 6'd0 : SPI_HALF[5:0];
            end
        end else if (half != 6'd0) half <= half - 6'd1;
        else begin
            half <= SPI_HALF[5:0];
            panel_sck <= !panel_sck;
            if (panel_sck) begin
                bits <= bits - 5'd1;
                sh <= {sh[14:0], 1'b0};
                panel_sda <= sh[14];
            end
        end

        if (rst) begin
            duty <= 10'd0;
            pwm <= 10'd0;
            pre <= 3'd0;
            beep <= 1'b0;
            buzzer <= 1'b0;
            backlight <= 1'b0;
            tone <= 17'd0;
            comp_n <= 16'd0;
            comp <= 1'b0;
            pending <= 1'b0;
            bits <= 5'd0;
            half <= 6'd0;
            panel_cs_n <= 1'b1;
            panel_sck <= 1'b0;
            panel_sda <= 1'b0;
        end
    end
endmodule
