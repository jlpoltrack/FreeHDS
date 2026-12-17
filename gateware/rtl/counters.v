// The two channels' frequency counters and their registers. Reading starts with R_CNT_SEL: writing it takes a copy of
// that channel's latest result, so the four words read after it belong together.
`include "fh_regs.vh"
module counters (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    input signed [7:0] s1,
    input signed [7:0] s2
);
    reg [31:0] gate;
    reg signed [7:0] h1, l1, h2, l2;
    wire [31:0] e1, c1, e2, c2;
    wire f1, f2;
    reg [7:0]  q1, q2;
    reg [31:0] e, c;
    freq_counter ch1 (.clk(clk), .rst(rst), .s(s1), .hi(h1), .lo(l1), .gate(gate), .edges(e1), .clks(c1), .fresh(f1));
    freq_counter ch2 (.clk(clk), .rst(rst), .s(s2), .hi(h2), .lo(l2), .gate(gate), .edges(e2), .clks(c2), .fresh(f2));
    always @(posedge clk) begin
        if (wr) case (wa)
            `R_CNT_GATE0: gate[15:0] <= wd;
            `R_CNT_GATE1: gate[31:16] <= wd;
            `R_CNT1_HI: h1 <= wd[7:0];
            `R_CNT1_LO: l1 <= wd[7:0];
            `R_CNT2_HI: h2 <= wd[7:0];
            `R_CNT2_LO: l2 <= wd[7:0];
            `R_CNT_SEL: begin
                e <= wd[0] ? e2 : e1;
                c <= wd[0] ? c2 : c1;
            end
            default: ;
        endcase
        if (f1) q1 <= q1 + 8'd1;
        if (f2) q2 <= q2 + 8'd1;
        case (ra)
            `R_CNT_SEQ:    rd <= {q2, q1};
            `R_CNT_EDGES0: rd <= e[15:0];
            `R_CNT_EDGES1: rd <= e[31:16];
            `R_CNT_CLKS0:  rd <= c[15:0];
            `R_CNT_CLKS1:  rd <= c[31:16];
            default:       rd <= 16'd0;
        endcase
        if (rst) begin
            gate <= 32'd12500000;       // 100 ms
            h1 <= 8'sd4;
            l1 <= -8'sd4;
            h2 <= 8'sd4;
            l2 <= -8'sd4;
            q1 <= 8'd0;
            q2 <= 8'd0;
            e <= 32'd0;
            c <= 32'd0;
        end
    end
endmodule
