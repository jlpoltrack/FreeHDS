// The MCU's side of the frame store. Writing R_LCD_WRITE goes to the frame's first word; with its bit 0 at 1 each
// R_LCD_DATA write stores the next word, with 0 each R_LCD_DATA read gives the next one back (screenshots). Reading
// R_LCD_WRITE tells the gate and the position.
`include "fh_regs.vh"
module frame_port #(parameter WORDS = 19200) (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    input             rd_end,
    output reg        we,
    output reg [14:0] addr,         // for reads too: the next word's
    output reg [15:0] wdata,
    output reg        gate
);
    wire more = addr != WORDS[14:0];
    always @(posedge clk) begin
        we    <= wr && wa == `R_LCD_DATA && gate && more;
        wdata <= wd;
        if (we || (rd_end && ra == `R_LCD_DATA && !gate && more)) addr <= addr + 15'd1;
        if (wr && wa == `R_LCD_WRITE) begin
            gate <= wd[0];
            addr <= 15'd0;
        end
        if (rst) begin
            we   <= 1'b0;
            gate <= 1'b0;
            addr <= 15'd0;
        end
    end
endmodule
