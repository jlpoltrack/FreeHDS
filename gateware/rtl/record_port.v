// The record's one read port, shared by readout (the MCU, a word every 17 clocks at most) and the trace drawer.
// Readout goes first, so its timing is fixed; a word comes 3 clocks after its grant, flagged by that reader's valid.
module record_port #(parameter AW = 15) (
    input               clk,
    input               a_req,          // readout
    input      [AW-1:0] a_addr,
    output              a_gnt,
    output              a_val,
    input               b_req,          // the drawer: waits while readout asks
    input      [AW-1:0] b_addr,
    output              b_gnt,
    output              b_val,
    output reg [AW-1:0] raddr
);
    reg [2:0] va, vb;
    assign a_gnt = a_req;
    assign b_gnt = b_req && !a_req;
    assign a_val = va[2];
    assign b_val = vb[2];
    initial {raddr, va, vb} = {{AW{1'b0}}, 6'd0};
    always @(posedge clk) begin
        raddr <= a_req ? a_addr : b_addr;
        va <= {va[1:0], a_gnt};
        vb <= {vb[1:0], b_gnt};
    end
endmodule
