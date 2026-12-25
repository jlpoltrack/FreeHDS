// Captures of eight samples a clock with a small record (256 words), from the registers to the read-out words: rates
// above 125 MSa/s, extremes and sums over every sample, and the trigger's place among them. run.py makes the settings
// and signals and checks every record against fast_model.py; this only plays and writes down.
`timescale 1ns/1ps
`include "ls_regs.vh"
module tb_fast;
    parameter SLIM = 0;                      // 1: the HDS2202S's leaner blocks
    localparam AW = 8;
    reg clk = 0, rst;
    always #4 clk = !clk;
    reg               wr, rd_end, rd_busy;
    reg        [7:0]  wa, ra;
    reg        [15:0] wd;
    reg        [127:0] s;
    wire              we;
    wire       [1:0]  wlg;
    wire       [127:0] wwide;
    wire       [AW-1:0] waddr, first, raddr;
    wire       [15:0] wdata, rdata, rd_acq, rd_pos, rd_word, rd_rec = rd_pos | rd_word;
    wire     [AW-1:0] r_mask, r_base;
    ls_acquire #(.AW(AW), .ILV(SLIM == 0), .WIDE(SLIM == 0), .EIGHT(1)) acq (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(rd_end),
                            .rd_busy(rd_busy), .gen_cycle(1'b0), .p_busy(1'b0), .p_mask({AW{1'b1}}), .p_base({AW{1'b0}}),
                            .rd(rd_acq), .w_a(s[63:0]), .w_b(s[127:64]), .we(we), .wlg(wlg), .waddr(waddr), .wdata(wdata),
                            .wwide(wwide), .first(first), .rec_mask(r_mask), .rec_base(r_base), .v_gnt(1'b0), .v_val(1'b0),
                            .rdata(16'd0));
    wire [AW-2:3] raddr_h;
    ls_record_mem #(.AW(AW), .EIGHT(1)) mem (.clk(clk), .we(we), .wlg(wlg), .waddr(waddr), .wdata(wdata), .wwide(wwide), .raddr(raddr), .raddr_h(raddr_h),
                               .rdata(rdata));
    wire              o_req, o_gnt, o_val;
    wire     [AW-1:0] o_addr;
    ls_readout #(.AW(AW)) out (.clk(clk), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(rd_end),
                            .rd(rd_pos), .word(rd_word), .first(first), .req(o_req), .addr(o_addr), .gnt(o_gnt), .val(o_val),
                            .rdata(rdata));
    ls_record_port #(.AW(AW)) port_r (.clk(clk), .rst(rst), .a_req(o_req), .a_addr(o_addr), .a_gnt(o_gnt), .a_val(o_val),
                                   .b_req(1'b0), .b_addr({AW{1'b0}}), .a_mask(r_mask), .a_base(r_base), .b_mask(r_mask),
                                   .b_base(r_base), .c_req(1'b0), .c_addr({AW{1'b0}}), .raddr(raddr), .raddr_h(raddr_h));
    reg [127:0] raw [0:32767];
    integer    n, len, fi, fo, got, i, cases, act, act_at, words, settings [0:19], k;
    reg        playing;
    reg [1023:0] name;
    always @(posedge clk) begin
        #0.5 s = playing ? raw[n < len ? n : len - 1] : 128'd0;
        if (playing) n = n + 1;
    end
    task write(input [7:0] a, input [15:0] d);
        begin
            @(posedge clk) #1;
            wr = 1;
            wa = a;
            wd = d;
            @(posedge clk) #1 wr = 0;
        end
    endtask
    task read(input [7:0] a);
        begin
            @(posedge clk) #1 ra = a;
            repeat (2) @(posedge clk);
            #1 $fwrite(fo, " %h", rd_acq | rd_rec);
        end
    endtask
    task get(input [7:0] a, output integer v);
        begin
            @(posedge clk) #1 ra = a;
            rd_busy = 1;
            repeat (2) @(posedge clk);
            #1 v = rd_acq | rd_rec;
            @(posedge clk) #1 rd_end = 1;
            @(posedge clk) #1 {rd_end, rd_busy} = 2'b00;
            repeat (2) @(posedge clk);
        end
    endtask
    initial begin
        {wr, rd_end, rd_busy, playing, rst} = 5'b00001;
        {wa, ra, wd} = 0;
        n = 0;
        len = 1;
        cases = 0;
        if (!$value$plusargs("cases=%s", name)) $finish;
        fi = $fopen(name, "r");
        if (!$value$plusargs("out=%s", name)) $finish;
        fo = $fopen(name, "w");
        repeat (5) @(posedge clk);
        #1 rst = 0;
        // as tb_acq's, with ACQ_FAST in the place of roll's mid-run read
        while ($fscanf(fi, "%d", settings[0]) == 1) begin
            for (i = 1; i < 20; i = i + 1) got = $fscanf(fi, "%d", settings[i]);
            len = settings[10];
            for (i = 0; i < len; i = i + 1) got = $fscanf(fi, "%h", raw[i]);
            act = settings[8];
            act_at = settings[9];
            words = settings[2] + settings[3];
            write(`R_ACQ_MODE, settings[0]);
            write(`R_ACQ_FAST, settings[18]);
            write(`R_ACQ_DIV0, settings[1] & 65535);
            write(`R_ACQ_DIV1, settings[1] >> 16);
            write(`R_ACQ_DELAY0, settings[19] & 65535);
            write(`R_ACQ_DELAY1, settings[19] >> 16);
            write(`R_ACQ_WAIT0, settings[4] & 65535);
            write(`R_ACQ_WAIT1, settings[4] >> 16);
            write(`R_TRG_MODE, settings[5]);
            write(`R_TRG_LEVEL, settings[6]);
            write(`R_TRG_HYST, settings[7]);
            write(`R_TRG_LEVEL2, settings[11]);
            write(`R_TRG_COND, settings[12]);
            write(`R_TRG_T1_0, settings[13] & 65535);
            write(`R_TRG_T1_1, settings[13] >> 16);
            write(`R_TRG_T2_0, settings[14] & 65535);
            write(`R_TRG_T2_1, settings[14] >> 16);
            write(`R_TRG_HOLD0, settings[15] & 65535);
            write(`R_TRG_HOLD1, settings[15] >> 16);
            write(`R_TRG_COUNT, settings[16]);
            write(`R_ACQ_SHIFT, settings[17]);
            write(`R_ACQ_PRE, settings[2]);
            write(`R_ACQ_POST, settings[3]);        // the last before the start: the sums of both must have settled
            ra = `R_ACQ_STATUS;
            n = 0;
            playing = 1;
            write(`R_ACQ_CMD, 16'd1);
            write(`R_ACQ_FAST, settings[18] ^ 7);   // for the next capture, not this one
            write(`R_ACQ_POST, 16'd9);
            write(`R_ACQ_DELAY0, 16'd5);
            repeat (4) @(posedge clk);
            #2;
            while (n < len && !rd_acq[3] && !rd_acq[5] && !(act == 2 && n > act_at + 8)) begin
                if ((act == 1 || act == 2) && n == act_at) write(`R_ACQ_CMD, act == 1 ? 16'd4 : 16'd2);
                else @(posedge clk);
                #2;
            end
            repeat (20) @(posedge clk);             // the trigger's place is worked out after the record
            $fwrite(fo, "%0d", cases);
            read(`R_ACQ_STATUS);
            read(`R_ACQ_FRAC);
            read(`R_ACQ_SUB1);
            read(`R_ACQ_SUB0);
            read(`R_ACQ_PLACE);
            get(`R_ACQ_COUNT0, k);
            get(`R_ACQ_COUNT1, i);
            $fwrite(fo, " %h %h", i[15:0], k[15:0]);
            ra = `R_ACQ_STATUS;
            repeat (3) @(posedge clk);
            #1 if (rd_acq[3]) begin
                write(`R_RD_POS, 16'd0);
                repeat (9) @(posedge clk);
                for (i = 0; i < words; i = i + 1) begin
                    read(`R_RD_DATA);
                    @(posedge clk) #1 rd_end = 1;
                    @(posedge clk) #1 rd_end = 0;
                    repeat (2) @(posedge clk);
                end
            end
            $fwrite(fo, "\n");
            playing = 0;
            write(`R_ACQ_CMD, 16'd2);
            repeat (3) @(posedge clk);
            #1 cases = cases + 1;
        end
        $fclose(fo);
        $display("PASS fast (%0d captures played)", cases);
        $finish;
    end
endmodule
