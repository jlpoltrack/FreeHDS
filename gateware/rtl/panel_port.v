// The panel's reset line and the serial port to its setup registers, as stock has them, and which layers are shown.
// Owon's bootloader and our resident loader use these indexes on any gateware and know no lock.
`include "fh_regs.vh"
module panel_port #(
    parameter [17:0] RESET_CLKS = 18'd96_250,       // 0.77 ms, stock's 5,000 pixel clocks
    parameter [8:0]  BIT_CLKS   = 9'd400            // 312.5 kHz
) (
    input             clk,
    input             rst,
    input             live,         // low, clock or not: the outputs as stock's are after configuration
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    output reg [1:0]  layers,       // bit 0: the MCU's frame, bit 1: the traces
    output reg        pin_reset,    // low resets; it rises by itself, as with stock
    output reg        pin_cs,       // low during a transfer
    output reg        pin_scl,      // always running; rises in the middle of a bit
    output reg        pin_sda
);
    reg [17:0] wait_n;
    reg [8:0]  n;
    reg [4:0]  left;                // bits still to show, the present one included
    reg [15:0] bits, next;
    reg        waiting;
    wire       fall = n == BIT_CLKS - 9'd1;
    initial begin
        layers = 2'b01;
        wait_n = 18'd0;
        n = 9'd0;
        left = 5'd0;
        bits = 16'd0;
        next = 16'd0;
        waiting = 1'b0;
        {pin_reset, pin_cs, pin_scl, pin_sda} = 4'b0011;    // as stock's after configuration
    end
    always @(posedge clk) begin
        if (wait_n != RESET_CLKS) wait_n <= wait_n + 18'd1;
        n <= fall ? 9'd0 : n + 9'd1;
        if (fall) begin
            if (left != 5'd0) begin
                left <= left - 5'd1;
                bits <= bits << 1;
            end else if (waiting && wait_n == RESET_CLKS) begin   // a word waits while the panel is in reset
                left    <= 5'd16;
                bits    <= next;
                waiting <= 1'b0;
            end
        end
        if (wr) case (wa)
            `R_LAYERS:      layers <= wd[1:0];
            `R_PANEL_RESET: wait_n <= 18'd0;
            `R_PANEL_SETUP: begin   // one may wait; a second one replaces it
                next    <= wd;
                waiting <= 1'b1;
            end
            default: ;
        endcase
        case (ra)
            `R_LAYERS:      rd <= {14'd0, layers};
            `R_PANEL_RESET: rd <= {15'd0, pin_reset};
            `R_PANEL_SETUP: rd <= {15'd0, waiting || left != 5'd0};
            default:        rd <= 16'd0;
        endcase
        if (rst) begin
            layers  <= 2'b01;
            wait_n  <= 18'd0;
            n       <= 9'd0;
            left    <= 5'd0;
            waiting <= 1'b0;
        end
    end
    always @(posedge clk or negedge live)
        if (!live) {pin_reset, pin_cs, pin_scl, pin_sda} <= 4'b0011;
        else begin
            pin_reset <= wait_n == RESET_CLKS;
            pin_scl   <= n >= BIT_CLKS >> 1;
            pin_cs    <= left == 5'd0;
            if (left != 5'd0) pin_sda <= bits[15];
        end
endmodule
