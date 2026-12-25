// The record: 32K x 16 in all sixteen ERAM32K blocks, each with its own output register: choosing among sixteen in the
// clock of the read itself missed 125 MHz, and with the way to its readers, all over the chip, so did the clock after it. So
// that choice takes two clocks of its own: rdata is a register, four clocks after raddr.
// Words lie across the blocks by their address's low 3 bits, so that one clock can write 1, 2, 4 or 8 of them (2^wlg,
// waddr a multiple of it): a single one from wdata, more from wwide, where the word for address n is at n modulo 8.
// The writes go through a register here on their way to the blocks, which stand on all sides of the chip. What a block gives for
// a word written in the same clock isn't known, so a read of a word given in its clock or the one before gets it from beside.
// EIGHT 0: always one word, wlg and wwide aren't looked at.
module ls_record_mem #(parameter AW = 15, parameter EIGHT = 0) (
    input               clk,
    input               we,
    input      [1:0]    wlg,
    input      [AW-1:0] waddr,
    input      [15:0]   wdata,
    input      [127:0]  wwide,
    input      [AW-1:0] raddr,
    input      [AW-2:3] raddr_h,        // the same, for blocks 8 to 15
    output reg [15:0]   rdata
);
    localparam BW = AW - 4;
    wire [15:0] q [0:15];
    wire [7:0]  col;                    // the columns written, and what with
    wire [15:0] cd [0:7];
    wire [1:0]  lg = EIGHT != 0 ? wlg : 2'd0;
    reg  [7:0]  col_p;                  // the same a clock on, at the blocks: each one's own write
    reg  [15:0] we_p;
    reg  [15:0] cd_p [0:7];
    reg  [AW-1:3] wa_p;
    // A read, a clock a line: 1 its place; 2 what its word is, if given in its clock (now) or in the one before (was); 3 of four
    // blocks each, one; 4 the word
    reg  [3:0]  bank1, bank2;
    reg  [1:0]  bank3;
    reg         now_at, now_col, was_at, was_col, now2, new2, new3;
    reg  [15:0] was_l, was_h, was_w, now_l, now_h, w3, part [0:3];
    integer     j;
    initial begin
        {rdata, bank1, bank2, bank3, now_at, now_col, was_at, was_col, now2, new2, new3} = 33'd0;
        {was_l, was_h, was_w, now_l, now_h, w3, col_p, we_p, wa_p} = {120'd0, {(AW - 3){1'b0}}};
        for (j = 0; j < 8; j = j + 1) cd_p[j] = 16'd0;
        for (j = 0; j < 4; j = j + 1) part[j] = 16'd0;
    end
    always @(posedge clk) begin
        for (j = 0; j < 8; j = j + 1) cd_p[j] <= cd[j];
        for (j = 0; j < 16; j = j + 1) we_p[j] <= col[j % 8] && waddr[AW-1] == (j > 7);
        {col_p, wa_p} <= {col, waddr[AW-1:3]};
        bank1   <= {raddr[AW-1], raddr[2:0]};
        now_at  <= waddr[AW-1:3] == raddr[AW-1:3];
        now_col <= col[raddr[2:0]];
        was_at  <= wa_p == raddr[AW-1:3];
        was_col <= col_p[raddr[2:0]];
        was_l   <= cd_p[{1'b0, raddr[1:0]}];
        was_h   <= cd_p[{1'b1, raddr[1:0]}];
        bank2   <= bank1;
        now2    <= now_at && now_col;
        new2    <= (now_at && now_col) || (was_at && was_col);
        was_w   <= bank1[2] ? was_h : was_l;
        now_l   <= cd_p[{1'b0, bank1[1:0]}];
        now_h   <= cd_p[{1'b1, bank1[1:0]}];
        bank3   <= bank2[3:2];
        new3    <= new2;
        w3      <= !now2 ? was_w : bank2[2] ? now_h : now_l;
        for (j = 0; j < 4; j = j + 1) part[j] <= q[{j[1:0], bank2[1:0]}];
        rdata   <= new3 ? w3 : part[bank3];
    end
    wire [11:0] wb = {{(12 - BW){1'b0}}, wa_p[AW-2:3]}, rb = {{(12 - BW){1'b0}}, raddr[AW-2:3]},    // benches: fewer
                rh = {{(12 - BW){1'b0}}, raddr_h};
    wire        unused = &{1'b0, wb[11], rb[11], rh[11], wlg, wwide};
    genvar i;
    generate
        for (i = 0; i < 8; i = i + 1) begin : column
            assign col[i] = we && (lg == 2'd3 || (i[2] == waddr[2] && (lg == 2'd2 || (i[1] == waddr[1] &&
                                                   (lg == 2'd1 || i[0] == waddr[0])))));
            assign cd[i] = lg == 2'd0 ? wdata : wwide[16 * i +: 16];
        end
        for (i = 0; i < 16; i = i + 1) begin : block
            record_block ram (.clk(clk), .we(we_p[i]), .waddr(wb[10:0]), .wdata(cd_p[i % 8]),
                              .raddr(i > 7 ? rh[10:0] : rb[10:0]), .rdata(q[i]));
        end
    endgenerate
endmodule
