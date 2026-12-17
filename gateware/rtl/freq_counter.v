// Reciprocal counter: whole cycles between two rising crossings at least `gate` clocks apart, and the clocks they took.
// No crossing for a whole gate: the result reads 0 edges.
module freq_counter (
    input                   clk,
    input                   rst,
    input signed      [7:0] s,
    input signed      [7:0] hi,
    input signed      [7:0] lo,
    input            [31:0] gate,
    output reg       [31:0] edges,
    output reg       [31:0] clks,
    output reg              fresh       // one pulse per result
);
    reg        up, down, st, rise, running, full, quiet;
    reg [31:0] n, t, idle;
    always @(posedge clk) begin
        up   <= s >= hi;
        down <= s <= lo;
        st   <= up || (st && !down);
        rise <= up && !st;
        full  <= t >= gate;
        quiet <= idle >= gate;
        fresh <= 1'b0;
        t    <= t + 32'd1;
        idle <= rise ? 32'd1 : quiet ? idle : idle + 32'd1;
        if (rise) begin
            if (!running) begin
                running <= 1'b1;
                t <= 32'd1;
                full <= 1'b0;
                n <= 32'd0;
            end else if (full) begin
                edges <= n + 32'd1;
                clks  <= t;
                fresh <= 1'b1;
                t <= 32'd1;
                full <= 1'b0;
                n <= 32'd0;
            end else n <= n + 32'd1;
        end else if (quiet && (running || full)) begin
            running <= 1'b0;
            edges <= 32'd0;
            clks  <= 32'd0;
            fresh <= 1'b1;
            t <= 32'd1;
            full <= 1'b0;
        end
        if (rst) begin
            st <= 1'b0;
            rise <= 1'b0;
            running <= 1'b0;
            n <= 32'd0;
            t <= 32'd1;
            idle <= 32'd0;
            edges <= 32'd0;
            clks <= 32'd0;
            fresh <= 1'b0;
        end
    end
endmodule
