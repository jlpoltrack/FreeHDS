// One ERAM32K block as 2K x 16, inferred, with its output register: rdata follows raddr by two clocks.
module record_block #(parameter AW = 11) (
    input               clk,
    input               we,
    input      [AW-1:0] waddr,
    input      [15:0]   wdata,
    input      [AW-1:0] raddr,
    output reg [15:0]   rdata
);
`ifdef YOSYS
    (* ram_style = "block" *)           // TD's own names for its blocks are unknown to Yosys
`else
    (* ram_style = "bram_32k" *)
`endif
    reg [15:0] mem [0:(1 << AW)-1];
    reg [15:0] q;
    always @(posedge clk) begin
        if (we) mem[waddr] <= wdata;
        q     <= mem[raddr];
        rdata <= q;
    end
endmodule
