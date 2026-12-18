// The 600 screen points: each column's span as {highest, lowest} top byte per channel, written by trace_cols into the
// bank not shown and swapped with the column store, so POINTS_DATA gives what the screen shows.
`include "fh_regs.vh"
module points (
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
    input             swap              // trace_layer's: a pass is in
);
    // Each channel's two banks, 512 x 16, one ERAM9K each; columns 300-511 keep 807F, no span
    reg  [15:0] a0 [0:511], a1 [0:511], b0 [0:511], b1 [0:511];
    reg  [15:0] qa0, qa1, qb0, qb1;
    reg         front, ch;
    reg  [8:0]  col;
    wire [15:0] q = ch ? (front ? qb1 : qb0) : (front ? qa1 : qa0);
    integer     i;
    initial begin
        for (i = 0; i < 512; i = i + 1) {a0[i], a1[i], b0[i], b1[i]} = {4{16'h807F}};
        {qa0, qa1, qb0, qb1, rd, front, ch, col} = {80'd0, 2'b00, 9'd0};
    end
    always @(posedge clk) begin
        if (we && front) {a0[wcol], b0[wcol]} <= {wd_a, wd_b};
        if (we && !front) {a1[wcol], b1[wcol]} <= {wd_a, wd_b};
        {qa0, qa1, qb0, qb1} <= {a0[col], a1[col], b0[col], b1[col]};
        if (swap) front <= !front;
        if (wr && wa == `R_POINTS_IDX) {ch, col} <= wd;
        else if (rd_end && ra == `R_POINTS_DATA) begin      // column 299 goes on to the other channel's 0
            col <= col == 9'd299 ? 9'd0 : col + 9'd1;
            if (col == 9'd299) ch <= !ch;
        end
        case (ra)
            `R_POINTS_IDX:  rd <= {6'd0, ch, col};
            `R_POINTS_DATA: rd <= q;
            default:        rd <= 16'd0;
        endcase
        if (rst) {front, ch, col} <= 11'd0;
    end
endmodule
