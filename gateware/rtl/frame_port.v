// The MCU's side of the frame store: writing 1 to R_LCD_WRITE starts a frame at its first word, each R_LCD_DATA write
// stores the next one. Words past the last, or with the gate at 0, go nowhere.
`include "fh_regs.vh"
module frame_port #(parameter WORDS = 19200) (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    output reg        we,
    output reg [14:0] waddr,
    output reg [15:0] wdata
);
    reg        gate;
    reg [14:0] next;
    wire       take = wr && wa == `R_LCD_DATA && gate && next != WORDS[14:0];
    always @(posedge clk) begin
        we    <= take;
        waddr <= next;
        wdata <= wd;
        if (take) next <= next + 15'd1;
        if (wr && wa == `R_LCD_WRITE) begin
            gate <= wd[0];
            next <= 15'd0;
        end
        if (rst) begin
            we   <= 1'b0;
            gate <= 1'b0;
            next <= 15'd0;
        end
    end
endmodule
