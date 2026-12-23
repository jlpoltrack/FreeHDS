// The core's clock on the HDS2202S: 125 MHz from the 10 MHz, or the ADC's own 125 MHz, which the samples come with (the
// two have an oscillator each, some 10 ppm apart on the one measured). The ADC's is taken when asked for and only while its
// PLL is locked and it counts right against the 10 MHz; if it stops or strays, the core is back on the other within 2
// or 100 us, and stays there until it is asked for anew. Everything here but the switch runs from the 10 MHz.
// The switch lets go of a clock only at that clock's own edges. A PLL that loses its reference runs on, so it has them;
// should it stand still all the same, kick resets it now and then: its start gives the edges.
module clock_pick (
    input      clk_10m,
    input      clk_sys,
    input      clk_adc,
    input      locked,              // the ADC's PLL
    input      beat,                // turns over every 32 clocks of clk_adc, 256 ns
    input      want,                // from the core
    output     clk,
    output reg good,                // clk_adc is there and right
    output reg taken,
    output reg kick                 // resets the ADC's PLL
);
    reg [2:0]  b;
    reg [1:0]  l, w;
    reg [9:0]  t, n;                // 1,024 clocks, 102.4 us: 400 turns of beat
    reg [3:0]  still;
    reg        right, dead, fell;
    wire       turn = b[2] ^ b[1];
    initial begin
        {b, l, w} = 7'd0;
        {t, n, still} = {20'd0, 4'd15};
        {right, good, taken, fell, kick, dead} = 6'b000001;
    end
    always @(posedge clk_10m) begin
        b <= {b[1:0], beat};
        l <= {l[0], locked};
        w <= {w[0], want};
        t <= t + 10'd1;
        still <= turn ? 4'd0 : still == 4'd15 ? still : still + 4'd1;
        dead  <= still >= 4'd8;
        if (t == 10'd0) begin
            right <= n >= 10'd396 && n <= 10'd404;
            n     <= {9'd0, turn};
        end else n <= n + {9'd0, turn};
        good  <= l[1] && right && !dead;
        fell  <= w[1] && (fell || (taken && !good));
        taken <= w[1] && good && !fell;
        kick  <= dead && fell && t[9];
    end
    EG_LOGIC_BUFGMUX #(.INIT_OUT("0"), .PRESELECT_I0("TRUE"), .PRESELECT_I1("FALSE")) pick (
        .o(clk), .i0(clk_sys), .i1(clk_adc), .s(taken));
endmodule
