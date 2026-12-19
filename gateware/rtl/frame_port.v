// The MCU's side of the frame store: R_LCD_WRITE goes to word 0 and sets the gate (its bit 0); R_LCD_DATA then writes
// (gate open) or reads (closed) the next word. Reads come from word, fetched ahead, so the port's latency stays out.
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
    reg  [14:0] addr1;              // addr + 1, kept beside it: no adder before the store's 38 address inputs
    wire more = addr != WORDS[14:0];
    assign fetch = prime ? addr : addr1;
    initial {prime, word, addr1} = {1'b1, 16'd0, 15'd1};
    always @(posedge clk) begin
        we    <= wr && wa == `R_LCD_DATA && gate && more;
        wdata <= wd;
        if (prime && at == addr) {word, prime} <= {rdata, 1'b0};
        if (we || (rd_end && ra == `R_LCD_DATA && !gate && more)) {addr, addr1} <= {addr1, addr1 + 15'd1};
        if (rd_end && ra == `R_LCD_DATA && !gate && more) begin
            word  <= rdata;                         // the one after, in long since
            prime <= at != addr1;                   // or, read faster than it came, fetched again
        end
        if (wr && wa == `R_LCD_WRITE) begin
            gate  <= wd[0];
            {addr, addr1} <= {15'd0, 15'd1};
            prime <= 1'b1;
        end
        if (rst) begin
            we   <= 1'b0;
            gate <= 1'b0;
            {addr, addr1} <= {15'd0, 15'd1};
            prime <= 1'b1;
        end
    end
endmodule
