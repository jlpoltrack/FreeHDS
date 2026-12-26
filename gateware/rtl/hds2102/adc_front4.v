// The HDS2102's ADC (docs/hds2102.md): the HDS2202S's two lanes of 8 LVDS pairs at half the rate, 500 Mbit/s, one channel
// each at 500 MSa/s, with, likely, a 250 MHz clock beside them. Balls and dividers are stock's image's.
// Four samples a lane come at c1 (125 MHz) and go into a small memory, a word a clock; the core takes a word a clock from
// some words behind, on this PLL's c2 (clock_pick.v). The distance is watched and put right as in adc_front.v.
module adc_front4 (
    input             ck,           // K3
    input      [7:0]  la,           // CH2's lane: B3 B2 C1 C3 D3 E2 F2 G3, bit 0 first
    input      [7:0]  lb,           // CH1's: H2 J3 K2 L3 M2 N3 P2 R2
    input             run,          // low: the PLL in reset, for as long as the ADC gives no clock
    output            clk_adc,      // 125 MHz
    output            locked,
    output            beat,         // turns over every 32 clocks of clk_adc, for the watchdog
    input             clk,          // the core's clock, from here on
    output     [63:0] lines,        // {lb, la}, four samples each, the oldest lowest, offset binary; not registered
    output reg        steady,       // the distance was right the last 15 times
    output reg [7:0]  slips
);
    wire c0, c1, x3, x4, x_done;
    EG_PHY_PLL #(.FIN("250.000"), .REFCLK_DIV(1), .FBCLK_DIV(1), .FEEDBK_MODE("NOCOMP"), .FEEDBK_PATH("CLKC0_EXT"),
        .DPHASE_SOURCE("ENABLE"), .GMC_TEST(15), .CLKC0_ENABLE("ENABLE"), .CLKC0_DIV(4), .CLKC0_CPHASE(3),
        .CLKC0_FPHASE(0), .CLKC1_ENABLE("ENABLE"), .CLKC1_DIV(8), .CLKC1_CPHASE(7), .CLKC1_FPHASE(0),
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
    reg [63:0] now;
    reg [5:0]  at;                  // the word being written, and two bits more for beat
    initial at = 6'd0;
    assign beat = at[5];
    always @(posedge c1) begin
        now <= {qb, qa};
        at  <= at + 6'd1;
    end
    reg [63:0] word [0:15];
    always @(posedge c1) word[at[3:0]] <= now;

    reg [3:0] from;
    reg [2:0] seen;
    reg [3:0] times;
    initial {from, seen, times, steady, slips} = 20'd0;
    assign lines = word[from];
    always @(posedge clk) begin
        seen <= {seen[1:0], at[3]};
        from <= from + 4'd1;
        if (seen[1] && !seen[2]) begin          // word 8 was begun two to three clocks ago: from is best at 2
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
