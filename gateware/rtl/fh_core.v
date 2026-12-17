// The design without vendor primitives and pads, in one 125 MHz clock.
`include "fh_regs.vh"
module fh_core #(
    parameter [15:0] VERSION = 16'h0001,
    parameter [31:0] BUILD = 32'h0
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
    output            reboot,
    output     [7:0]  reboot_addr,
    // pixel stream to the panel driver
    input             px_start,
    output            px_valid,
    input             px_ready,
    output     [15:0] px_rgb,
    output            px_hole,
    output            px_first,
    output            px_last
);
    wire        wr, rd_end, unlocked;
    wire [7:0]  wa, ra;
    wire [15:0] wd, rd_sys, rd_pal;
    reg  [15:0] rd;

    // Three clocks from address to answer: two for a block's RAM and its output register, one to merge the blocks
    bus_slave #(.RD_LATENCY(3)) bus (
        .clk(clk), .rst(rst), .pin_a(bus_a), .pin_d(bus_d), .pin_ne(bus_ne), .pin_noe(bus_noe), .pin_nwe(bus_nwe),
        .pin_q(bus_q), .pin_oe(bus_oe), .wr(wr), .wr_addr(wa), .wr_data(wd), .rd_addr(ra), .rd_data(rd),
        .rd_end(rd_end));

    sys_regs #(.VERSION(VERSION), .BUILD(BUILD)) sys (
        .clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_sys), .pll_lock(pll_lock), .unlocked(unlocked),
        .reboot(reboot), .reboot_addr(reboot_addr));

    wire        f_we, f_re, f_gate;
    wire [14:0] f_wa, f_ra;
    wire [15:0] f_wd, f_rd, f_back, p_rgb;
    wire [3:0]  p_val;
    frame_port port (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(rd_end), .we(f_we), .addr(f_wa),
                     .wdata(f_wd), .gate(f_gate));
    frame_store store (.aclk(clk), .a_we(f_we), .a_addr(f_wa), .a_wdata(f_wd), .a_rdata(f_back), .rclk(clk), .re(f_re),
                       .raddr(f_ra), .rdata(f_rd));
    palette pal (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_pal), .value(p_val), .rgb(p_rgb));
    frame_reader reader (
        .clk(clk), .rst(rst), .start(px_start), .re(f_re), .raddr(f_ra), .rdata(f_rd), .value(p_val),
        .value_rgb(p_rgb), .valid(px_valid), .ready(px_ready), .rgb(px_rgb), .hole(px_hole), .first(px_first),
        .last(px_last));

    always @(posedge clk)
        rd <= rd_sys | rd_pal | (ra == `R_LCD_DATA ? f_back : ra == `R_LCD_WRITE ? {f_gate, f_wa} : 16'd0);

    // What drives a relay, a DAC, the generator or any other part takes its writes from here, not from wr
    wire wr_hw = wr && unlocked;
    wire unused = &{1'b0, wr_hw};
endmodule
