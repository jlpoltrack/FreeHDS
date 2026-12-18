// The record's one read port: readout goes first and is never held (its word after RD_POS is needed 4 clocks on), the
// traces take the clocks left. A word comes 3 clocks after its grant, flagged by that reader's valid. Addresses wrap
// inside the shown record's half when it has one.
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
    input               split,          // the record sits in half bank
    input               bank,
    output reg [AW-1:0] raddr
);
    reg [2:0] va, vb;
    assign a_gnt = a_req;
    assign b_gnt = b_req && !a_req;
    assign a_val = va[2];
    assign b_val = vb[2];
    initial {raddr, va, vb} = {{AW{1'b0}}, 6'd0};
    always @(posedge clk) begin
        raddr <= split ? {bank, a_req ? a_addr[AW-2:0] : b_addr[AW-2:0]} : a_req ? a_addr : b_addr;
        va <= {va[1:0], a_gnt};
        vb <= {vb[1:0], b_gnt};
    end
endmodule
