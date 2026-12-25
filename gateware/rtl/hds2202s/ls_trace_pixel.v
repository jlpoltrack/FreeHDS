// One position's colour below the MCU's frame: the references over CH1 over CH2 over the graticule over the rows the
// traces have reached and the picture's other captures (half as bright) over black (stock's screenshots; the references as FreeHDS draws them under
// stock, over its traces). x, y pass through every place in order (the pattern counts steps); colour 6 clocks on, with
// q up to 4 on.
module ls_trace_pixel (
    input             clk,
    input      [8:0]  x,
    input      [7:0]  y,
    output reg [8:0]  col,              // the column to read; its {top, bottom} rows in qa, qb a clock or more later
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
    input      [15:0] qpa,              // the rows CH1 and CH2 have reached, as qa; shown
    input      [15:0] qpb,
    input             p_show,
    input      [15:0] qla,              // the last capture's rows, bright where l_ok, qa's then dim
    input      [15:0] qlb,
    input             l_ok,
    output reg [15:0] below
);
    reg  [8:0]  px;
    reg  [7:0]  py;
    reg  [7:0]  pyq;                    // py a clock on, for the spans' compares: py stands by the panel, far from them (timing)
    reg         x10, y19;               // px is 10, py 19: the column and the row of the border
    reg         cx, cy;                 // the lowest bits a clock ago: each move is by one, as far as the counts go
    reg  [2:0]  x5, y5;                 // place within 5 and 25 pixels from the border's column and row
    reg  [4:0]  x25, y25;
    reg  [3:0]  bx1;                    // bx in parts, a clock ahead (timing): the high bits of 311 and 10, the low ones
    reg         ax, ay, bx, by, sx, sy, tx, ty, x0, y0, dx, dy;     // the compares the graticule is made from
    reg         in1;
    // The row is at or below a span's top, at or above its bottom, of qa, qb, qpa, qpb, qla, qlb, qr0 and qr1: joined a clock
    // later (timing), with what is drawn of which, still for frames
    reg  [7:0]  ge, le;
    reg         l_on;                   // the last capture's rows are shown, qa's and qb's then dim
    reg         edge4, dot4, edge5, dot5;
    reg  [5:0]  in5;                    // within the area, and shown: qa and qla, qb and qlb, qpa, qpb, qr0, qr1
    initial begin
        {px, py, cx, cy, x5, y5, x25, y25, col} = {19'd0, 16'd0, 9'd0 - 9'd11};
        {x10, y19} = 2'b00;
        {ax, ay, bx, by, sx, sy, tx, ty, x0, y0, dx, dy} = 12'd0;
        pyq = 8'd0;
        bx1 = 4'd0;
        {in1, edge4, dot4, edge5, dot5, in5, below} = {1'b0, 10'd0, 16'd0};
        {ge, le} = 16'd0;
        l_on = 1'b0;
    end
    wire        s_a  = ge[0] && le[0], s_b  = ge[1] && le[1], s_pa = ge[2] && le[2], s_pb = ge[3] && le[3];
    wire        s_la = ge[4] && le[4], s_lb = ge[5] && le[5], s_r0 = ge[6] && le[6], s_r1 = ge[7] && le[7];
    wire [1:0]  on5  = l_on ? {s_lb, s_la} : {s_b, s_a};
    wire [1:0]  was5 = {s_pb || (s_b && l_on), s_pa || (s_a && l_on)};
    wire        ref5 = s_r0 || s_r1;
    always @(posedge clk) begin
        // 1: the position; 2: where it sits in the graticule's pattern
        {px, py, x10, y19} <= {x, y, x == 9'd10, y == 8'd19};
        col <= x - 9'd11;
        pyq <= py;
        {cx, cy} <= {px[0], py[0]};
        if (px[0] != cx) begin
            x5  <= x10 || x5 == 3'd4 ? 3'd0 : x5 + 3'd1;
            x25 <= x10 || x25 == 5'd24 ? 5'd0 : x25 + 5'd1;
        end
        if (py[0] != cy) begin
            y5  <= y19 || y5 == 3'd4 ? 3'd0 : y5 + 3'd1;
            y25 <= y19 || y25 == 5'd24 ? 5'd0 : y25 + 5'd1;
        end
        // 2, 3: the graticule's parts (the column's spans are read meanwhile): the area, the border's lines, their length
        ax <= px >= 9'd11 && px <= 9'd310;
        ay <= py >= 8'd20 && py <= 8'd219;
        bx1 <= {px[8:4] == 5'h13, px[8:4] == 5'h00, px[3:0] == 4'h7, px[3:0] == 4'hA};
        bx <= (bx1[3] && bx1[1]) || (bx1[2] && bx1[0]);
        by <= py == 8'd19 || py == 8'd220;
        sx <= px >= 9'd10 && px <= 9'd311;
        sy <= py >= 8'd19 && py <= 8'd220;
        // ticks along the rows' and the columns' ends; the area's last column and row take none across them, nor dots
        tx <= (px <= 9'd12 || px >= 9'd309) && py != 8'd219;
        ty <= (py <= 8'd21 || py >= 8'd218) && px != 9'd310;
        {x0, y0} <= {x5 == 3'd0, y5 == 3'd0};
        dx <= (x25 == 5'd0 || (px >= 9'd159 && px <= 9'd161)) && px != 9'd310 && py != 8'd219;
        dy <= (y25 == 5'd0 || (py >= 8'd118 && py <= 8'd120)) && px != 9'd310 && py != 8'd219;
        in1   <= ax && ay;
        // 4: the graticule. 5: within a span
        edge4 <= grid && ((bx && sy) || (by && sx) || (in1 && ((ty && x0) || (tx && y0))));
        dot4  <= grid && in1 && ((dx && y0) || (dy && x0));
        {edge5, dot5} <= {edge4, dot4};
        in5 <= {6{in1}} & {r_show[1], r_show[0], show[1] && p_show, show[0] && p_show, show};
        ge <= {pyq >= qr1[15:8], pyq >= qr0[15:8], pyq >= qlb[15:8], pyq >= qla[15:8], pyq >= qpb[15:8], pyq >= qpa[15:8],
               pyq >= qb[15:8], pyq >= qa[15:8]};
        le <= {in5[5:4], in5[1:0], in5[3:0]} & {pyq <= qr1[7:0], pyq <= qr0[7:0], pyq <= qlb[7:0], pyq <= qla[7:0], pyq <= qpb[7:0], pyq <= qpa[7:0],
                          pyq <= qb[7:0], pyq <= qa[7:0]};
        l_on <= l_ok;
        // 6: the colour
        below <= ref5 ? c_ref : on5[0] ? c_ch1 : on5[1] ? c_ch2 : edge5 ? c_edge : dot5 ? c_dot :
                 was5[0] ? {1'b0, c_ch1[15:1]} & 16'h7BEF : was5[1] ? {1'b0, c_ch2[15:1]} & 16'h7BEF : 16'h0000;
    end
endmodule
