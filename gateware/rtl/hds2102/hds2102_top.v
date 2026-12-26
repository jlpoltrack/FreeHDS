// The HDS2102's image (docs/hds2102.md, the board named _LS): the HDS2202S's ls_core, fed by ls_double, on that board's balls
// (constraints/hds2102.adc). For simulation, fit and timing only: no bitstream may be built from it (AGENTS.md).
// Beside hds2202s_top it gives the ADC its clock, 500 MHz, from LS_CLOCK's bit 0 on, which needs the ADC's group open.
`include "build_id.vh"
module hds2102_top (
    input         clk_10m,
    input  [7:0]  bus_a,
    inout  [15:0] bus_d,
    input         bus_ne,
    input         bus_noe,
    input         bus_nwe,
    input         adc_ck,
    input  [7:0]  adc_la,       // CH2
    input  [7:0]  adc_lb,       // CH1
    input         pair_h4,      // read by stock's image, not by us: it has a port so that its balls get no pull-up
    output [1:0]  adc_clk,      // J6, K5: 500 MHz; which of them the ADC samples by isn't known
    output        adc_sclk,     // P5
    output        adc_sdat,     // T4
    output [1:0]  adc_sel_n,    // P6 CH1's half, T5 CH2's
    output        chip_sclk,    // D8, the HDS2202S's clock chip's port: in stock's image here too
    output        chip_sdat,    // E8
    output        chip_sel_n,   // E7
    output [2:0]  adc_ctl,      // R5, R7, P7
    output [1:0]  fe_att,
    output [5:0]  fe_gain,
    output [1:0]  fe_dc,
    output [1:0]  fe_bwl,
    output [1:0]  fe_pos,
    output [13:0] dac_d,
    output        dac_clk,
    output        gen_off,
    output        gen_range,
    output        gen_offset,
    output        lcd_clk,
    output        lcd_hsync,
    output        lcd_vsync,
    output        lcd_de,
    output [15:0] lcd_rgb,
    output        lcd_reset,
    output        lcd_cs,
    output        lcd_scl,
    output        lcd_sda,
    output        backlight,
    output        buzzer,
    output        probe_comp,
    output [1:0]  meter
);
    wire         clk, clk_sys, clk_500, clk_adc, lock, locked, beat, good, taken, kick, runs, run, want, steady;
    wire [7:0]   slips;
    wire [63:0]  four;
    wire [127:0] lines;
    reg          again_adc;
    pll_ls100 pll (.clk_10m(clk_10m), .clk_125m(clk_sys), .clk_500m(clk_500), .lock(lock));
    adc_front4 front (.ck(adc_ck), .la(adc_la), .lb(adc_lb), .run(run && !kick && !again_adc), .clk_adc(clk_adc),
                      .locked(locked), .beat(beat), .clk(clk), .lines(four), .steady(steady), .slips(slips));
    ls_double double_ (.clk(clk), .in(four), .lines(lines));
    clock_pick pick (.clk_10m(clk_10m), .clk_sys(clk_sys), .clk_adc(clk_adc), .locked(locked), .beat(beat), .want(want),
                     .clk(clk), .good(good), .taken(taken), .kick(kick), .runs(runs));
    wire         alive = lock && runs;      // without a clock what drives the outside goes safe (gen.v, front_end.v)

    // The ADC's clock comes back on K3 only after the firmware has set the ADC up, long after its PLL began to look for it. While
    // it isn't locked it starts anew every 26 ms, for 51 us: it may take 15 ms to lock (DS300, table 3-18)
    reg [17:0] waits;
    reg [1:0]  lock_adc;
    initial {again_adc, waits, lock_adc} = 21'd0;
    always @(posedge clk_10m) begin
        lock_adc  <= {lock_adc[0], locked};
        waits     <= lock_adc[1] ? 18'd0 : waits + 18'd1;
        again_adc <= &waits[17:9];
    end

    // Reset as fh_top's: until the system PLL has been locked for 0.5 ms, and again whenever it loses lock. rst and again are
    // registers with nothing before them: their nets go all over the chip (timing)
    reg [1:0]  lock_s;
    reg [16:0] up;
    reg        rst, again;
    initial begin
        lock_s = 2'b00;
        up = 17'd0;
        {rst, again} = 2'b10;
    end
    wire       restart;
    always @(posedge clk or negedge lock)
        if (!lock) lock_s <= 2'b00;
        else lock_s <= {lock_s[0], 1'b1};
    always @(posedge clk) begin
        again <= restart;
        rst   <= !up[16];
        if (!lock_s[1] || again) up <= 17'd0;
        else if (!up[16]) up <= up + 17'd1;
    end

    wire [15:0] q;
    wire        oe;
    assign bus_d = oe ? q : 16'hzzzz;
    clock_out dac_c (.clk(clk), .alive(alive), .on(1'b1), .late(1'b1), .pin(dac_clk));
    clock_out adc_c0 (.clk(clk_500), .alive(lock), .on(run), .late(1'b0), .pin(adc_clk[0]));
    clock_out adc_c1 (.clk(clk_500), .alive(lock), .on(run), .late(1'b0), .pin(adc_clk[1]));

    wire        live, reboot, start, valid, ready, hole, first, last;
    wire [7:0]  reboot_addr;
    wire [15:0] rgb, below;
    wire [8:0]  px_x;
    wire [7:0]  px_y;
    ls_core #(.BUILD(`FH_BUILD_ID)) core (
        .clk(clk), .rst(rst), .pll_lock(lock_s[1]), .bus_a(bus_a), .bus_d(bus_d), .bus_ne(bus_ne),
        .bus_noe(bus_noe), .bus_nwe(bus_nwe), .bus_q(q), .bus_oe(oe), .restart(restart),
        .reboot(reboot), .reboot_addr(reboot_addr),
        .lines(lines), .state({slips, steady, taken, good, locked}), .adc_run(run), .adc_want(want),
        .pin_ctl(adc_ctl), .pin_adc({adc_sel_n, adc_sdat, adc_sclk}), .pin_chip({chip_sel_n, chip_sdat, chip_sclk}),
        .alive(alive), .live(live), .fe_att(fe_att), .fe_gain(fe_gain), .fe_dc(fe_dc), .fe_bwl(fe_bwl),
        .fe_pos(fe_pos),
        .dac(dac_d), .gen_off(gen_off), .gen_range(gen_range), .gen_offset(gen_offset),
        .lcd_reset(lcd_reset), .lcd_cs(lcd_cs), .lcd_scl(lcd_scl), .lcd_sda(lcd_sda), .backlight(backlight),
        .buzzer(buzzer), .probe_comp(probe_comp), .meter(meter),
        .px_start(start), .px_valid(valid), .px_ready(ready), .px_rgb(rgb), .px_hole(hole), .px_first(first),
        .px_last(last), .px_x(px_x), .px_y(px_y), .px_below(below));

    fpga_reboot reload (.clk(clk), .rst(rst), .request(reboot), .flash_addr(reboot_addr));

    panel lcd (.clk(clk), .rst(rst), .live(live), .start(start), .valid(valid), .ready(ready), .rgb(hole ? below : rgb),
               .pin_clk(lcd_clk), .pin_hsync(lcd_hsync), .pin_vsync(lcd_vsync), .pin_de(lcd_de), .pin_rgb(lcd_rgb),
               .x(px_x), .y(px_y));
    wire unused = &{1'b0, first, last, pair_h4};
endmodule
