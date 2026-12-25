// The record's one read port: readout first, never held (its word after RD_POS is needed 6 clocks on), the traces
// take the clocks left; a word comes 5 clocks after its grant. Each side's addresses wrap inside its record's region.
module ls_record_port #(parameter AW = 15) (
    input               clk,
    input               rst,
    input               a_req,          // readout
    input      [AW-1:0] a_addr,
    output              a_gnt,
    output              a_val,
    input               b_req,          // the drawer: waits while readout asks
    input      [AW-1:0] b_addr,
    output              b_gnt,
    output              b_val,
    input      [AW-1:0] a_mask,         // readout's region: the shown record's, or all
    input      [AW-1:0] a_base,
    input      [AW-1:0] b_mask,         // the drawer's: the record's it took at go
    input      [AW-1:0] b_base,
    input               c_req,          // the averages' walk: what both leave, anywhere in the memory
    input      [AW-1:0] c_addr,
    output              c_gnt,
    output              c_val,
    output reg [AW-1:0] raddr,
    output reg [AW-2:3] raddr_h         // again, for half the blocks: they stand all over the chip. A reset keeps TD from making both one
);
    reg [4:0] va, vb, vc;
    assign a_gnt = a_req;
    assign b_gnt = b_req && !a_req;
    assign a_val = va[4];
    assign b_val = vb[4];
    assign c_gnt = c_req && !a_req && !b_req;
    assign c_val = vc[4];
    wire [AW-1:0] next = a_req ? a_base | (a_addr & a_mask) : b_req ? b_base | (b_addr & b_mask) : c_addr;
    initial {raddr, raddr_h, va, vb, vc} = {{(2 * AW - 4){1'b0}}, 15'd0};
    always @(posedge clk) begin
        raddr <= next;
        raddr_h <= rst ? {(AW - 4){1'b0}} : next[AW-2:3];
        va <= {va[3:0], a_gnt};
        vb <= {vb[3:0], b_gnt};
        vc <= {vc[3:0], c_gnt};
    end
endmodule
