// What lies below the MCU's frame, at the panel's position and at the screen read-back's (shot.v): the column store
// and a trace_pixel for each. The panel's colour is ready 4 clocks after x, y move; the read-back's within 9.
module trace_layer (
    input             clk,
    input             rst,
    input      [8:0]  x,                // the panel's pixel, held at least 5 clocks
    input      [7:0]  y,
    input      [8:0]  sx,               // the read-back's
    input      [7:0]  sy,
    input      [1:0]  show,             // CH1, CH2
    input             grid,
    input      [15:0] c_ch1,            // stock's colours: C2, C3, CD for dots and axes, C7 for border and ticks
    input      [15:0] c_ch2,
    input      [15:0] c_dot,
    input      [15:0] c_edge,
    // the column store: written by trace_cols into the bank not shown
    input             we,
    input      [8:0]  wa,
    input      [15:0] wd_a,
    input      [15:0] wd_b,
    input             swap,             // a pass is in: show it
    output     [15:0] below,
    output     [15:0] s_below
);
    // Each channel's two banks, {top row, bottom row} a column: 512 x 16 each, one ERAM9K (as one 1024 x 32, TD wanted
    // an ERAM32K). One read port: the panel's in the clock after its position moves, the read-back's in the others.
    reg  [15:0] a0 [0:511], a1 [0:511], b0 [0:511], b1 [0:511];
    reg  [15:0] ra0, ra1, rb0, rb1, ha0, ha1, hb0, hb1, sa0, sa1, sb0, sb1;    // read; held for the panel, the shot
    reg         front, front2;          // the bank shown; as the reads were made
    reg  [8:0]  lx;
    reg  [7:0]  ly;
    reg         pnew, was;              // the panel's turn now; the read just made was its
    wire [8:0]  col, s_col;
    wire [8:0]  rad = pnew ? col : s_col;
    wire [15:0] qa0 = was ? ra0 : ha0, qa1 = was ? ra1 : ha1, qb0 = was ? rb0 : hb0, qb1 = was ? rb1 : hb1;
    integer     i;
    initial begin
        for (i = 0; i < 512; i = i + 1) {a0[i], a1[i], b0[i], b1[i]} = {4{16'hFF00}};
        {front, front2, lx, ly, pnew, was} = {2'b0, 17'd0, 2'b0};
        {ra0, ra1, rb0, rb1, ha0, ha1, hb0, hb1, sa0, sa1, sb0, sb1} = {12{16'd0}};
    end
    always @(posedge clk) begin
        if (we && front) {a0[wa], b0[wa]} <= {wd_a, wd_b};     // into the bank not shown
        if (we && !front) {a1[wa], b1[wa]} <= {wd_a, wd_b};
        {lx, ly} <= {x, y};
        pnew <= x != lx || y != ly;
        {ra0, ra1, rb0, rb1} <= {a0[rad], a1[rad], b0[rad], b1[rad]};
        was <= pnew;
        if (was) {ha0, ha1, hb0, hb1} <= {ra0, ra1, rb0, rb1};
        else {sa0, sa1, sb0, sb1} <= {ra0, ra1, rb0, rb1};
        front2 <= front;
        if (swap) front <= !front;
        if (rst) front <= 1'b0;
    end
    trace_pixel panel (.clk(clk), .x(x), .y(y), .col(col), .qa(front2 ? qa1 : qa0), .qb(front2 ? qb1 : qb0),
                       .show(show), .grid(grid), .c_ch1(c_ch1), .c_ch2(c_ch2), .c_dot(c_dot), .c_edge(c_edge),
                       .below(below));
    trace_pixel shot (.clk(clk), .x(sx), .y(sy), .col(s_col), .qa(front2 ? sa1 : sa0), .qb(front2 ? sb1 : sb0),
                      .show(show), .grid(grid), .c_ch1(c_ch1), .c_ch2(c_ch2), .c_dot(c_dot), .c_edge(c_edge),
                      .below(s_below));
endmodule
