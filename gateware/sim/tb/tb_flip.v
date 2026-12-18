// acquire, record_port and traces together: records that change, or are written over, while a pass draws one. A pass
// draws only the record it took at go, and ends unshown only when a capture writes over it; ACQ_PRE/POST written
// during a capture leave its length alone; bit 6 tells of the record shown now. Constant samples: each record one row.
`timescale 1ns/1ps
`include "fh_regs.vh"
module tb_flip;
    localparam AW = 10;
    reg clk = 0, rst = 1;
    always #4 clk = !clk;
    reg               wr = 0, frame = 0;
    reg      [7:0]    wa = 0, ra = `R_ACQ_STATUS;
    reg      [15:0]   wd = 0;
    reg signed [7:0]  s_a = 0, s_b = 0;
    wire              we, r_ok, r_split, r_bank, r_one, r_hires, r_src, r_peak, r_new, w_begin, w_split, w_bank;
    wire              p_split, p_bank;
    wire     [AW:0]   r_len;
    wire     [AW-1:0] waddr, first, raddr, t_addr;
    wire     [15:0]   wdata, rdata, rd_acq, rd_trc, below;
    wire              t_req, t_gnt, t_val, o_gnt, o_val;
    acquire #(.AW(AW)) acq (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(1'b0), .rd_busy(1'b0),
                            .rd(rd_acq), .s_a(s_a), .s_b(s_b), .we(we), .waddr(waddr), .wdata(wdata), .first(first),
                            .rec_ok(r_ok), .rec_split(r_split), .rec_bank(r_bank), .rec_one(r_one),
                            .rec_hires(r_hires), .rec_src(r_src), .rec_peak(r_peak), .rec_len(r_len), .rec_new(r_new),
                            .w_begin(w_begin), .w_split(w_split), .w_bank(w_bank));
    record_mem #(.AW(AW)) mem (.clk(clk), .we(we), .waddr(waddr), .wdata(wdata), .raddr(raddr), .rdata(rdata));
    record_port #(.AW(AW)) port_r (.clk(clk), .a_req(1'b0), .a_addr({AW{1'b0}}), .a_gnt(o_gnt), .a_val(o_val),
                                   .b_req(t_req), .b_addr(t_addr), .b_gnt(t_gnt), .b_val(t_val), .split(r_split),
                                   .bank(r_bank), .b_split(p_split), .b_bank(p_bank), .raddr(raddr));
    traces #(.AW(AW)) trc (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd(rd_trc), .frame(frame),
                           .x(9'd0), .y(8'd0), .on(1'b1), .sx(9'd0), .sy(8'd0), .s_below(), .hold(1'b0), .c_ch1(16'd1),
                           .c_ch2(16'd2), .c_dot(16'd4), .c_edge(16'd3),
                           .first(first), .shown(r_ok), .split(r_split), .bank(r_bank), .rec_new(r_new),
                           .w_begin(w_begin), .w_split(w_split), .w_bank(w_bank), .p_split(p_split), .p_bank(p_bank),
                           .len(r_len), .one(r_one), .hires(r_hires), .peak(r_peak), .src(r_src), .req(t_req),
                           .addr(t_addr), .gnt(t_gnt), .val(t_val), .rdata(rdata), .below(below));

    integer errors = 0, dones = 0, news = 0, begins = 0, begins_busy = 0;
    always @(posedge clk) begin
        if (trc.done) dones <= dones + 1;
        if (r_new) news <= news + 1;
        if (w_begin) begins <= begins + 1;
        if (w_begin && trc.busy) begins_busy <= begins_busy + 1;
    end
    task write(input [7:0] a, input [15:0] d);
        begin
            @(posedge clk) #1 {wr, wa, wd} = {1'b1, a, d};
            @(posedge clk) #1 wr = 0;
        end
    endtask
    task pulse;
        begin
            @(posedge clk) #1 frame = 1;
            @(posedge clk) #1 frame = 0;
        end
    endtask
    task wait_pass;
        begin
            repeat (4) @(posedge clk);
            while (trc.busy) @(posedge clk);
            repeat (2) @(posedge clk);
        end
    endtask
    task ctrl(output [15:0] v);
        begin
            @(posedge clk) #1 ra = `R_TRACE_CTRL;
            repeat (2) @(posedge clk);
            #1 v = rd_trc;
            ra = `R_ACQ_STATUS;
        end
    endtask
    // CH1's entries in the shown bank: every one {top, bottom} = row - 1, row + 1 (the pen)
    task check(input [8*48:1] what, input [7:0] row);
        integer i, bad;
        reg [15:0] e;
        begin
            bad = 0;
            for (i = 0; i < 300; i = i + 1) begin
                e = trc.layer.front ? trc.layer.a1[i] : trc.layer.a0[i];
                if (e !== {row - 8'd1, row + 8'd1}) begin
                    if (bad == 0) $display("FAIL flip: %0s: x %0d rows %0d-%0d, not %0d-%0d", what, 11 + i, e[15:8],
                                           e[7:0], row - 1, row + 1);
                    bad = bad + 1;
                end
            end
            if (bad != 0) errors = errors + 1;
        end
    endtask
    task capture(input signed [7:0] a, input [15:0] mode, input [15:0] post);
        begin
            s_a = a;
            s_b = 8'sd20;
            write(`R_ACQ_MODE, mode);
            write(`R_ACQ_DIV0, 16'd1);
            write(`R_ACQ_PRE, 16'd0);
            write(`R_ACQ_POST, post);
            write(`R_ACQ_CMD, 16'd1);
            write(`R_ACQ_CMD, 16'd4);
        end
    endtask
    task complete;
        begin
            repeat (20) @(posedge clk);
            while (!rd_acq[3]) @(posedge clk);
            repeat (4) @(posedge clk);
        end
    endtask
    integer d0, n0, b0;
    reg [15:0] v;
    initial begin
        repeat (4) @(posedge clk);
        #1 rst = 0;
        repeat (4) @(posedge clk);
        write(`R_TRACE_START0, 16'd0);
        write(`R_TRACE_START1, 16'd0);
        write(`R_TRACE_STEP, 16'h01B5);             // 512 points over 300 columns
        write(`R_TRACE_CTRL, 16'd3);
        // a record of +50 (row 69) in half 0
        capture(8'sd50, 16'd0, 16'd512);
        complete;
        pulse;
        wait_pass;
        check("record 1", 8'd69);
        // a record of -50 (row 169) into half 1, completing while a pass on record 1 runs: that pass is record 1's
        capture(-8'sd50, 16'd0, 16'd512);
        repeat (200) @(posedge clk);
        {d0, n0} = {dones, news};
        pulse;
        wait_pass;
        if (news != n0 + 1 || dones != d0 + 1) begin
            $display("FAIL flip: %0d records in during the pass (want 1), %0d passes shown (want 1)", news - n0,
                     dones - d0);
            errors = errors + 1;
        end
        check("the pass during which record 2 came", 8'd69);
        ctrl(v);
        if (v[6]) begin
            $display("FAIL flip: bit 6 says drawn, but only the record before is on the screen");
            errors = errors + 1;
        end
        pulse;
        wait_pass;
        check("record 2", 8'd169);
        ctrl(v);
        if (!v[6]) begin
            $display("FAIL flip: record 2 drawn, but bit 6 is 0");
            errors = errors + 1;
        end
        // a pass on record 2; record 3 goes into half 0 (the pass goes on), record 4 into half 1: that ends it unshown
        {d0, b0} = {dones, begins_busy};
        pulse;
        capture(8'sd20, 16'd0, 16'd16);
        complete;
        capture(-8'sd20, 16'd0, 16'd16);
        complete;
        wait_pass;
        if (dones != d0 || begins_busy != b0 + 2) begin
            $display("FAIL flip: record 2 written over during its pass: %0d passes shown (want 0), %0d captures begun",
                     dones - d0, begins_busy - b0);
            $display("    during it (want 2)");
            errors = errors + 1;
        end
        check("after the pass ended unshown", 8'd169);
        write(`R_TRACE_STEP, 16'h000C);             // 14 of its 16 points over 300 columns
        write(`R_TRACE_CTRL, 16'd3);
        pulse;
        wait_pass;
        check("record 4 (-20: row 139)", 8'd139);
        write(`R_TRACE_STEP, 16'h01B5);
        write(`R_TRACE_CTRL, 16'd3);
        // ACQ_POST written for the next capture while this one runs: the record keeps its 512 words
        s_a = 8'sd10;
        write(`R_ACQ_POST, 16'd512);
        write(`R_ACQ_CMD, 16'd1);
        write(`R_ACQ_POST, 16'd16);
        write(`R_ACQ_PRE, 16'd8);
        write(`R_ACQ_CMD, 16'd4);
        complete;
        if (r_len != 11'd512) begin
            $display("FAIL flip: ACQ_PRE and POST written during a capture of 512 words: its length %0d", r_len);
            errors = errors + 1;
        end
        pulse;
        wait_pass;
        check("that record (+10: row 109)", 8'd109);
        // roll begun while a pass runs: it ends unshown
        d0 = dones;
        pulse;
        repeat (100) @(posedge clk);
        if (!trc.busy) begin
            $display("FAIL flip: the pass was over before roll began");
            errors = errors + 1;
        end
        s_a = -8'sd100;
        write(`R_ACQ_MODE, 16'h0040);
        write(`R_ACQ_CMD, 16'd1);
        wait_pass;
        if (dones != d0) begin
            $display("FAIL flip: roll begun during a pass: it was shown");
            errors = errors + 1;
        end
        check("after roll began", 8'd109);
        if (errors == 0) $display("PASS flip");
        $finish;
    end
endmodule
