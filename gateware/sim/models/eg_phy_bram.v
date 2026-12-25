// EG_PHY_BRAM for the benches: port A writes, port B reads (what ram9k.v and gen.v use): 512 x 18 (PDPW8K), 1K x 9 and
// 8K x 1 (DP8K). A read of a word being written gives x under Icarus. Checked against Anlogic's own model.
// The name and the parameters are the vendor's; parts of INIT and of the addresses are for widths the design has not
/* verilator lint_off DECLFILENAME */
/* verilator lint_off UNUSEDPARAM */
/* verilator lint_off UNUSEDSIGNAL */
module EG_PHY_BRAM #(
    parameter MODE = "DP8K", DATA_WIDTH_A = "9", DATA_WIDTH_B = "9", REGMODE_A = "NOREG", REGMODE_B = "NOREG",
    parameter WRITEMODE_A = "NORMAL", WRITEMODE_B = "NORMAL", RESETMODE = "SYNC", CEAMUX = "SIG", CEBMUX = "SIG",
    parameter OCEAMUX = "SIG", OCEBMUX = "SIG", RSTAMUX = "SIG", RSTBMUX = "SIG", WEAMUX = "SIG", WEBMUX = "SIG",
    parameter CSA0 = "SIG", CSA1 = "SIG", CSA2 = "SIG", CSB0 = "SIG", CSB1 = "SIG", CSB2 = "SIG",
    parameter [255:0] INIT_00 = 0, INIT_01 = 0, INIT_02 = 0, INIT_03 = 0, INIT_04 = 0, INIT_05 = 0, INIT_06 = 0,
    parameter [255:0] INIT_07 = 0, INIT_08 = 0, INIT_09 = 0, INIT_0A = 0, INIT_0B = 0, INIT_0C = 0, INIT_0D = 0,
    parameter [255:0] INIT_0E = 0, INIT_0F = 0, INIT_10 = 0, INIT_11 = 0, INIT_12 = 0, INIT_13 = 0, INIT_14 = 0,
    parameter [255:0] INIT_15 = 0, INIT_16 = 0, INIT_17 = 0, INIT_18 = 0, INIT_19 = 0, INIT_1A = 0, INIT_1B = 0,
    parameter [255:0] INIT_1C = 0, INIT_1D = 0, INIT_1E = 0, INIT_1F = 0
) (
    input [8:0] dia, dib, input [2:0] csa, csb, input [12:0] addra, addrb,
    input cea, ocea, clka, wea, rsta, ceb, oceb, clkb, web, rstb, output [8:0] doa, dob
);
    localparam W = DATA_WIDTH_B == "18" ? 18 : DATA_WIDTH_B == "9" ? 9 : 1;
    localparam D = 9216 / (W == 1 ? 9 : W) * (W == 1 ? 8 : 1), L = W == 18 ? 9 : W == 9 ? 10 : 13;
    wire on = csa[2] && (WEAMUX == "1" || wea);
    wire [L-1:0] aw = addra[12 -: L], ar = addrb[12 -: L];
    reg [W-1:0] mem [0:(1 << L) - 1];
    reg [W-1:0] r, o;
    integer i;
    wire [8191:0] init = {INIT_1F, INIT_1E, INIT_1D, INIT_1C, INIT_1B, INIT_1A, INIT_19, INIT_18, INIT_17, INIT_16, INIT_15,
                          INIT_14, INIT_13, INIT_12, INIT_11, INIT_10, INIT_0F, INIT_0E, INIT_0D, INIT_0C, INIT_0B, INIT_0A,
                          INIT_09, INIT_08, INIT_07, INIT_06, INIT_05, INIT_04, INIT_03, INIT_02, INIT_01, INIT_00};
    reg [8191:0] first;
    generate
        if (W == 18) begin : wide
            initial begin
                first = {INIT_1F, INIT_1E, INIT_1D, INIT_1C, INIT_1B, INIT_1A, INIT_19, INIT_18, INIT_17, INIT_16, INIT_15,
                         INIT_14, INIT_13, INIT_12, INIT_11, INIT_10, INIT_0F, INIT_0E, INIT_0D, INIT_0C, INIT_0B, INIT_0A,
                         INIT_09, INIT_08, INIT_07, INIT_06, INIT_05, INIT_04, INIT_03, INIT_02, INIT_01, INIT_00};
                for (i = 0; i < 512; i = i + 1) mem[i] = {1'b0, first[16 * i + 8 +: 8], 1'b0, first[16 * i +: 8]};
            end
            wire [17:0] q = REGMODE_B == "OUTREG" ? o : r;
            assign {dob, doa} = q;
            always @(posedge clka) if (on) mem[aw] <= {dib, dia};
        end else begin : narrow
            initial begin first = 0; for (i = 0; i < (1 << L); i = i + 1) mem[i] = 0; end
            wire [W-1:0] q = REGMODE_B == "OUTREG" ? o : r;
            assign dob = W == 1 ? {8'd0, q[0]} : q;
            assign doa = 9'd0;
            always @(posedge clka) if (on) mem[aw] <= W == 1 ? dia[1] : dia[W-1:0];
        end
    endgenerate
    initial {r, o} = 0;
    reg [17:0] at;
    function [15:0] word(input [8:0] n);       // for a bench: a 512 x 16 memory's word
        begin
            at = mem[n];
            word = {at[16:9], at[7:0]};
        end
    endfunction
    always @(posedge clkb) begin
        r <= mem[ar];
        o <= r;
    end
    wire unused = &{1'b0, csb, cea, ocea, rsta, ceb, oceb, web, rstb, init[0]};
endmodule
/* verilator lint_on UNUSEDSIGNAL */ /* verilator lint_on UNUSEDPARAM */
