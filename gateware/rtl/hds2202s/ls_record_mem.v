// record_mem.v's counterpart for the HDS2202S: the same 32K x 16 in the same sixteen blocks and the same two clocks from
// raddr to rdata, but a clock can write 1, 2, 4 or 8 words (2^wlg, waddr a multiple of it): a single one from wdata, more from
// wwide, where the word for address n is at n modulo 8. So words lie across the blocks by their address's low 3 bits.
// What a block gives for a word written in the same clock isn't known, so such a read gets the new word from beside it.
module ls_record_mem #(parameter AW = 15) (
    input               clk,
    input               we,
    input      [1:0]    wlg,
    input      [AW-1:0] waddr,
    input      [15:0]   wdata,
    input      [127:0]  wwide,
    input      [AW-1:0] raddr,
    output     [15:0]   rdata
);
    localparam BW = AW - 4;
    wire [15:0] q [0:15];
    wire [7:0]  col;                    // the columns written
    wire [127:0] cd = wlg == 2'd0 ? {8{wdata}} : wwide;     // and what with
    reg  [3:0]  bank1, bank2;           // {the upper address bit, the column}
    reg         hit1, hit2;
    reg  [15:0] new1, new2;
    initial {bank1, bank2, hit1, hit2, new1, new2} = 42'd0;
    always @(posedge clk) begin
        bank1 <= {raddr[AW-1], raddr[2:0]};
        bank2 <= bank1;
        {hit1, hit2} <= {we && col[raddr[2:0]] && waddr[AW-1:3] == raddr[AW-1:3], hit1};
        {new1, new2} <= {cd[{raddr[2:0], 4'd0} +: 16], new1};
    end
    assign rdata = hit2 ? new2 : q[bank2];
    wire [11:0] wb = {{(12 - BW){1'b0}}, waddr[AW-2:3]}, rb = {{(12 - BW){1'b0}}, raddr[AW-2:3]};   // benches: fewer
    wire        unused = &{1'b0, wb[11], rb[11]};
    genvar i;
    generate
        for (i = 0; i < 8; i = i + 1) begin : column
            assign col[i] = wlg == 2'd3 || (i[2] == waddr[2] && (wlg == 2'd2 || (i[1] == waddr[1] &&
                                                                 (wlg == 2'd1 || i[0] == waddr[0]))));
        end
        for (i = 0; i < 16; i = i + 1) begin : block
            record_block ram (.clk(clk), .we(we && col[i % 8] && waddr[AW-1] == (i > 7)), .waddr(wb[10:0]),
                              .wdata(cd[16 * (i % 8) +: 16]), .raddr(rb[10:0]), .rdata(q[i]));
        end
    endgenerate
endmodule
