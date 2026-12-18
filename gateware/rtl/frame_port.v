// The MCU's side of the frame store. Writing R_LCD_WRITE goes to the frame's first word; with its bit 0 at 1 each
// R_LCD_DATA write stores the next word, with 0 each R_LCD_DATA read gives the next one back (screenshots), from word,
// fetched ahead: the store's port is shared, so its own latency would sit in the bus's read. LCD_WRITE reads the place.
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
    output reg        gate,
    output     [14:0] fetch,        // the store's read side: the word at addr, then the one after
    input      [15:0] rdata,
    input      [14:0] at,           // rdata's address
    output reg [15:0] word          // R_LCD_DATA's read: the word at addr
);
    reg  prime;                     // word is not yet the one at addr
    wire more = addr != WORDS[14:0];
    assign fetch = prime ? addr : addr + 15'd1;
    initial {prime, word} = {1'b1, 16'd0};
    always @(posedge clk) begin
        we    <= wr && wa == `R_LCD_DATA && gate && more;
        wdata <= wd;
        if (prime && at == addr) {word, prime} <= {rdata, 1'b0};
        if (we || (rd_end && ra == `R_LCD_DATA && !gate && more)) addr <= addr + 15'd1;
        if (rd_end && ra == `R_LCD_DATA && !gate && more) begin
            word  <= rdata;                         // the one after, in long since
            prime <= at != addr + 15'd1;            // or, read faster than it came, fetched again
        end
        if (wr && wa == `R_LCD_WRITE) begin
            gate  <= wd[0];
            addr  <= 15'd0;
            prime <= 1'b1;
        end
        if (rst) begin
            we   <= 1'b0;
            gate <= 1'b0;
            addr <= 15'd0;
            prime <= 1'b1;
        end
    end
endmodule
