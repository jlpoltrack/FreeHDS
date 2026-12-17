// Everything but the vendor primitives and pads: one clock, 125 MHz.
`include "fh_regs.vh"
module fh_core #(
    parameter [15:0] VERSION = 16'h0001,
    parameter [31:0] BUILD = 32'h0,
    parameter SINE_HEX = "sine_quarter.hex",
    parameter ADC_OFFSET_BINARY = 0,
    parameter COIL_CLKS = 50_000_000,
    parameter SILENCE_LOG2 = 30         // the generator goes off after 2^30 clocks (8.6 s) without a bus access
) (
    input             clk,
    input             rst,
    input             pll_lock,
    input      [7:0]  bus_a,
    input      [15:0] bus_d,
    input             bus_ne,
    input             bus_noe,
    input             bus_nwe,
    output     [15:0] bus_q,
    output            bus_oe,
    input      [7:0]  adc_a,
    input      [7:0]  adc_b,
    output     [13:0] dac,
    output            gen_on,
    output            gen_sync,
    output     [15:0] fe_lines,
    output     [1:0]  fe_coil,
    output            lcd_clk,
    output            lcd_hs_n,
    output            lcd_vs_n,
    output            lcd_de,
    output     [15:0] lcd_rgb,
    output            panel_cs_n,
    output            panel_sck,
    output            panel_sda,
    output            backlight,
    output            buzzer,
    output            probe_comp,
    output            reboot,
    output     [7:0]  reboot_addr
);
    wire        bus_wr, wr, rd_end, unlocked;
    wire [7:0]  wa, ra;
    wire [15:0] wd;
    wire [15:0] rd_sys, rd_acq, rd_ro, rd_dsp, rd_cnt, rd_fe, rd_gen;
    reg  [15:0] rd_fe2, rd_all;
    always @(posedge clk) rd_all <= rd_sys | rd_acq | rd_ro | rd_dsp | rd_cnt | rd_fe | rd_gen | rd_fe2;

    bus_slave bus (.clk(clk), .rst(rst), .pin_a(bus_a), .pin_d(bus_d), .pin_ne(bus_ne), .pin_noe(bus_noe),
                   .pin_nwe(bus_nwe), .pin_q(bus_q), .pin_oe(bus_oe), .wr(bus_wr), .wr_addr(wa), .wr_data(wd),
                   .rd_addr(ra), .rd_data(rd_all), .rd_end(rd_end));

    sys_regs #(.VERSION(VERSION), .BUILD(BUILD)) sys (
        .clk(clk), .rst(rst), .bus_wr(bus_wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_sys), .status({15'd0, pll_lock}),
        .unlocked(unlocked), .wr(wr), .reboot(reboot), .reboot_addr(reboot_addr));

    reg [SILENCE_LOG2:0] silence;
    always @(posedge clk) begin
        if (rst || bus_wr || rd_end) silence <= 0;
        else if (!silence[SILENCE_LOG2]) silence <= silence + 1'b1;
    end

    // ADC
    reg signed [11:0] offs_a, offs_b;
    reg [15:0] gain_a, gain_b;
    wire signed [7:0] s_a, s_b;
    always @(posedge clk) begin
        if (wr) case (wa)
            `R_ADC_OFFS_A: offs_a <= wd[11:0];
            `R_ADC_OFFS_B: offs_b <= wd[11:0];
            `R_ADC_GAIN_A: gain_a <= wd;
            `R_ADC_GAIN_B: gain_b <= wd;
            default: ;
        endcase
        rd_fe2 <= ra == `R_ADC_LIVE ? {s_b, s_a} : 16'd0;
        if (rst) begin
            offs_a <= 12'sd0;
            offs_b <= 12'sd0;
            gain_a <= 16'h4000;
            gain_b <= 16'h4000;
        end
    end
    adc_lane #(.OFFSET_BINARY(ADC_OFFSET_BINARY)) lane_a (.clk(clk), .raw(adc_a), .offs(offs_a), .gain(gain_a), .q(s_a));
    adc_lane #(.OFFSET_BINARY(ADC_OFFSET_BINARY)) lane_b (.clk(clk), .raw(adc_b), .offs(offs_b), .gain(gain_b), .q(s_b));

    // Acquisition
    wire [1:0]  mode;
    wire        one, one_ch, ilv, roll, dec_restart, dec_run, we, half, armed, fire, fire_lane, accept, frac_busy;
    wire [31:0] div;
    wire [2:0]  seg_log2;
    wire [15:0] word, mem_data, q, rec_len, rec_trig;
    wire [1:0]  pend;
    wire [7:0]  frac, rec_frac;
    wire        mem_we, rec_trig_ok, rec_half, scan_req, scan_busy, scan_done, swap_wait, vblank;
    wire [14:0] mem_addr, seg_base, seg_mask, rec_start, ro_idx, sc_idx;
    wire        ro_req, ro_valid, sc_req, sc_ready;

    trigger trg (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .s_a(s_a), .s_b(s_b), .ilv(ilv), .armed(armed),
                 .fire(fire), .fire_lane(fire_lane), .accept(accept), .frac(frac), .frac_busy(frac_busy));

    // The samples wait for the trigger's decision: 4 clocks here and one in the decimator
    reg [15:0] dly [0:3];
    always @(posedge clk) begin
        dly[0] <= {s_b, s_a};
        dly[1] <= dly[0];
        dly[2] <= dly[1];
        dly[3] <= dly[2];
    end
    decimator dec (.clk(clk), .restart(dec_restart), .run(dec_run), .mode(mode), .one(one), .one_ch(one_ch), .ilv(ilv),
                   .div(div), .s_a(dly[3][7:0]), .s_b(dly[3][15:8]), .fire_lane(fire_lane), .we(we), .word(word),
                   .pend(pend), .half(half));

    acq_ctrl acq (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_acq), .mode(mode), .one(one),
                  .one_ch(one_ch), .ilv(ilv), .roll(roll), .div(div), .seg_log2(seg_log2), .dec_restart(dec_restart),
                  .dec_run(dec_run), .we(we), .word(word), .pend(pend), .half(half), .armed(armed), .fire(fire),
                  .accept(accept), .frac(frac), .frac_busy(frac_busy), .mem_we(mem_we), .mem_addr(mem_addr),
                  .mem_data(mem_data), .seg_base(seg_base), .seg_mask(seg_mask), .rec_start(rec_start),
                  .rec_len(rec_len), .rec_trig(rec_trig), .rec_trig_ok(rec_trig_ok), .rec_half(rec_half),
                  .rec_frac(rec_frac), .scan_req(scan_req), .scan_busy(scan_busy || swap_wait));

    record_mem rec (.clk(clk), .we(mem_we), .waddr(mem_addr), .wdata(mem_data), .seg_base(seg_base),
                    .seg_mask(seg_mask), .rec_start(rec_start), .ro_req(ro_req), .ro_idx(ro_idx),
                    .ro_valid(ro_valid), .sc_req(sc_req), .sc_idx(sc_idx), .sc_ready(sc_ready), .q(q));

    readout ro (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(rd_end), .rd(rd_ro), .req(ro_req),
                .idx(ro_idx), .valid(ro_valid), .q(q));

    // Display
    wire        col_we, col_ch;
    wire [8:0]  col;
    wire [15:0] col_data;
    reg         redraw;                 // asked by the MCU, or every frame in roll mode; waits while a set is pending
    wire        scan_go = scan_req || (redraw && !scan_busy && !swap_wait);
    always @(posedge clk) begin
        if ((wr && wa == `R_DSP_REDRAW) || (roll && vblank)) redraw <= 1'b1;
        else if (scan_go) redraw <= 1'b0;
        if (rst) redraw <= 1'b0;
    end
    trace_scan scan (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_dsp), .go(scan_go),
                     .busy(scan_busy), .done(scan_done), .mode(mode), .one(one), .one_ch(one_ch), .rec_len(rec_len),
                     .rec_trig(rec_trig), .rec_frac_ok(rec_trig_ok && mode == 2'd0 && div == 32'd1),
                     .rec_half(rec_half), .rec_frac(rec_frac), .req(sc_req), .idx(sc_idx), .ready(sc_ready), .q(q),
                     .col_we(col_we), .col_ch(col_ch), .col(col), .col_data(col_data));

    lcd panel (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .col_we(col_we), .col_ch(col_ch), .col(col),
               .col_data(col_data), .scan_done(scan_done), .swap_wait(swap_wait), .vblank(vblank), .lcd_clk(lcd_clk),
               .lcd_hs_n(lcd_hs_n), .lcd_vs_n(lcd_vs_n), .lcd_de(lcd_de), .lcd_rgb(lcd_rgb));

    lcd_misc misc (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .backlight(backlight), .buzzer(buzzer),
                   .comp(probe_comp), .panel_cs_n(panel_cs_n), .panel_sck(panel_sck), .panel_sda(panel_sda));

    counters cnt (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_cnt), .s1(s_a), .s2(s_b));

    front_end #(.COIL_CLKS(COIL_CLKS)) fe (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_fe),
                                           .lines(fe_lines), .coil(fe_coil));

    generator #(.SINE_HEX(SINE_HEX)) gen (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_gen),
                                          .kill(silence[SILENCE_LOG2]), .dac(dac), .on(gen_on), .sync(gen_sync));
endmodule
