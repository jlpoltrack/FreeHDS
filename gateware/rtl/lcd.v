// 320 x 240 RGB panel: the MCU's 4-bpp frame over the traces over the graticule. All in the 125 MHz domain, a pixel
// every PDIV clocks. Data changes at the falling edge of lcd_clk. Panel timings are the common ones for this size
// (unverified: the panel is not identified, docs/gateware.md).
`include "fh_regs.vh"
module lcd #(
    parameter PDIV = 20,                                    // 6.25 MHz
    parameter H_BLANK = 70, H_FP = 8, H_SYNC = 4,           // pixels
    parameter V_BLANK = 18, V_FP = 4, V_SYNC = 2            // lines
) (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    // trace columns
    input             col_we,
    input             col_ch,
    input      [8:0]  col,
    input      [15:0] col_data,
    input             scan_done,
    output reg        swap_wait,        // a drawn set waits for the next frame
    output reg        vblank,           // one pulse a frame
    output reg        lcd_clk,
    output reg        lcd_hs_n,
    output reg        lcd_vs_n,
    output reg        lcd_de,
    output reg [15:0] lcd_rgb           // RGB565
);
    localparam W = 320, H = 240;
    localparam GX = 10, GY = 19;                            // the graticule's corner, as stock's (scope_screen.h)
    localparam HT = W + H_BLANK, VT = H + V_BLANK;

    // The MCU's frame: 19,200 words of four pixels, in stock's order
    (* ram_style = "bram_9k" *) reg [15:0] frame [0:19199];
    reg        gate;
    reg [14:0] fw;
    reg        f_we;
    reg [14:0] f_wa;
    reg [15:0] f_wd;
    reg [14:0] fr;
    reg [15:0] fq;
    always @(posedge clk) begin
        f_we <= wr && wa == `R_LCD_DATA && gate && fw < 15'd19200;
        f_wa <= fw;
        f_wd <= wd;
        if (wr && wa == `R_LCD_WRITE) begin
            gate <= wd[0];
            fw <= 15'd0;
        end else if (wr && wa == `R_LCD_DATA && gate && fw < 15'd19200) fw <= fw + 15'd1;
        if (rst) begin
            gate <= 1'b0;
            fw <= 15'd0;
            f_we <= 1'b0;
        end
    end
    always @(posedge clk) if (f_we) frame[f_wa] <= f_wd;
    always @(posedge clk) fq <= frame[fr];

    // Column spans, two sets: one shown, one being drawn
    (* ram_style = "bram_9k" *) reg [15:0] cols [0:2047];
    reg        shown;
    reg [10:0] cr;
    reg [15:0] cq;
    always @(posedge clk) if (col_we) cols[{!shown, col_ch, col}] <= col_data;
    always @(posedge clk) cq <= cols[cr];

    // Settings
    reg [1:0]  layers;
    reg [15:0] pal [0:15];
    reg [4:0]  ctrl;                                        // bit 0 CH1, 1 CH2, 2 graticule, 3 CH2 on top, 4 no swap
    reg [15:0] col1, col2, colg;
    integer i;
    always @(posedge clk) begin
        if (wr) case (wa)
            `R_LAYERS:   layers <= wd[1:0];
            `R_DSP_CTRL: ctrl <= wd[4:0];
            `R_DSP_COL1: col1 <= wd;
            `R_DSP_COL2: col2 <= wd;
            `R_DSP_COLG: colg <= wd;
            default: if (wa >= 8'hC0 && wa <= 8'hCC) pal[wa[3:0] + 4'd3] <= wd;
        endcase
        pal[1] <= 16'hFFFF;                                 // fixed, as stock's
        pal[2] <= 16'h0000;
        if (rst) begin
            layers <= 2'd1;
            ctrl <= 5'b00111;
            col1 <= 16'hFF20;
            col2 <= 16'h07FF;
            colg <= 16'h4A69;
            for (i = 0; i < 16; i = i + 1) pal[i] <= 16'h0000;
        end
    end

    // Scan-out
    reg [4:0]  ph;
    reg [8:0]  x, y;
    reg [14:0] row;                                         // the line's first word in the frame
    wire active = x < W && y < H;
    reg  [4:0] gx5, gy5;                                    // place inside a 25-pixel division
    reg  [3:0] gxn, gyn;                                    // division
    wire [8:0] cx = x - (GX + 2);
    wire in_rows = y >= GY && y <= GY + 200;
    wire in_grid = in_rows && x >= GX && x <= GX + 300;
    wire in_cols = in_rows && x >= GX + 2 && x < GX + 302;
    wire signed [9:0] v = $signed({1'b0, 9'd119}) - $signed({1'b0, y});
    reg  signed [9:0] v_q;
    reg  [3:0]  nib;
    reg         hit1, hit2, dot;
    reg  [15:0] under, over;
    wire        span = cq[15:8] != 8'h80 && $signed(cq[7:0]) <= v_q && $signed(cq[15:8]) >= v_q &&
                       $signed(cq[7:0]) <= $signed(cq[15:8]);
    always @(posedge clk) begin
        vblank <= 1'b0;
        ph <= ph == PDIV[4:0] - 5'd1 ? 5'd0 : ph + 5'd1;
        v_q <= v;
        case (ph)
            5'd0: begin
                fr <= row + {8'd0, x[8:2]};
                cr <= {shown, 1'b0, cx};
            end
            5'd1: cr <= {shown, 1'b1, cx};
            5'd3: begin                                     // cq: CH1's span, fq: the four pixels
                case (x[1:0])
                    2'd0: nib <= fq[7:4];
                    2'd1: nib <= fq[3:0];
                    2'd2: nib <= fq[15:12];
                    2'd3: nib <= fq[11:8];
                endcase
                dot <= in_grid && ((gx5 == 5'd0 && (gy5 % 5 == 0 || gxn == 4'd6)) ||
                                   (gy5 == 5'd0 && (gx5 % 5 == 0 || gyn == 4'd4)));
            end
            5'd5: hit2 <= in_cols && span && ctrl[1];
            5'd6: begin
                under <= !layers[1] ? 16'h0000 : (hit2 && (ctrl[3] || !hit1)) ? col2 : hit1 ? col1 :
                         (dot && ctrl[2]) ? colg : 16'h0000;
                over  <= pal[nib];
            end
            default: ;
        endcase
        if (ph == 5'd2) cr <= {shown, 1'b1, cx};
        if (ph == PDIV[4:0] / 2 - 1) lcd_clk <= 1'b1;
        if (ph == PDIV[4:0] - 5'd1) begin
            lcd_clk  <= 1'b0;
            lcd_de   <= active;
            lcd_rgb  <= !active ? 16'h0000 : nib != 4'd0 ? over : under;
            lcd_hs_n <= !(x >= W + H_FP && x < W + H_FP + H_SYNC);
            lcd_vs_n <= !(y >= H + V_FP && y < H + V_FP + V_SYNC);
            if (x == HT - 1) begin
                x <= 9'd0;
                gx5 <= 5'd15;                               // x = 10 is a line
                gxn <= 4'd15;
                if (y == VT - 1) begin
                    y <= 9'd0;
                    row <= 15'd0;
                    gy5 <= 5'd6;                            // y = 19 is a line
                    gyn <= 4'd15;
                end else begin
                    y <= y + 9'd1;
                    if (y < H) row <= row + 15'd80;
                    gy5 <= gy5 == 5'd24 ? 5'd0 : gy5 + 5'd1;
                    if (gy5 == 5'd24) gyn <= gyn + 4'd1;
                end
                if (y == H - 1) begin
                    vblank <= 1'b1;
                    if (swap_wait && !ctrl[4]) begin
                        shown <= !shown;
                        swap_wait <= 1'b0;
                    end
                end
            end else begin
                x <= x + 9'd1;
                gx5 <= gx5 == 5'd24 ? 5'd0 : gx5 + 5'd1;
                if (gx5 == 5'd24) gxn <= gxn + 4'd1;
            end
        end
        if (scan_done) swap_wait <= 1'b1;
        if (rst) begin
            ph <= 5'd0;
            x <= 9'd0;
            y <= 9'd0;
            row <= 15'd0;
            gx5 <= 5'd15;
            gxn <= 4'd15;
            gy5 <= 5'd6;
            gyn <= 4'd15;
            shown <= 1'b0;
            swap_wait <= 1'b0;
            lcd_clk <= 1'b0;
            lcd_de <= 1'b0;
            lcd_hs_n <= 1'b1;
            lcd_vs_n <= 1'b1;
            lcd_rgb <= 16'd0;
        end
    end
    always @(posedge clk) if (ph == 5'd2) hit1 <= in_cols && span && ctrl[0];
endmodule
