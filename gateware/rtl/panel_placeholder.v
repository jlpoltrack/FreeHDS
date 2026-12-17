// NOT A PANEL DRIVER. The scope's panel and its interface are unknown (docs/gateware.md), so this only keeps the pixel
// stream moving at a pace set by two parameters. The real driver replaces it behind the same ports: it pulses start,
// takes pixels with ready, and owns every sync signal, clock and timing the panel turns out to need.
module panel_placeholder #(
    parameter PIXEL_CLKS = 20,
    parameter FRAME_CLKS = 2083333
) (
    input             clk,
    input             rst,
    output reg        start,
    input             valid,
    output            ready,
    input      [15:0] rgb,
    input             hole,
    output reg        px_strobe,
    output reg [15:0] px_rgb
);
    reg [31:0] frame_n;
    reg [7:0]  pixel_n;
    initial frame_n = 32'd16;
    assign ready = pixel_n == 8'd0;
    always @(posedge clk) begin
        start   <= frame_n == 32'd0;
        frame_n <= frame_n == 32'd0 ? FRAME_CLKS - 32'd1 : frame_n - 32'd1;
        px_strobe <= valid && ready;
        if (valid && ready) begin
            px_rgb  <= hole ? 16'h0000 : rgb;
            pixel_n <= PIXEL_CLKS[7:0] - 8'd1;
        end else if (!ready) pixel_n <= pixel_n - 8'd1;
        if (rst) begin
            start <= 1'b0;
            frame_n <= 32'd16;
            pixel_n <= 8'd0;
            px_strobe <= 1'b0;
            px_rgb <= 16'd0;
        end
    end
endmodule
