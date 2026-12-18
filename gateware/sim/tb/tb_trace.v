// The traces against trace_model.py: a record, one column pass while readout's side is busy or not, then every pixel.
`timescale 1ns/1ps
module tb_trace;
    localparam AW = 10;
    reg               clk = 0, rst = 1;
    always #4 clk = !clk;
    reg               we, go, swap, grid, one, hires, src, busy_on;
    reg      [AW-1:0] waddr, first, start;
    reg      [15:0]   wdata, step;
    reg      [1:0]    show;
    reg      [8:0]    x;
    reg      [7:0]    y;
    wire     [AW-1:0] raddr, t_addr;
    wire     [15:0]   rdata, wd_a, wd_b, below;
    wire              t_req, t_gnt, t_val, o_gnt, o_val, c_we, busy, done;
    wire     [8:0]    c_wa;
    reg               o_req;
    reg      [AW-1:0] o_addr;
    record_mem #(.AW(AW)) mem (.clk(clk), .we(we), .waddr(waddr), .wdata(wdata), .raddr(raddr), .rdata(rdata));
    record_port #(.AW(AW)) port_r (.clk(clk), .a_req(o_req), .a_addr(o_addr), .a_gnt(o_gnt), .a_val(o_val),
                                   .b_req(t_req), .b_addr(t_addr), .b_gnt(t_gnt), .b_val(t_val), .split(1'b0), .bank(1'b0),
                                   .raddr(raddr));
    trace_cols #(.AW(AW)) cols (.clk(clk), .rst(rst), .go(go), .keep(1'b1), .start(start), .step(step), .first(first), .one(one),
                                .hires(hires), .src(src), .req(t_req), .addr(t_addr), .gnt(t_gnt), .val(t_val),
                                .rdata(rdata), .we(c_we), .wa(c_wa), .wd_a(wd_a), .wd_b(wd_b), .busy(busy),
                                .done(done));
    trace_layer layer (.clk(clk), .rst(rst), .x(x), .y(y), .show(show), .grid(grid), .c_ch1(16'd1), .c_ch2(16'd2),
                       .c_dot(16'd4), .c_edge(16'd3), .we(c_we), .wa(c_wa), .wd_a(wd_a), .wd_b(wd_b), .swap(swap),
                       .below(below));
    // readout's side, asking at random when busy_on: the drawer waits
    always @(posedge clk) begin
        o_req  <= busy_on && ($random & 3) != 0;
        o_addr <= $random;
    end
    integer fi, fo, n, i, k, xi, yi, v1, v2, v3, v4, v5, v6, v7, v8, v9, w, clocks, waited;
    reg [8*400:1] name;
    reg [320*8:1] line;
    initial begin
        {we, go, swap, grid, one, hires, src, busy_on, o_req} = 9'd0;
        {waddr, first, start, wdata, step, show, x, y} = 0;
        if (!$value$plusargs("cases=%s", name)) $finish;
        fi = $fopen(name, "r");
        if (!$value$plusargs("out=%s", name)) $finish;
        fo = $fopen(name, "w");
        repeat (4) @(posedge clk);
        #1 rst = 0;
        n = 0;
        while ($fscanf(fi, "%d %d %d %h %h %h %d %d %d", v1, v2, v3, v4, v5, v6, v7, v8, v9) == 9) begin
            for (k = 0; k < (1 << AW); k = k + 1) begin
                i = $fscanf(fi, "%h", w);
                @(posedge clk) #1 {we, waddr, wdata} = {1'b1, k[AW-1:0], w[15:0]};
            end
            @(posedge clk) #1 we = 0;
            {one, hires, src, first, start, step, show, grid, busy_on} =
                {v1[0], v2[0], v3[0], v4[AW-1:0], v5[AW-1:0], v6[15:0], v7[1:0], v8[0], v9[0]};
            @(posedge clk) #1 go = 1;
            @(posedge clk) #1 go = 0;
            waited = 0;
            while (!done && waited < 400000) begin
                @(posedge clk) #1 waited = waited + 1;
            end
            if (!done) $display("FAIL trace: no end to the pass in case %0d", n);
            swap = 1;
            @(posedge clk) #1 swap = 0;
            for (yi = 0; yi < 240; yi = yi + 1) begin
                for (xi = 0; xi < 320; xi = xi + 1) begin
                    {x, y} = {xi[8:0], yi[7:0]};
                    repeat (5) @(posedge clk);
                    #1 line[(320 - xi) * 8 -: 8] = "0" + below[7:0];
                end
                $fwrite(fo, "%0s\n", line);
            end
            n = n + 1;
        end
        $display("PASS trace (%0d pictures drawn)", n);
        $finish;
    end
endmodule
