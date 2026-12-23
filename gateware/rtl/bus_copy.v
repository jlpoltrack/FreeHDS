// One copy of what bus_slave gives the blocks. TD makes one register of equal ones, keep or not (4.6.4, seen in the timing
// report): each copy's reset comes a clock after the one before, so no two are equal.
module bus_copy (
    input             clk,
    input             rst,          // this copy's own
    input             write,
    input             taken,        // the address and data of a write are in a3 and d3
    input      [7:0]  a3,
    input      [15:0] d3,
    input             ended,
    input             follow,       // After a read the address stays for rd_end. Straight after another read it is taken with the strobe.
    input      [7:0]  a2,
    output            wr,
    output     [7:0]  wr_addr,
    output     [15:0] wr_data,
    output            rd_end,
    output     [7:0]  rd_addr
);
    reg        k_wr /* synthesis keep = 1 */;
    reg [7:0]  k_wa /* synthesis keep = 1 */;
    reg [15:0] k_wd /* synthesis keep = 1 */;
    reg        k_end /* synthesis keep = 1 */;
    reg [7:0]  k_ra /* synthesis keep = 1 */;
    assign {wr, wr_addr, wr_data, rd_end, rd_addr} = {k_wr, k_wa, k_wd, k_end, k_ra};
    always @(posedge clk) begin
        k_wr  <= write && !rst;
        k_end <= ended && !rst;
        if (taken) {k_wa, k_wd} <= {a3, d3};
        if (follow || rst) k_ra <= a2;      // READY is read in a reset too
        if (rst) {k_wa, k_wd} <= 24'd0;
    end
endmodule
