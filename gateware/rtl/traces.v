// The FPGA's own layer: TRACE_* registers, the column pass at each frame's start and the pixels below the MCU's frame.
`include "fh_regs.vh"
module traces #(parameter AW = 15) (
    input               clk,
    input               rst,
    input               wr,
    input      [7:0]    wa,
    input      [15:0]   wd,
    input      [7:0]    ra,
    output reg [15:0]   rd,
    input               frame,          // the panel begins a frame
    input      [8:0]    x,
    input      [7:0]    y,
    input               on,             // LAYERS bit 1
    input      [15:0]   c_ch1,
    input      [15:0]   c_ch2,
    input      [15:0]   c_dot,
    input      [15:0]   c_edge,
    input      [AW-1:0] first,          // the record
    input               shown,          // there is one: a pass ends unshown when it goes
    input               one,
    input               hires,
    input               src,
    output              req,            // record_port's second side
    output     [AW-1:0] addr,
    input               gnt,
    input               val,
    input      [15:0]   rdata,
    output     [15:0]   below
);
    reg  [3:0]    ctrl;                 // CH1, CH2, graticule, hold the columns
    reg  [AW-1:0] start;
    reg  [15:0]   step;
    wire          we, busy, done;
    wire [8:0]    wa_c;
    wire [15:0]   wd_a, wd_b, lay;
    initial {ctrl, start, step, rd} = {4'd0, {AW{1'b0}}, 32'd0};
    trace_cols #(.AW(AW)) cols (.clk(clk), .rst(rst), .go(frame && !ctrl[3]), .keep(shown), .start(start), .step(step),
                                .first(first), .one(one), .hires(hires), .src(src), .req(req), .addr(addr), .gnt(gnt),
                                .val(val), .rdata(rdata), .we(we), .wa(wa_c), .wd_a(wd_a), .wd_b(wd_b), .busy(busy),
                                .done(done));
    trace_layer layer (.clk(clk), .rst(rst), .x(x), .y(y), .show(ctrl[1:0]), .grid(ctrl[2]), .c_ch1(c_ch1),
                       .c_ch2(c_ch2), .c_dot(c_dot), .c_edge(c_edge), .we(we), .wa(wa_c), .wd_a(wd_a), .wd_b(wd_b),
                       .swap(done), .below(lay));
    assign below = on ? lay : 16'h0000;
    always @(posedge clk) begin
        if (wr && wa == `R_TRACE_CTRL) ctrl <= wd[3:0];
        if (wr && wa == `R_TRACE_START) start <= wd[AW-1:0];
        if (wr && wa == `R_TRACE_STEP) step <= wd;
        rd <= ra == `R_TRACE_CTRL ? {10'd0, shown, busy, ctrl} : ra == `R_TRACE_START ? {{(16-AW){1'b0}}, start} :
              ra == `R_TRACE_STEP ? step : 16'd0;
        if (rst) {ctrl, start, step} <= {4'd0, {AW{1'b0}}, 16'd0};
    end
endmodule
