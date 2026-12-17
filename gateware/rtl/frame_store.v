// The 4-bpp frame, 19,200 x 16 bits: 38 ERAM9K blocks, inferred. Two clocks, so a panel with its own pixel clock can
// read it. rdata follows raddr by two clocks while re is high.
module frame_store #(parameter WORDS = 19200) (
    input             wclk,
    input             we,
    input      [14:0] waddr,
    input      [15:0] wdata,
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
    reg [15:0] q;
    always @(posedge wclk) if (we) mem[waddr] <= wdata;
    always @(posedge rclk) if (re) begin
        q     <= mem[raddr];
        rdata <= q;
    end
endmodule
