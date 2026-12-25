// The 4-bpp frame: 38 ERAM9K, one 512-word memory each with one read port (docs/gateware-design.md), the panel's first.
// rdata takes the panel's word 5 clocks after re and holds it; a_rdata the word at a_at, read in the other clocks. Of the five the
// first carries the address to the blocks and the fourth chooses among eight: the nets across all 38 are long. So each eight
// has its own choice, and blocks 16 to 31 their own registers, for the read's place and, a clock after the others', for the writes.
module ls_frame_store #(parameter WORDS = 19200) (
    input             clk,
    input             a_we,
    input      [14:0] a_addr,
    input      [15:0] a_wdata,
    input      [14:0] a_raddr,
    output reg [15:0] a_rdata,
    output reg [14:0] a_at,
    input             re,
    input      [14:0] raddr,
    output reg [15:0] rdata
);
    localparam BANKS = (WORDS + 511) / 512;
    wire [15:0] q [0:63];               // 0 past the last
    reg  [14:0] addr;
    reg  [8:0]  addr2;                  // its place in a block again, for blocks 16 to 31, and 0 for a word that isn't theirs: else
                                        // TD would make one register of the two
    wire [14:0] next = re ? raddr : a_raddr;
    reg  [5:0]  bank2;
    reg  [2:0]  bank3, bank4;           // the group of eight
    reg  [4:1]  p;                      // the read asked for 1 to 4 clocks ago was the panel's
    reg  [14:0] at1, at2, at3, at4;
    reg  [15:0] some [0:7];             // the choice of eight in each group of eight
    reg         w_we, w2_we;            // a write, a clock late as the reads' addresses are, and one more for blocks 16 to 31
    reg  [14:0] w_addr, w2_addr;
    reg  [15:0] w_data, w2_data;
    initial {addr, bank2, bank3, bank4, p, a_rdata, rdata, at1, at2, at3, at4, a_at, w_we, w_addr, w_data} = 170'd0;
    initial addr2 = 9'd0;
    initial {w2_we, w2_addr, w2_data} = 32'd0;
    always @(posedge clk) begin
        addr <= next;
        addr2 <= next[13] ? next[8:0] : 9'd0;
        {bank2, bank3, bank4} <= {addr[14:9], bank2[5:3], bank3};
        p <= {p[3:1], re};
        {at1, at2, at3, at4} <= {a_raddr, at1, at2, at3};
        if (p[4]) rdata <= some[bank4];
        else {a_rdata, a_at} <= {some[bank4], at4};
        {w_we, w_addr, w_data} <= {a_we, a_addr, a_wdata};
        {w2_we, w2_addr, w2_data} <= {w_we, w_addr, w_data};
    end
    genvar i;
    generate
        for (i = 0; i < 8; i = i + 1) begin : group
            if (8 * i < BANKS) begin : there
                reg [2:0] pick;             // the block, 0 in the groups not asked for: no two of these are the same register
                initial pick = 3'd0;
                always @(posedge clk) begin
                    pick    <= bank2[5:3] == i ? bank2[2:0] : 3'd0;
                    some[i] <= q[8 * i + {29'd0, pick}];
                end
            end else begin : none
                always @(posedge clk) some[i] <= 16'd0;
            end
        end
        for (i = 0; i < 64; i = i + 1) begin : bank
            if (i < BANKS) begin : there
                if (i / 16 != 1) begin : low
                    ram9k #(.OUTREG(1)) mem (.clk(clk), .we(w_we && w_addr[14:9] == i), .waddr(w_addr[8:0]), .wdata(w_data),
                                             .raddr(addr[8:0]), .rdata(q[i]));
                end else begin : high
                    ram9k #(.OUTREG(1)) mem (.clk(clk), .we(w2_we && w2_addr[14:9] == i), .waddr(w2_addr[8:0]), .wdata(w2_data),
                                             .raddr(addr2), .rdata(q[i]));
                end
            end else begin : none
                assign q[i] = 16'd0;
            end
        end
    endgenerate
endmodule
