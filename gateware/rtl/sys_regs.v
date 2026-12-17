// Identity, unlock, scratch and reboot.
// Until the firmware writes the unlock key only the display registers shared with stock act: Owon's bootloader, our
// loader and older main images, which write stock's registers, can then switch nothing in the analog parts.
`include "fh_regs.vh"
module sys_regs #(
    parameter [15:0] VERSION = 16'h0001,
    parameter [31:0] BUILD   = 32'h0
) (
    input             clk,
    input             rst,
    input             bus_wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    input      [15:0] status,
    output reg        unlocked,
    output            wr,           // writes for the other blocks, gated
    output reg        reboot,       // stays up: the FPGA reloads from reboot_addr << 16 of its flash
    output reg [7:0]  reboot_addr
);
    reg [15:0] scratch;
    wire shared = wa == `R_LCD_DATA || wa == `R_LCD_WRITE || wa == `R_LAYERS || wa == `R_BUZZER ||
                  wa == `R_BACKLIGHT || wa[7:4] == 4'hC || wa == `R_PANEL;
    assign wr = bus_wr && (unlocked || shared);

    always @(posedge clk) begin
        if (bus_wr && wa == `R_UNLOCK) unlocked <= wd == `FH_UNLOCK_KEY;
        if (bus_wr && wa == `R_SCRATCH) scratch <= wd;
        if (wr && wa == `R_REBOOT_ADDR) reboot_addr <= wd[7:0];
        if (wr && wa == `R_REBOOT_KEY && wd == `FH_REBOOT_KEY) reboot <= 1'b1;
        case (ra)
            `R_ID0:         rd <= 16'h4648;  // "FH"
            `R_ID1:         rd <= 16'h4453;  // "DS"
            `R_VERSION:     rd <= VERSION;
            `R_BUILD0:      rd <= BUILD[15:0];
            `R_BUILD1:      rd <= BUILD[31:16];
            `R_STATUS:      rd <= status;
            `R_SCRATCH:     rd <= scratch;
            `R_UNLOCK:      rd <= {15'd0, unlocked};
            `R_REBOOT_ADDR: rd <= {8'd0, reboot_addr};
            `R_READY:       rd <= 16'd1;     // stock's index: the bootloader and the loader wait for it
            default:        rd <= 16'd0;
        endcase
        if (rst) begin
            unlocked    <= 1'b0;
            scratch     <= 16'd0;
            reboot      <= 1'b0;
            reboot_addr <= 8'h0D;            // the golden image's place in the dual-boot layout (docs/gateware.md)
        end
    end
endmodule
