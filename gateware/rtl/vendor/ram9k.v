// One ERAM9K block as 512 x 16, written on one side and read on the other: rdata follows raddr by one clock, with OUTREG
// two. FILL is what every word holds after configuration. Instantiated: TD 4.6.4 gives such a memory two blocks.
module ram9k #(parameter [15:0] FILL = 16'h0000, parameter OUTREG = 0) (
    input         clk,
    input         we,
    input  [8:0]  waddr,
    input  [15:0] wdata,
    input  [8:0]  raddr,
    output [15:0] rdata
);
    localparam [255:0] F = {16{FILL}};
    wire [1:0] p;
    wire       unused = &{1'b0, p};
    EG_PHY_BRAM #(.MODE("PDPW8K"), .DATA_WIDTH_A("18"), .DATA_WIDTH_B("18"), .REGMODE_A(OUTREG ? "OUTREG" : "NOREG"),
                  .REGMODE_B(OUTREG ? "OUTREG" : "NOREG"), .WRITEMODE_A("NORMAL"), .WRITEMODE_B("NORMAL"),
                  .RESETMODE("SYNC"), .CEAMUX("1"), .CEBMUX("1"), .OCEAMUX("1"), .OCEBMUX("1"), .RSTAMUX("0"),
                  .RSTBMUX("0"), .WEAMUX("1"), .WEBMUX("0"), .CSA0("1"), .CSA1("1"), .CSB0("1"), .CSB1("1"), .CSB2("1"),
                  .INIT_00(F), .INIT_01(F), .INIT_02(F), .INIT_03(F), .INIT_04(F), .INIT_05(F), .INIT_06(F),
                  .INIT_07(F), .INIT_08(F), .INIT_09(F), .INIT_0A(F), .INIT_0B(F), .INIT_0C(F), .INIT_0D(F),
                  .INIT_0E(F), .INIT_0F(F), .INIT_10(F), .INIT_11(F), .INIT_12(F), .INIT_13(F), .INIT_14(F),
                  .INIT_15(F), .INIT_16(F), .INIT_17(F), .INIT_18(F), .INIT_19(F), .INIT_1A(F), .INIT_1B(F),
                  .INIT_1C(F), .INIT_1D(F), .INIT_1E(F), .INIT_1F(F))
        ram (.dia({1'b0, wdata[7:0]}), .dib({1'b0, wdata[15:8]}), .csa({we, 2'b11}), .addra({waddr, 4'b0011}), .cea(1'b1),
             .ocea(1'b1), .clka(clk), .wea(1'b1), .rsta(1'b0), .csb(3'b111), .addrb({raddr, 4'b0000}), .ceb(1'b1),
             .oceb(1'b1), .clkb(clk), .web(1'b0), .rstb(1'b0), .doa({p[0], rdata[7:0]}), .dob({p[1], rdata[15:8]}));
endmodule
