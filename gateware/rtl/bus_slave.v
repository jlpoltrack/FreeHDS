// The MCU's asynchronous 16-bit bus (EXMC bank 0 region 0) into the 125 MHz domain.
// Writes: address and data travel through the same registers as the strobe, so the last sample taken with NWE low is
// used; the MCU holds data only 1 HCLK (8.3 ns) past NWE, too short to sample after a synchronised edge.
// Reads: rd_data must follow rd_addr within RD_LATENCY clocks; it is then frozen, so the MCU never sees it change.
module bus_slave #(parameter RD_LATENCY = 2) (
    input             clk,
    input             rst,
    input      [7:0]  pin_a,
    input      [15:0] pin_d,
    input             pin_ne,
    input             pin_noe,
    input             pin_nwe,
    output reg [15:0] pin_q,
    output            pin_oe,
    output reg        wr,
    output reg [7:0]  wr_addr,
    output reg [15:0] wr_data,
    output reg [7:0]  rd_addr,
    input      [15:0] rd_data,
    output reg        rd_end    // one pulse after each read, rd_addr still valid: data ports move on
);
    // Only ever driven while the MCU itself asserts chip select and read strobe
    assign pin_oe = !pin_ne && !pin_noe;

    reg [7:0]  a1, a2, a3;
    reg [15:0] d1, d2, d3;
    reg [3:0]  w, r;
    reg [2:0]  age;

    always @(posedge clk) begin
        a1 <= pin_a;
        a2 <= a1;
        a3 <= a2;
        d1 <= pin_d;
        d2 <= d1;
        d3 <= d2;
        w  <= {w[2:0], !pin_ne && !pin_nwe};
        r  <= {r[2:0], !pin_ne && !pin_noe};
        wr <= w[3] && w[2] && !w[1];
        rd_end <= r[3] && r[2] && !r[1];
        if (w[2] && !w[1]) begin
            wr_addr <= a3;
            wr_data <= d3;
        end
        if (r[1] && !r[2]) begin
            age <= 3'd0;
        end else if (r[1] && age != 3'd7) begin
            age <= age + 3'd1;
        end
        // r[2]: the address has been stable for a sample when the strobe was already low
        if (r[1] && r[2] && age == 3'd0) rd_addr <= a2;
        if (r[1] && age <= RD_LATENCY[2:0] + 3'd1) pin_q <= rd_data;
        if (rst) begin
            w <= 4'd0;
            r <= 4'd0;
            wr <= 1'b0;
            rd_end <= 1'b0;
            age <= 3'd7;
        end
    end
endmodule
