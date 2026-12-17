// The record, 32K x 16 (all sixteen ERAM32K blocks), and its one read port: shared by the MCU's readout, which goes
// first, and the trace scan. Indexes are logical: 0 is the record's oldest word. Data comes 4 clocks after a request.
module record_mem (
    input             clk,
    input             we,
    input      [14:0] waddr,
    input      [15:0] wdata,
    input      [14:0] seg_base,
    input      [14:0] seg_mask,
    input      [14:0] rec_start,
    input             ro_req,
    input      [14:0] ro_idx,
    output reg        ro_valid,
    input             sc_req,
    input      [14:0] sc_idx,
    output            sc_ready,
    output reg        sc_valid,
    output reg [15:0] q
);
    (* ram_style = "bram_32k" *) reg [15:0] mem [0:32767];
    reg [14:0] sum, addr;
    reg [15:0] m;
    reg [2:0]  ro_v, sc_v;
    assign sc_ready = !ro_req;
    always @(posedge clk) begin
        if (we) mem[waddr] <= wdata;
    end
    always @(posedge clk) begin
        sum  <= rec_start + (ro_req ? ro_idx : sc_idx);
        addr <= seg_base | (sum & seg_mask);
        m    <= mem[addr];
        q    <= m;
        ro_v <= {ro_v[1:0], ro_req};
        sc_v <= {sc_v[1:0], sc_req && sc_ready};
        ro_valid <= ro_v[2];
        sc_valid <= sc_v[2];
    end
endmodule
