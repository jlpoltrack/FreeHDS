// The 4-bpp frame, 19,200 x 16 bits: 38 ERAM9K blocks, inferred. Two clocks, so a panel with its own pixel clock can
// read it. rdata follows raddr by two clocks while re is high, and the MCU's a_rdata follows a_addr by two always.
module frame_store #(parameter WORDS = 19200) (
    input             aclk,
    input             a_we,
    input      [14:0] a_addr,
    input      [15:0] a_wdata,
    output reg [15:0] a_rdata,
    input             rclk,
    input             re,
    input      [14:0] raddr,
    output reg [15:0] rdata
);
`ifdef YOSYS
    (* ram_style = "block" *)           // TD's own names for its blocks are unknown to Yosys
`else
    (* ram_style = "bram_9k" *)
`endif
    reg [15:0] mem [0:WORDS-1];
    reg [15:0] q, a_q;
    always @(posedge aclk) begin
        if (a_we) mem[a_addr] <= a_wdata;
        a_q     <= mem[a_addr];
        a_rdata <= a_q;
    end
    always @(posedge rclk) if (re) begin
        q     <= mem[raddr];
        rdata <= q;
    end
endmodule
