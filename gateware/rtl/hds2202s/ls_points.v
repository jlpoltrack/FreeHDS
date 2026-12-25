// The 600 screen points: each column's span as {highest, lowest} top byte per channel, written by trace_cols into the
// bank not shown and swapped with the column store, so POINTS_DATA gives what the screen shows.
`include "ls_regs.vh"
module ls_points (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [9:0]  wd,
    input      [7:0]  ra,
    input             rd_end,
    output reg [15:0] rd,
    input             we,
    input      [8:0]  wcol,
    input      [15:0] wd_a,
    input      [15:0] wd_b,
    input             swap,             // trace_layer's: a pass is in
    // CH2's rows of the last capture, for trace_layer: in the words past column 299, columns 0-211 in CH2's banks at the
    // column's complement, the others in CH1's at column + 128. Written to the bank shown, read from the one not shown:
    // neither port of the two has other work, and the swap turns the one into the other
    input             l_we,
    input      [8:0]  l_wcol,
    input      [15:0] l_wd,
    input      [8:0]  l_col,
    output reg [15:0] l_q               // two clocks after l_col
);
    // Each channel's two banks, 512 x 16, one ERAM9K each
    wire [15:0] qa0, qa1, qb0, qb1;
    reg         front, ch, past, past1, was_front, was_hi;
    reg  [15:0] q1a, q1b;               // the memories' words, a clock on, the channel's chosen after: their output is slow
    reg         w_we, w_hi;             // l_we's write a clock on: its place looked up (timing)
    reg  [8:0]  w_at;
    reg  [15:0] w_d;
    wire [8:0]  r_lo = ~l_col, r_hi = l_col + 9'd128;
    reg  [8:0]  col;
    ram9k #(.FILL(16'h807F)) a0 (.clk(clk), .we(front ? we : w_we && w_hi), .waddr(front ? wcol : w_at),
                                 .wdata(front ? wd_a : w_d), .raddr(front ? r_hi : col), .rdata(qa0));
    ram9k #(.FILL(16'h807F)) b0 (.clk(clk), .we(front ? we : w_we && !w_hi), .waddr(front ? wcol : w_at),
                                 .wdata(front ? wd_b : w_d), .raddr(front ? r_lo : col), .rdata(qb0));
    ram9k #(.FILL(16'h807F)) a1 (.clk(clk), .we(front ? w_we && w_hi : we), .waddr(front ? w_at : wcol),
                                 .wdata(front ? w_d : wd_a), .raddr(front ? col : r_hi), .rdata(qa1));
    ram9k #(.FILL(16'h807F)) b1 (.clk(clk), .we(front ? w_we && !w_hi : we), .waddr(front ? w_at : wcol),
                                 .wdata(front ? w_d : wd_b), .raddr(front ? col : r_lo), .rdata(qb1));
    initial begin
        {rd, front, ch, col} = {16'd0, 2'b00, 9'd0};
        {past, past1, was_front, was_hi, l_q, q1a, q1b} = 52'd0;
        {w_we, w_hi, w_at, w_d} = 27'd0;
    end
    always @(posedge clk) begin
        {w_we, w_hi, w_d} <= {l_we && !rst, l_wcol >= 9'd212, l_wd};
        w_at <= l_wcol >= 9'd212 ? l_wcol + 9'd128 : ~l_wcol;
        {past, was_front, was_hi} <= {col >= 9'd300, front, l_col >= 9'd212};
        l_q <= was_hi ? (was_front ? qa0 : qa1) : (was_front ? qb0 : qb1);
        {q1a, q1b, past1} <= {front ? qa1 : qa0, front ? qb1 : qb0, past};
        if (swap) front <= !front;
        if (wr && wa == `R_POINTS_IDX) {ch, col} <= wd;
        else if (rd_end && ra == `R_POINTS_DATA) begin      // column 299 goes on to the other channel's 0
            col <= col == 9'd299 ? 9'd0 : col + 9'd1;
            if (col == 9'd299) ch <= !ch;
        end
        case (ra)
            `R_POINTS_IDX:  rd <= {6'd0, ch, col};
            `R_POINTS_DATA: rd <= past1 ? 16'h807F : ch ? q1b : q1a;      // no span past the last column
            default:        rd <= 16'd0;
        endcase
        if (rst) {front, ch, col} <= 11'd0;
    end
endmodule
