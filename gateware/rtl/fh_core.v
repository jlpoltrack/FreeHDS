// The design without vendor primitives and pads, in one 125 MHz clock.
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
    wire        wr, rd_end;
    wire [7:0]  wa, ra;
    wire [15:0] wd, rd_sys;

    bus_slave bus (
        .clk(clk), .rst(rst), .pin_a(bus_a), .pin_d(bus_d), .pin_ne(bus_ne), .pin_noe(bus_noe), .pin_nwe(bus_nwe),
        .pin_q(bus_q), .pin_oe(bus_oe), .wr(wr), .wr_addr(wa), .wr_data(wd), .rd_addr(ra), .rd_data(rd_sys),
        .rd_end(rd_end));

    sys_regs #(.VERSION(VERSION), .BUILD(BUILD)) sys (
        .clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_sys), .status({15'd0, pll_lock}),
        .reboot(reboot), .reboot_addr(reboot_addr));

    wire        f_we, f_re;
    wire [14:0] f_wa, f_ra;
    wire [15:0] f_wd, f_rd, p_rgb;
    wire [3:0]  p_val;
    frame_port port (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .we(f_we), .waddr(f_wa), .wdata(f_wd));
    frame_store store (.wclk(clk), .we(f_we), .waddr(f_wa), .wdata(f_wd), .rclk(clk), .re(f_re), .raddr(f_ra),
                       .rdata(f_rd));
    palette pal (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .value(p_val), .rgb(p_rgb));
    frame_reader reader (
        .clk(clk), .rst(rst), .start(px_start), .re(f_re), .raddr(f_ra), .rdata(f_rd), .value(p_val),
        .value_rgb(p_rgb), .valid(px_valid), .ready(px_ready), .rgb(px_rgb), .hole(px_hole), .first(px_first),
        .last(px_last));

    // No register moves on when read yet: the record's data port will (docs/gateware-design.md)
    wire unused = &{1'b0, rd_end};
endmodule
