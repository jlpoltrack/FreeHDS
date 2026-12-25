// In place of ../trace_sinc.v: this image has no sin(x)/x curve (no room for its filters). ls_core.v keeps TRACE_INTERP's
// bit 0 from trace_cols.v, so the curve is never asked for; the ports are those of the one it stands in for.
module trace_sinc (
    input                    clk,
    input                    rst,
    input                    stop,
    input                    start,
    input signed      [36:0] at,
    input             [23:0] step,
    input             [16:0] points,
    input signed      [20:0] from,
    output                   room,
    input                    we,
    input signed      [15:0] a,
    input signed      [15:0] b,
    output                   v,
    output                   ok,
    output signed     [15:0] qa,
    output signed     [15:0] qb
);
    assign {room, v, ok, qa, qb} = 35'd0;
    wire unused = &{1'b0, clk, rst, stop, start, at, step, points, from, we, a, b};
endmodule
