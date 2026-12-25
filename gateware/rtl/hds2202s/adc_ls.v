// The HDS2202S's side of the converter, registers 50-53 and 58-5A (docs/gateware-registers.md "On the HDS2202S"): its
// clock's PLL and the core's change to it, the lines and the serial ports of the ADC and the sample clock's chip, and
// its samples, eight of each channel a clock. Serial words go as stock sends them: the select low, the clock idle low, the highest
// bit first, changed at the clock's fall; 1.6 us a half bit.
`include "ls_regs.vh"
module adc_ls #(parameter [7:0] HALF = 8'd200) (
    input              clk,
    input              rst,
    input              alive,       // the system PLL's lock and edges on clk: straight from hds2202s_top.v
    input              open,        // the lock's ADC group: shut, the lines rest and the core goes back to its own clock
    input              wr,
    input              wr_hw,
    input      [7:0]   wa,
    input      [15:0]  wd,
    input      [7:0]   ra,
    output     [15:0]  rd,
    input      [127:0] lines,       // {CH1's lane, CH2's}
    input      [11:0]  state,       // {slips, steady; taken, good, locked: from other clocks}
    output reg         run,         // the ADC's PLL out of reset
    output reg         want,        // the core onto the ADC's clock
    output     [2:0]   pin_ctl,     // {P7, R7, R5}: stock's F9, R5 its bit 0 turned
    output     [3:0]   pin_adc,     // {T5, P6: CH2's and CH1's selects, T4 data, P5 clock}
    output     [2:0]   pin_chip,    // {E7 select, E8 data, D8 clock}
    output reg [63:0]  s_a,         // CH1, signed, the oldest sample lowest
    output reg [63:0]  s_b          // CH2
);
    reg [2:0]  ctl;
    reg [15:0] low;                 // the low half of the next word
    reg [2:0]  sel_n;               // {the clock's chip, CH2's half, CH1's}
    reg        sclk, chip;
    reg [31:0] sh;
    reg [7:0]  t;
    reg        t_0;                 // t is 0 while busy, found a clock ahead
    reg [6:0]  left;                // half bits to come, and two more: the select up, then a pause
    reg [2:0]  s1, s2;              // taken, good, locked in our clock
    reg        test;
    reg [12:0] count;
    reg        ask;                 // for the PLL
    reg [5:0]  away;                // clocks since the core was last on the ADC's clock or bound for it
    wire       busy = left != 7'd0;
    reg [15:0] rd4;                 // 50 to 53, by the address's low bits; whether it is one of them
    reg        in4;
    initial {rd4, in4} = 17'd0;
    initial {s_a, s_b} = 128'd0;
    // The writes, a clock on: the bus's registers stand far from the converter's pads (timing)
    reg        w_ctl, w_clock, w_data, w_low, w_adc, w_chip;
    reg [15:0] w_d;
    initial {w_ctl, w_clock, w_data, w_low, w_adc, w_chip, w_d} = 22'd0;
    always @(posedge clk) begin
        w_ctl   <= wr_hw && wa == `R_LS_CTL && !rst;
        w_clock <= wr_hw && wa == `R_LS_CLOCK && !rst;
        w_adc   <= wr_hw && wa == `R_LS_ADC && !rst;
        w_chip  <= wr_hw && wa == `R_LS_CHIP && !rst;
        w_data  <= wr && wa == `R_ADC_DATA && !rst;
        w_low   <= wr && wa == `R_LS_LOW && !rst;
        w_d     <= wd;
    end
    initial begin
        {run, want, ctl, sclk, chip, left, test} = 15'd0;
        sel_n = 3'b111;
        {s1, s2, count, low, sh, t} = 75'd0;
        {ask, away, t_0} = 8'd0;
    end
    assign pin_ctl  = {ctl[2:1], !ctl[0]};
    assign pin_adc  = {sel_n[1:0], sh[31] && !chip, sclk && !chip};
    assign pin_chip = {sel_n[2], sh[31] && chip, sclk && chip};

    always @(posedge clk or negedge alive)
        if (!alive) {ctl, want} <= 4'd0;
        else if (rst || !open) {ctl, want} <= 4'd0;
        else begin
            if (w_ctl) ctl <= w_d[2:0];
            if (w_clock) want <= &w_d[1:0];
        end

    localparam [63:0] TOP = 64'h8080808080808080;
    integer i;
    always @(posedge clk) begin
        {s2, s1} <= {s1, state[2:0]};
        // The PLL is never reset under a core that runs on it, or that may be about to (0.5 us of clock_pick's 10 MHz)
        if (rst || !open) ask <= 1'b0;
        else if (w_clock) ask <= w_d[0];
        away <= want || s2[2] ? 6'd0 : away == 6'd63 ? away : away + 6'd1;
        if (ask) run <= 1'b1;
        else if (away == 6'd63) run <= 1'b0;
        if (w_data) test <= w_d[1];
        count <= count + 13'd1;
        for (i = 0; i < 8; i = i + 1) begin     // the test pattern counts samples: CH1 its low byte, CH2 the next
            s_a[8*i +: 8] <= test ? {count[4:0], i[2:0]} : lines[64 + 8*i +: 8] ^ TOP[7:0];
            s_b[8*i +: 8] <= test ? count[12:5] : lines[8*i +: 8] ^ TOP[7:0];
        end

        if (w_low) low <= w_d;
        if (busy) begin
            t   <= t_0 ? HALF - 8'd1 : t - 8'd1;
            t_0 <= t == 8'd1;
            if (t_0) begin
                left <= left - 7'd1;
                if (left > 7'd2) begin
                    sclk <= !sclk;
                    if (sclk) sh <= sh << 1;
                end else sel_n <= 3'b111;
            end
        end else if (open && (w_adc || w_chip)) begin
            t     <= HALF - 8'd1;
            t_0   <= 1'b0;
            chip  <= w_chip;
            sh    <= w_chip ? {w_d, low} : {w_d[7:0], low, 8'd0};
            left  <= w_chip ? 7'd66 : 7'd50;
            sel_n <= w_chip ? 3'b011 : w_d[8] ? 3'b110 : 3'b101;
        end
        if (rst || !open) begin
            {sclk, left} <= 8'd0;
            sel_n <= 3'b111;
            sh    <= 32'd0;
        end
        if (rst) test <= 1'b0;

        rd4 <= ra[1:0] == 2'd0 ? {state[11:4], state[3], s2, 2'b00, want, run} :    // LS_CLOCK
               ra[1:0] == 2'd1 ? {14'd0, test, 1'b0} :                              // ADC_DATA
               ra[1:0] == 2'd2 ? {s_b[7:0], s_a[7:0]} : {busy, 12'd0, ctl};         // ADC_LIVE, LS_CTL
        in4 <= ra[7:2] == 6'h14;
    end
    assign rd = rd4 & {16{in4}};
endmodule
