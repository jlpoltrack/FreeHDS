// One position's colour below the MCU's frame: the references over CH1 over CH2 over the graticule over black (stock's
// screenshots; the references as FreeHDS draws them under stock, over its traces). x, y pass through every place in order (the pattern counts steps); colour 4 clocks on, 1 more per late q.
module trace_pixel (
    input             clk,
    input      [8:0]  x,
    input      [7:0]  y,
    output     [8:0]  col,              // the column to read; its {top, bottom} rows in qa, qb a clock or more later
    input      [15:0] qa,
    input      [15:0] qb,
    input      [1:0]  show,             // CH1, CH2
    input             grid,
    input      [15:0] c_ch1,            // stock's colours: C2, C3, CD for dots and axes, C7 for border and ticks
    input      [15:0] c_ch2,
    input      [15:0] c_dot,
    input      [15:0] c_edge,
    input      [15:0] qr0,              // the reference slots' {top, bottom} rows, as qa
    input      [15:0] qr1,
    input      [1:0]  r_show,
    input      [15:0] c_ref,
    output reg [15:0] below
);
    reg  [8:0]  px;
    reg  [7:0]  py;
    reg  [2:0]  x5, y5;                 // place within 5 and 25 pixels from the border's column and row
    reg  [4:0]  x25, y25;
    reg         in1, edge1, dot1;
    reg  [1:0]  on3;
    reg         ref3;
    reg         edge3, dot3;
    initial begin
        {px, py, x5, y5, x25, y25} = {17'd0, 16'd0};
        {in1, edge1, dot1, on3, ref3, edge3, dot3, below} = {3'd0, 5'd0, 16'd0};
    end
    wire area = px >= 9'd11 && px <= 9'd310 && py >= 8'd20 && py <= 8'd219;
    wire border = ((px == 9'd10 || px == 9'd311) && py >= 8'd19 && py <= 8'd220) ||
                  ((py == 8'd19 || py == 8'd220) && px >= 9'd10 && px <= 9'd311);
    wire mark = px != 9'd310 && py != 8'd219;   // the last column and row of the area take no ticks across them
    wire tick = area && (((py <= 8'd21 || py >= 8'd218) && x5 == 3'd0 && px != 9'd310) ||
                         ((px <= 9'd12 || px >= 9'd309) && y5 == 3'd0 && py != 8'd219));
    wire dot  = area && mark && (((x25 == 5'd0 || (px >= 9'd159 && px <= 9'd161)) && y5 == 3'd0) ||
                                 ((y25 == 5'd0 || (py >= 8'd118 && py <= 8'd120)) && x5 == 3'd0));
    assign col = px - 9'd11;
    always @(posedge clk) begin
        // 1: the position, and where it sits in the graticule's pattern
        px <= x;
        py <= y;
        if (x != px) begin
            x5  <= x == 9'd10 || x5 == 3'd4 ? 3'd0 : x5 + 3'd1;
            x25 <= x == 9'd10 || x25 == 5'd24 ? 5'd0 : x25 + 5'd1;
        end
        if (y != py) begin
            y5  <= y == 8'd19 || y5 == 3'd4 ? 3'd0 : y5 + 3'd1;
            y25 <= y == 8'd19 || y25 == 5'd24 ? 5'd0 : y25 + 5'd1;
        end
        // 2: the graticule (the column's spans are read meanwhile)
        in1   <= area;
        edge1 <= border || tick;
        dot1  <= dot;
        // 3: within a span
        on3   <= {in1 && show[1] && py >= qb[15:8] && py <= qb[7:0], in1 && show[0] && py >= qa[15:8] && py <= qa[7:0]};
        ref3  <= in1 && ((r_show[0] && py >= qr0[15:8] && py <= qr0[7:0]) ||
                         (r_show[1] && py >= qr1[15:8] && py <= qr1[7:0]));
        {edge3, dot3} <= {edge1 && grid, dot1 && grid};
        // 4: the colour
        below <= ref3 ? c_ref : on3[0] ? c_ch1 : on3[1] ? c_ch2 : edge3 ? c_edge : dot3 ? c_dot : 16'h0000;
    end
endmodule
