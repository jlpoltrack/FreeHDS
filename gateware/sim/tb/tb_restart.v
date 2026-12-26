// A start written in each clock from 8 before to 7 after the end of a repeated capture, where the next one starts by itself: a refused one
// leaves the capture idle, one with good settings runs with those. Then ACQ_CMD's bit 3 on an image that has it: the next
// capture waits before it begins, with nothing cleared, until the bit or a stop ends that; the released main image ignores it
`timescale 1ns/1ps
`include "fh_regs.vh"
module tb_restart;
    localparam AW = 10;
    reg clk = 0, rst = 1;
    always #4 clk = !clk;
    reg               wr = 0;
    reg        [7:0]  wa = 0;
    reg        [15:0] wd = 0;
    wire signed [7:0] s_a = 8'sd5, s_b = 8'sd5;     // no trigger but auto's: every capture takes as long
    wire              we, r_new;
    wire       [AW-1:0] waddr;
    wire       [15:0] wdata, status;
    wire       [AW:0] r_len;
    acquire #(.AW(AW)) acq (.clk(clk), .gen_cycle(1'b0), .v_gnt(1'b0), .v_val(1'b0), .rdata(16'd0),
                            .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(`R_ACQ_STATUS), .rd_end(1'b0),
                            .rd_busy(1'b0), .p_busy(1'b0), .p_mask({AW{1'b1}}), .p_base({AW{1'b0}}), .rd(status), .s_a(s_a),
                            .s_b(s_b), .we(we), .waddr(waddr), .wdata(wdata), .rec_len(r_len), .rec_new(r_new));
    // the same with the bit, whatever the build
    wire              p_we;
    acquire #(.AW(AW), .MCU_CURVE(1)) can (.clk(clk), .gen_cycle(1'b0), .v_gnt(1'b0), .v_val(1'b0), .rdata(16'd0),
                            .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(`R_ACQ_RECORDS), .rd_end(1'b0),
                            .rd_busy(1'b0), .p_busy(1'b0), .p_mask({AW{1'b1}}), .p_base({AW{1'b0}}), .s_a(s_a),
                            .s_b(s_b), .we(p_we));
    integer p_wrote = 0, clears = 0, p_news = 0;
    always @(posedge clk) begin
        if (p_we) p_wrote = p_wrote + 1;
        if (can.rec_new) p_news = p_news + 1;
        if (can.begin_now && !can.cont) clears = clears + 1;       // a capture that begins with its trigger cleared
    end
    integer j, good, wrote = 0, news = 0, errors = 0, per, per2;
    wire    ends = acq.ready && !acq.ready_d;
    always @(posedge clk) begin
        if (we) wrote = wrote + 1;
        if (r_new) news = news + 1;
    end
    task write(input [7:0] a, input [15:0] d);
        begin
            @(posedge clk) #1 {wr, wa, wd} = {1'b1, a, d};
            @(posedge clk) #1 wr = 0;
        end
    endtask
    task period(output integer n);      // from this end to the next
        begin
            n = 1;
            @(negedge clk);
            while (!ends) begin
                n = n + 1;
                @(negedge clk);
            end
        end
    endtask
    initial begin
        repeat (4) @(posedge clk);
        #1 rst = 0;
        for (good = 0; good < 2; good = good + 1)
            for (j = -8; j < 8; j = j + 1) begin
                write(`R_ACQ_MODE, 16'h0090);       // repeat, auto
                write(`R_ACQ_DIV0, 16'd1);
                write(`R_ACQ_PRE, 16'd10);
                write(`R_ACQ_POST, 16'd20);
                write(`R_ACQ_WAIT0, 16'd0);         // auto's trigger at once
                write(`R_ACQ_WAIT1, 16'd0);
                write(`R_ACQ_CMD, 16'd1);
                repeat (300) @(posedge clk);
                if (good != 0) write(`R_ACQ_POST, 16'd40);
                else write(`R_ACQ_DIV0, 16'd0);     // refused
                period(per);
                period(per);
                period(per2);
                if (per != per2 || per < 20) begin
                    $display("FAIL restart: captures of %0d and %0d clocks", per, per2);
                    errors = errors + 1;
                end
                repeat (j < 0 ? per + j : j) @(posedge clk);
                #1 {wr, wa, wd} = {1'b1, `R_ACQ_CMD, 16'd1};
                @(posedge clk) #1 wr = 0;
                repeat (6) @(posedge clk);
                {wrote, news} = 64'd0;
                repeat (400) @(posedge clk);
                if (good != 0 ? news < 2 || r_len != 50 || status[5] : wrote != 0 || news != 0 || !status[5]
                    || acq.state != acq.IDLE) begin
                    $display("FAIL restart: %0s start %0d clocks from an end: state %0d, refused %0d, %0d words, %0d records",
                             good != 0 ? "a good" : "a refused", j, acq.state, status[5], wrote, news);
                    errors = errors + 1;
                end
                write(`R_ACQ_CMD, 16'd2);
                repeat (20) @(posedge clk);
            end
        write(`R_ACQ_CMD, 16'd1);
        repeat (300) @(posedge clk);
        for (j = 0; j < 60; j = j + 1) begin        // paused in each clock of a capture, the first over by then
            write(`R_ACQ_CMD, 16'd8);
            repeat (100) @(posedge clk);            // the one that ran ends, and no other begins
            #1 {p_wrote, p_news, clears, wrote} = 128'd0;
            repeat (200) @(posedge clk);
            if (p_wrote != 0 || p_news != 0 || !can.waiting || can.run) begin
                $display("FAIL restart: paused at %0d, %0d words and %0d records", j, p_wrote, p_news);
                errors = errors + 1;
            end
`ifndef LS_FORMS
            if (wrote < 100) begin
                $display("FAIL restart: a pause of %0d words on the image without it", wrote);
                errors = errors + 1;
            end
`endif
            write(`R_ACQ_CMD, 16'd0);
            repeat (300) @(posedge clk);
            if (p_wrote < 100 || p_news < 2 || clears != 0) begin
                $display("FAIL restart: after a pause %0d words, %0d records, %0d cleared", p_wrote, p_news, clears);
                errors = errors + 1;
            end
            repeat (j) @(posedge clk);
        end
        write(`R_ACQ_CMD, 16'd8);                   // a start ends it, and so does a stop
        repeat (100) @(posedge clk);
        write(`R_ACQ_CMD, 16'd1);
        repeat (20) @(posedge clk);
        if (can.paused || !can.run) begin
            $display("FAIL restart: paused %0d after a start", can.paused);
            errors = errors + 1;
        end
        write(`R_ACQ_CMD, 16'd8);
        write(`R_ACQ_CMD, 16'd2);
        repeat (20) @(posedge clk);
        if (can.paused || can.waiting || can.run) begin
            $display("FAIL restart: paused %0d, waiting %0d after a stop", can.paused, can.waiting);
            errors = errors + 1;
        end
        if (errors == 0) $display("PASS restart");
        $finish;
    end
endmodule
