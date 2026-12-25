// The HDS2202S's ADC (docs/hds2202s.md): two lanes of 8 LVDS pairs, one bit of the code a pair, 1 Gbit/s, each lane one
// channel at 1 GSa/s, with a 500 MHz clock beside them. Pins, bit order, clock tree and PLL settings are stock's image's.
// Four samples a lane come at c1 (250 MHz) and go into a small memory, two such words to a line of 16; the core takes a
// line a clock from 8 lines behind. Its clock is this PLL's c2 (clock_pick.v): the distance stands still, and is put
// right if it ever isn't (slips counts that; on the other clock, 11 ppm away, it happens every 0.5 ms).
module adc_front (
    input             ck,           // K3
    input      [7:0]  la,           // CH2's lane: B3 B2 C1 C3 D3 E2 F2 G3, bit 0 first
    input      [7:0]  lb,           // CH1's: H2 J3 K2 L3 M2 N3 P2 R2
    input             run,          // low: the PLL in reset, for as long as the ADC gives no clock
    output            clk_adc,      // 125 MHz
    output            locked,
    output            beat,         // turns over every 32 clocks of clk_adc, for the watchdog
    input             clk,          // the core's clock, from here on
    output     [127:0] lines,       // {lb, la}, eight samples each, the oldest lowest, offset binary; not registered
    output reg        steady,       // the distance was right the last 15 times
    output reg [7:0]  slips
);
    wire c0, c1, x3, x4, x_done;
    EG_PHY_PLL #(.FIN("500.000"), .REFCLK_DIV(2), .FBCLK_DIV(2), .FEEDBK_MODE("NOCOMP"), .FEEDBK_PATH("CLKC0_EXT"),
        .DPHASE_SOURCE("ENABLE"), .GMC_TEST(15), .CLKC0_ENABLE("ENABLE"), .CLKC0_DIV(2), .CLKC0_CPHASE(1),
        .CLKC0_FPHASE(0), .CLKC1_ENABLE("ENABLE"), .CLKC1_DIV(4), .CLKC1_CPHASE(3), .CLKC1_FPHASE(4),
        .CLKC2_ENABLE("ENABLE"), .CLKC2_DIV(8), .CLKC2_CPHASE(7), .CLKC2_FPHASE(0),
        .STDBY_ENABLE("DISABLE"), .PLLRST_ENA("ENABLE"), .SYNC_ENABLE("DISABLE"), .GMC_GAIN(6), .ICP_CURRENT(13),
        .KVCO(4), .LPF_CAPACITOR(1), .LPF_RESISTOR(2)
    ) pll (
        .refclk(ck), .fbclk(c0), .reset(!run), .stdby(1'b0), .clkc({x4, x3, clk_adc, c1, c0}), .extlock(locked),
        .psclk(1'b0), .psdown(1'b0), .psstep(1'b0), .psclksel(3'b000), .psdone(x_done), .load_reg(1'b0),
        .dclk(1'b0), .dcs(1'b0), .dwe(1'b0), .di(8'h00), .daddr(6'h00));

    wire [31:0] qa, qb;             // four samples of each lane a clock of c1
    genvar i;
    generate
        for (i = 0; i < 8; i = i + 1) begin : bits
            EG_LOGIC_IDDRx2 #(.ASYNCRST("DISABLE")) ia (.d(la[i]), .sclk(c0), .pclk(c1), .rst(1'b0), .q0(qa[i]),
                                                        .q1(qa[8+i]), .q2(qa[16+i]), .q3(qa[24+i]));
            EG_LOGIC_IDDRx2 #(.ASYNCRST("DISABLE")) ib (.d(lb[i]), .sclk(c0), .pclk(c1), .rst(1'b0), .q0(qb[i]),
                                                        .q1(qb[8+i]), .q2(qb[16+i]), .q3(qb[24+i]));
        end
    endgenerate
    reg [63:0] near, now;           // two registers on the way from the pads to the memory: one was 0.5 ns late
    reg        half;
    reg [5:0]  at;                  // the line being written, and two bits more for beat
    initial {half, at} = 7'd0;
    assign beat = at[5];
    always @(posedge c1) begin
        near <= {qb, qa};
        now  <= near;
        half <= !half;
        if (half) at <= at + 6'd1;
    end
    reg [63:0] old [0:15], new_ [0:15];
    always @(posedge c1) if (!half) old[at[3:0]] <= now;
    always @(posedge c1) if (half) new_[at[3:0]] <= now;

    reg [3:0] from;
    reg [2:0] seen;
    reg [3:0] times;
    initial {from, seen, times, steady, slips} = 20'd0;
    wire [63:0] o = old[from], n = new_[from];
    assign lines = {n[63:32], o[63:32], n[31:0], o[31:0]};
    always @(posedge clk) begin
        seen <= {seen[1:0], at[3]};
        from <= from + 4'd1;
        if (seen[1] && !seen[2]) begin          // line 8 was begun two to three clocks ago: from is best at 2
            if (from < 4'd6) begin
                if (times != 4'd15) times <= times + 4'd1;
            end else begin
                from  <= 4'd3;
                times <= 4'd0;
                slips <= slips + 8'd1;
            end
        end
        steady <= times == 4'd15;
    end
    wire unused = &{1'b0, x3, x4, x_done};
endmodule
