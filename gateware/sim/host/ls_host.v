// fh_host.v's counterpart for the HDS2202S (docs/hds2202s.md): ls_core and the panel's timing in one 125 MHz clock, for the
// library gw_model_ls (gw_model.cpp with GW_LS). The converter's lines and its clock's state come from C++. Always quick.
module ls_host #(parameter [31:0] BUILD = 32'h0) (
    input         clk,
    input         rst,          // high for fh_top's 0.5 ms after the lock, driven by the harness
    // The PLL's lock, which the harness can drop: as in the tops read through two registers, and presetting E6 directly
    // verilator lint_off SYNCASYNCNET
    input         lock,
    // verilator lint_on SYNCASYNCNET
    input  [7:0]  bus_a,
    input  [15:0] bus_d,
    input         bus_ne,
    input         bus_noe,
    input         bus_nwe,
    output [15:0] bus_q,
    output        bus_oe,
    input  [127:0] ls_lines,    // {CH1's lane, CH2's}, offset binary, the oldest sample lowest
    input  [11:0] ls_state,     // {slips, steady, taken, good, locked}
    output        ls_run,
    output        ls_want,
    output [9:0]  ls_pins,      // {P7, R7, R5; T5, P6 selects, T4 data, P5 clock; E7 select, E8 data, D8 clock}
    output        restart,      // RESET_KEY: the harness resets as fh_top does
    output        reboot,
    output [7:0]  reboot_addr,
    output [1:0]  fe_att,
    output [5:0]  fe_gain,
    output [1:0]  fe_dc,
    output [1:0]  fe_bwl,
    output [1:0]  fe_pos,
    output [13:0] dac,
    output        gen_off,
    output        gen_range,
    output        gen_offset,
    output        lcd_reset,
    output        lcd_cs,
    output        lcd_scl,
    output        lcd_sda,
    output        backlight,
    output        buzzer,
    output        probe_comp,
    output [1:0]  meter,
    output        lcd_clk,
    output        lcd_hsync,
    output        lcd_vsync,
    output        lcd_de,
    output [15:0] lcd_rgb
);
    reg  [1:0] lock_s;
    initial lock_s = 2'b11;
    always @(posedge clk) lock_s <= {lock_s[0], lock};

    wire        live, start, valid, ready, hole, first, last;
    wire [15:0] rgb, below;
    wire [8:0]  px_x;
    wire [7:0]  px_y;
    ls_core #(.BUILD(BUILD)) core (
        .clk(clk), .rst(rst), .pll_lock(lock_s[1]), .bus_a(bus_a), .bus_d(bus_d), .bus_ne(bus_ne), .bus_noe(bus_noe),
        .bus_nwe(bus_nwe), .bus_q(bus_q), .bus_oe(bus_oe), .restart(restart), .reboot(reboot), .reboot_addr(reboot_addr),
        .lines(ls_lines), .state(ls_state), .adc_run(ls_run), .adc_want(ls_want), .pin_ctl(ls_pins[9:7]),
        .pin_adc(ls_pins[6:3]), .pin_chip(ls_pins[2:0]),
        .alive(lock), .live(live), .fe_att(fe_att), .fe_gain(fe_gain), .fe_dc(fe_dc), .fe_bwl(fe_bwl),
        .fe_pos(fe_pos), .dac(dac), .gen_off(gen_off), .gen_range(gen_range), .gen_offset(gen_offset),
        .lcd_reset(lcd_reset), .lcd_cs(lcd_cs), .lcd_scl(lcd_scl), .lcd_sda(lcd_sda), .backlight(backlight),
        .buzzer(buzzer), .probe_comp(probe_comp), .meter(meter),
        .px_start(start), .px_valid(valid), .px_ready(ready), .px_rgb(rgb), .px_hole(hole), .px_first(first),
        .px_last(last), .px_x(px_x), .px_y(px_y), .px_below(below));

    // Two counts deep in fh_core, as the benches set them (tb_front.v): no parameter of the design's own for a test
    // verilator lint_off DEFPARAM
    defparam core.mz.MS = `QUICK_MS;
    defparam core.front.REST_CLKS = 24'd100 * {7'd0, `QUICK_MS};
    // verilator lint_on DEFPARAM
    panel #(.CLKS(5'd6), .RISE(5'd2), .FALL(5'd5), .H_TOTAL(9'd326), .H_FIRST(9'd5), .V_TOTAL(9'd278),
            .V_FIRST(9'd36)) lcd (
        .clk(clk), .rst(rst), .live(live), .start(start), .valid(valid), .ready(ready), .rgb(hole ? below : rgb),
        .pin_clk(lcd_clk), .pin_hsync(lcd_hsync), .pin_vsync(lcd_vsync), .pin_de(lcd_de), .pin_rgb(lcd_rgb),
        .x(px_x), .y(px_y));
    wire unused = &{1'b0, first, last};
endmodule
