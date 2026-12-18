// Stage 2's image (docs/gateware-bench.md): the 10 MHz clock, the PLL, the MCU's bus and the ADC's data balls, all
// inputs but the bus's 16 data balls, which drive only while NE and NOE are low. Every other ball stays unused.
`include "build_id.vh"
module fh_bus_top (
    input         clk_10m,
    input  [7:0]  bus_a,
    inout  [15:0] bus_d,
    input         bus_ne,
    input         bus_noe,
    input         bus_nwe,
    input  [7:0]  adc_a,
    input  [7:0]  adc_b
);
    wire clk, clk_adc, lock, step_done;
    pll_125 pll (.clk_10m(clk_10m), .clk_125m(clk), .clk_adc(clk_adc), .lock(lock), .step(1'b0), .earlier(1'b0),
                 .step_done(step_done));

    // Reset as fh_top's: until the PLL has been locked for 0.5 ms, and again whenever it loses lock
    reg [1:0] lock_s;
    reg [16:0] up;
    initial begin
        lock_s = 2'b00;
        up = 17'd0;
    end
    wire      rst = !up[16];
    always @(posedge clk) begin
        lock_s <= {lock_s[0], lock};
        if (!lock_s[1]) up <= 17'd0;
        else if (rst) up <= up + 17'd1;
    end

    wire [15:0] q;
    wire        oe;
    assign bus_d = oe ? q : 16'hzzzz;

    wire [7:0] a_rise, a_fall, b_rise, b_fall;
    ddr_in adc_da (.clk(clk), .pin(adc_a), .rise(a_rise), .fall(a_fall));
    ddr_in adc_db (.clk(clk), .pin(adc_b), .rise(b_rise), .fall(b_fall));

    wire       reboot;
    wire [7:0] reboot_addr;
    fh_bus_core #(.BUILD(`FH_BUILD_ID)) core (
        .clk(clk), .rst(rst), .pll_lock(lock_s[1]), .bus_a(bus_a), .bus_d(bus_d), .bus_ne(bus_ne),
        .bus_noe(bus_noe), .bus_nwe(bus_nwe), .bus_q(q), .bus_oe(oe), .reboot(reboot), .reboot_addr(reboot_addr),
        .adc_a_rise(a_rise), .adc_a_fall(a_fall), .adc_b_rise(b_rise), .adc_b_fall(b_fall));

    fpga_reboot reload (.clk(clk), .rst(rst), .request(reboot), .flash_addr(reboot_addr));
    wire unused = &{1'b0, clk_adc, step_done};
endmodule
