// Multi boot: holds rebootn low for 8 us (DS300 section 2.8.11 asks for 2.5 us) so the FPGA reloads itself from
// flash_addr << 16. High from configuration on, also before the clock runs.
module fpga_reboot (
    input        clk,
    input        rst,
    input        request,
    input  [7:0] flash_addr
);
    reg       rebootn;
    reg [7:0] addr;
    reg [9:0] left;
    initial begin
        rebootn = 1'b1;
        addr = 8'h00;
        left = 10'd0;
    end
    always @(posedge clk) begin
        if (rst) begin
            rebootn <= 1'b1;
            left <= 10'd0;
        end else if (request && rebootn) begin
            rebootn <= 1'b0;
            addr <= flash_addr;
            left <= 10'd1000;
        end else if (left != 10'd0) left <= left - 10'd1;
        else rebootn <= 1'b1;
    end
    (* keep *)                          // no outputs: synthesis would remove it
    EG_LOGIC_MBOOT #(.ADDR_SOURCE_SEL("DYNAMIC")) mboot (.rebootn(rebootn), .dynamic_addr(addr));
endmodule
