// The 4-bpp frame, 19,200 x 16 bits: 38 ERAM9K blocks, one 512-word memory each with one write and one read port (as
// one memory, or with two read ports, TD left 22 ERAM9K unusable). The panel's reads go first.
// rdata takes the panel's word 3 clocks after re and holds it; a_rdata follows a_addr by 3 in the other clocks.
module frame_store #(parameter WORDS = 19200) (
    input             clk,
    input             a_we,
    input      [14:0] a_addr,
    input      [15:0] a_wdata,
    output reg [15:0] a_rdata,
    input             re,
    input      [14:0] raddr,
    output reg [15:0] rdata
);
    localparam BANKS = (WORDS + 511) / 512;
    wire [14:0] addr = re ? raddr : a_addr;
    wire [15:0] q [0:BANKS-1];
    reg  [5:0]  bank1, bank2;
    reg         p1, p2;                 // the read made 1, 2 clocks ago was the panel's
    initial {bank1, bank2, p1, p2, a_rdata, rdata} = {14'd0, 32'd0};
    always @(posedge clk) begin
        {bank1, bank2} <= {addr[14:9], bank1};
        {p1, p2} <= {re, p1};
        if (p2) rdata <= q[bank2];      // the choice among 38 after the blocks' own output registers
        else a_rdata <= q[bank2];
    end
    genvar i;
    generate
        for (i = 0; i < BANKS; i = i + 1) begin : bank
`ifdef YOSYS
            (* ram_style = "block" *)   // TD's own names for its blocks are unknown to Yosys
`else
            (* ram_style = "bram" *)
`endif
            reg [15:0] mem [0:511];
            reg [15:0] r, o;
            always @(posedge clk) begin
                if (a_we && a_addr[14:9] == i) mem[a_addr[8:0]] <= a_wdata;
                r <= mem[addr[8:0]];
                o <= r;
            end
            assign q[i] = o;
        end
    endgenerate
endmodule
