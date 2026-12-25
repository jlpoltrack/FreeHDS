// The MCU's asynchronous 16-bit bus (EXMC bank 0 region 0) into the 125 MHz domain.
// Writes: address and data travel through the same registers as the strobe, so the last sample taken with NWE low is
// used; the MCU holds data only 1 HCLK (8.3 ns) past NWE, too short to sample after a synchronised edge.
// Reads: the address is followed all the time, so the answer is under way before NOE falls. rd_data must follow
// rd_addr by RD_LATENCY clocks. The answer is frozen RD_LATENCY + 1 clocks after the strobe is seen (LONG's one clock
// later): the MCU never samples a changing one.
// What goes to the blocks is there COPIES times over, for blocks that stand together: one register for all of them has them all
// over the chip as its load (TD 4.6.4 gave such nets 5 ns).
module ls_bus_slave #(parameter RD_LATENCY = 1, parameter [7:0] LONG = 8'hFF, parameter COPIES = 1, parameter [7:0] SET = 8'hFF) (
    input             clk,
    input             rst,
    input      [7:0]  pin_a,
    input      [15:0] pin_d,
    input             pin_ne,
    input             pin_noe,
    input             pin_nwe,
    (* iob = "true" *)
    output reg [15:0] pin_q,
    output            pin_oe,
    output     [COPIES-1:0]    wr,
    output     [8*COPIES-1:0]  wr_addr,
    output     [16*COPIES-1:0] wr_data,
    output reg        wr_set,   // wr for register SET alone, its address already looked at: for one with no time to
    output     [8*COPIES-1:0]  rd_addr,
    input      [15:0] rd_data,
    output     [COPIES-1:0]    rd_end,  // one pulse after each read, rd_addr still valid: data ports move on
    output            rd_busy   // a read's strobe is in sight: rd_addr is the read's own until rd_end
);
    // Only ever driven while the MCU itself asserts chip select and read strobe
    assign pin_oe = !pin_ne && !pin_noe;

    generate
        if (RD_LATENCY < 1 || RD_LATENCY > 12) begin : refuse
            RD_LATENCY_must_be_1_to_12 stop();      // age saturates at 15: the answer would never freeze
        end
    endgenerate

    // First samples in the pads themselves, so all lines arrive alike
    (* iob = "true" *) reg [7:0]  a1;
    (* iob = "true" *) reg [15:0] d1;
    (* iob = "true" *) reg        ne1, noe1, nwe1;
    reg [7:0]  a2, a3;
    reg [15:0] d2, d3;
    reg [3:1]  w, r;
    reg [3:0]  age;
    assign rd_busy = r[3];
    wire       write = w[3] && w[2] && !w[1], ended = r[3] && r[2] && !r[1], follow = r[3:1] == 3'd0 || (r[2:1] == 2'b11 && age == 4'd0);

    always @(posedge clk) begin
        a1 <= pin_a;
        a2 <= a1;
        a3 <= a2;
        d1 <= pin_d;
        d2 <= d1;
        d3 <= d2;
        ne1  <= pin_ne;
        noe1 <= pin_noe;
        nwe1 <= pin_nwe;
        w  <= {w[2:1], !ne1 && !nwe1};
        r  <= {r[2:1], !ne1 && !noe1};
        if (r[1] && !r[2]) begin
            age <= 4'd0;
        end else if (r[1] && age != 4'd15) begin
            age <= age + 4'd1;
        end
        // LONG, a data port whose word stands still in a read, one clock more: its first after RD_POS makes it in time
        if (!r[1] || !r[2] || age <= RD_LATENCY[3:0] + (rd_addr[7:0] == LONG ? 4'd2 : 4'd1)) pin_q <= rd_data;
        if (rst) begin
            w <= 3'd0;
            r <= 3'd0;
            age <= 4'd15;
        end
    end
    initial wr_set = 1'b0;
    always @(posedge clk) wr_set <= write && a3 == SET && !rst;
    reg [COPIES-1:0] rsts;                      // one for each copy, a clock apart: they keep the copies apart in TD
    initial rsts = {COPIES{1'b1}};
    genvar i;
    generate
        for (i = 0; i < COPIES; i = i + 1) begin : copy
            always @(posedge clk) rsts[i] <= i == 0 ? rst : rsts[i == 0 ? 0 : i - 1];
            bus_copy one (.clk(clk), .rst(rsts[i]), .write(write), .taken(w[2] && !w[1]), .a3(a3), .d3(d3), .ended(ended),
                          .follow(follow), .a2(a2), .wr(wr[i]), .wr_addr(wr_addr[8*i +: 8]),
                          .wr_data(wr_data[16*i +: 16]), .rd_end(rd_end[i]), .rd_addr(rd_addr[8*i +: 8]));
        end
    endgenerate
endmodule
