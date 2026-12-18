// The record's one read port: readout first, never held (its word after RD_POS is needed 4 clocks on), the traces
// take the clocks left; a word comes 3 clocks after its grant. Each side's addresses wrap inside its record's half.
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
    input               split,          // readout's record (the shown one) sits in half bank
    input               bank,
    input               b_split,        // the drawer's (the one it took at go)
    input               b_bank,
    output reg [AW-1:0] raddr
);
    reg [2:0] va, vb;
    assign a_gnt = a_req;
    assign b_gnt = b_req && !a_req;
    assign a_val = va[2];
    assign b_val = vb[2];
    initial {raddr, va, vb} = {{AW{1'b0}}, 6'd0};
    always @(posedge clk) begin
        raddr <= a_req ? (split ? {bank, a_addr[AW-2:0]} : a_addr) : b_split ? {b_bank, b_addr[AW-2:0]} : b_addr;
        va <= {va[1:0], a_gnt};
        vb <= {vb[1:0], b_gnt};
    end
endmodule
