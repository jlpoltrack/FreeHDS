// Averaging on the HDS2202S at 125 MSa/s to 1 GSa/s, one channel and two: ls_acquire with its walk, record_port and the
// memory that takes eight words a clock. The bench finds each trigger in the samples by itself, to 1/256 of 1 ns, and
// works out every average from them; plain, repeated and high-resolution captures between the runs must be as ever.
`timescale 1ns/1ps
`include "ls_regs.vh"
module tb_lsavg;
    localparam AW = 10, SIZE = 1 << AW, HALF = SIZE / 2, H = 1 << 17, LATE = 5, NONE = -9999;
    reg clk = 0, rst = 1;
    always #4 clk = !clk;
    reg               wr = 0, p_busy = 0, b_req = 0, noisy = 0, dead = 0;
    reg      [7:0]    wa = 0, ra = `R_ACQ_STATUS;
    reg      [15:0]   wd = 0;
    reg      [63:0]   s_a = 0, s_b = 0;
    wire              we, r_ok, r_one, r_hires, r_new, r_placed, v_req, v_gnt, v_val, w_begin;
    wire signed [10:0] r_place;
    wire     [AW:0]   r_len;
    wire     [AW-1:0] waddr, first, raddr, r_mask, r_base, w_mask, w_base, v_addr;
    wire     [15:0]   wdata, rdata, rd;
    wire     [1:0]    wlg;
    wire     [127:0]  wwide;
    wire     [8:0]    r_unit;
    reg      [AW-1:0] b_addr = 0;
    ls_acquire #(.AW(AW)) acq (.clk(clk), .gen_cycle(1'b0), .rst(rst), .wr(wr), .wa(wa), .wd(wd), .ra(ra), .rd_end(1'b0),
        .rd_busy(1'b0), .p_busy(p_busy), .p_mask({1'b0, {(AW - 1){1'b1}}}), .p_base({AW{1'b0}}), .rd(rd), .s_a(s_a), .s_b(s_b),
        .we(we), .wlg(wlg), .waddr(waddr), .wdata(wdata), .wwide(wwide), .first(first), .rec_ok(r_ok), .rec_mask(r_mask),
        .rec_base(r_base), .rec_one(r_one), .rec_hires(r_hires), .rec_unit(r_unit), .rec_len(r_len), .rec_new(r_new),
        .w_begin(w_begin), .w_mask(w_mask), .w_base(w_base), .rec_place(r_place), .rec_placed(r_placed), .v_req(v_req),
        .v_addr(v_addr), .v_gnt(v_gnt), .v_val(v_val), .rdata(rdata));
    ls_record_mem #(.AW(AW)) mem (.clk(clk), .we(we), .wlg(wlg), .waddr(waddr), .wdata(wdata), .wwide(wwide), .raddr(raddr),
                                  .rdata(rdata));
    record_port #(.AW(AW)) port_r (.clk(clk), .a_req(1'b0), .a_addr({AW{1'b0}}), .a_mask({AW{1'b1}}), .a_base({AW{1'b0}}),
                                   .b_mask({AW{1'b1}}), .b_base({AW{1'b0}}), .b_req(b_req), .b_addr(b_addr), .c_req(v_req),
                                   .c_addr(v_addr), .c_gnt(v_gnt), .c_val(v_val), .raddr(raddr));
    integer errors = 0, seed = 5, r, i, k;
    task bad(input [8*60:1] what);
        begin
            errors = errors + 1;
            if (errors < 12) $display("FAIL lsavg: %0s, run %0d (%0t)", what, r, $time);
        end
    endtask

    // ---- the signal at 1 GSa/s, a triangle with a notch and noise, its history, and its crossings by clock
    reg signed [7:0] h_a [0:H-1], h_b [0:H-1];
    integer rose [0:H/8-1];                    // the first rise through 0 in a clock, 1/256 sample; NONE none
    integer c = 0, t = 0, period = 700, amp = 2, level_hyst = 6, x0, x1, xt, lane;
    reg     up = 0;
    function integer shape(input integer x);
        begin
            shape = x < period ? x * 160 / period - 80 : 240 - x * 160 / period;
            if (x > period * 5 / 4 && x < period * 5 / 4 + 9) shape = 20;
        end
    endfunction
    always @(posedge clk) begin
        c = c + 1;
        #1;
        rose[c % (H / 8)] = NONE;
        for (lane = 0; lane < 8; lane = lane + 1) begin
            t = (t + 1) % (2 * period);
            x0 = dead ? 0 : shape(t) + $random(seed) % amp;
            x1 = dead ? 0 : -shape((t + 37) % (2 * period)) + $random(seed) % amp;
            s_a[8 * lane +: 8] = x0;
            s_b[8 * lane +: 8] = x1;
            h_a[(8 * c + lane) % H] = x0;
            h_b[(8 * c + lane) % H] = x1;
            if (up && x0 >= 0 && rose[c % (H / 8)] == NONE) rose[c % (H / 8)] = 256 * lane - 256 * x0 / (x0 - xt);
            up = x0 <= -level_hyst || (up && x0 < 0);
            xt = x0;
        end
        b_addr = waddr + $urandom % 4;
        b_req = noisy && $unsigned($random(seed)) % 3 != 0;
    end
    reg [15:0] copy [0:SIZE-1];
    always @(posedge clk) if (we)
        for (lane = 0; lane < (1 << wlg); lane = lane + 1)
            copy[waddr + lane] = wlg == 0 ? wdata : wwide[16 * ((waddr + lane) % 8) +: 16];

    // ---- the model
    integer two, fast, div, pre, post, delay, l2, single, count = 0, walks = 0, news = 0, replaced = 0, stops = 0, waits = 0;
    integer g, near, sv, at_c, step, long, frac, place, base, phase, seen [0:7];
    reg signed [15:0] avg [0:SIZE-1];
    reg real_c = 0, ck = 0, ck2 = 0, took = 0, averaged = 0;
    always @(negedge clk) begin
        if (w_begin && p_busy && w_mask == {AW{1'b1}}) bad("a run began under a pass");
        if (r_new) news = news + (r_ok ? 1 : 0);
        if (acq.accept) begin
            {at_c, phase, took} = {c - LATE, {7'd0, acq.sub}, acq.fire};
            if (took && averaged && rose[at_c % (H / 8)] == NONE) bad("a trigger where nothing crossed");
        end
        if (ck2) begin                                      // the walk's last write is in
            for (i = 0; i < pre + post; i = i + 1)
                if (copy[r_base | ((first + i[AW-1:0]) & r_mask)] !== avg[i]) begin
                    if (errors < 4) $display("word %0d: %h, want %h; count %0d near %0d fast %0d div %0d two %0d delay %0d", i,
                                             copy[r_base | ((first + i[AW-1:0]) & r_mask)], avg[i], count, near, fast, div,
                                             two, delay);
                    bad("an average");
                    i = SIZE;
                end
            if (!r_ok || !r_hires || r_one !== !two || r_len != pre + post || r_base != 0 || r_place != 0 || !r_placed ||
                r_unit != 9'd256 || acq.rec_real !== real_c) bad("the record's format");
            if (acq.v_count != count) bad("AVG_COUNT");
        end
        if (averaged && r_ok && !ck && !ck2 && !r_placed) bad("the place gone between averages");
        {ck2, ck} = {ck, acq.v_done};
        if (acq.v_go) begin
            // samples a point and a word; where the trigger is past its word's start, and that word's first sample
            step = fast != 0 ? 8 >> fast : 8 * div;
            long = two ? step : 2 * step;
            real_c = acq.real_trg;
            if (real_c !== took) bad("whose trigger it was");
            frac = took ? rose[at_c % (H / 8)] : 0;
            if (fast != 0) begin
                k = (frac + 255 + 2048) / 256 - 8;          // the sample at or past the crossing: -7 to 7
                base = k >= 0 ? k / long * long : -((long - 1 - k) / long * long);
                frac = frac - 256 * base;
                base = 8 * at_c + base;
            end else begin
                frac = frac + 2048 * phase;
                base = 8 * (at_c - phase);
            end
            place = frac / step;                            // 1/256 point, towards 0 as the gateware has it
            near = (place + 128 + 1024) / 256 - 4;
            if (place - acq.t_place > 1 || acq.t_place - place > 1) bad("the place");
            seen[near + 1] = seen[near + 1] + 1;
            g = 0;
            for (k = 1; k < 6; k = k + 1) if ((1 << (k - 1)) < count + 1) g = k;
            if (g > l2) g = l2;
            if (!real_c) g = 0;
            for (i = 0; i < pre + post; i = i + 1) begin
                k = (two ? i / 2 : i) - pre / (1 + two) + delay / (1 + two) + near;
                k = (base + k * step + 4 * H) % H;
                sv = 256 * (two && i % 2 ? h_b[k] : h_a[k]);
                avg[i] = g == 0 ? sv : avg[i] + ((sv - avg[i] + (1 << (g - 1))) >>> g);
            end
            replaced = replaced + (!real_c && count != 0);
            count = real_c ? count + 1 : 0;
            walks = walks + 1;
        end
    end
    task write(input [7:0] a, input [15:0] d);
        begin
            @(posedge clk) #2 {wr, wa, wd} = {1'b1, a, d};
            @(posedge clk) #2 wr = 0;
        end
    endtask
    task read(input [7:0] a, output [15:0] v);
        begin
            @(posedge clk) #2 ra = a;
            repeat (2) @(posedge clk);
            #2 v = rd;
        end
    endtask
    reg [15:0] v, n0;
    integer had;
    // A capture of another kind right after a run: its words against the samples, or a level's high-resolution value
    task other(input integer hires);
        integer w, s, at, wrong;
        begin
            averaged = 0;
            write(`R_ACQ_MODE, hires ? 16'h0020 : r % 4 == 0 ? 16'h0080 : 16'h0000);
            write(`R_ACQ_FAST, hires ? 0 : 3);
            write(`R_ACQ_SHIFT, 0);
            write(`R_ACQ_DIV0, hires ? 5 : 1);              // the sum of 10 samples
            write(`R_ACQ_PRE, 100);
            write(`R_ACQ_POST, 200);
            write(`R_ACQ_DELAY0, 0);
            write(`R_ACQ_CMD, 1);
            for (w = 0; w < 100000 && !(acq.rise && !acq.start); w = w + 1) @(negedge clk);
            if (w == 100000) bad("no plain capture after a run");
            at = 8 * at_c + (rose[at_c % (H / 8)] + 255 + 2048) / 256 - 8 - 100;
            repeat (3) @(negedge clk);
            wrong = 0;
            if (r_hires !== hires[0] || r_one || r_unit != (hires ? 10 : 256)) bad("a plain record's format");
            for (s = 0; s < 300; s = s + 1) begin
                v = copy[r_base | ((first + s[AW-1:0]) & r_mask)];
                if (hires ? ^v === 1'bx : v !== {h_b[(at + s) % H], h_a[(at + s) % H]}) wrong = wrong + 1;
            end
            if (wrong != 0) bad("a plain record after a run");
            write(`R_ACQ_CMD, 2);
        end
    endtask
    initial begin
        #400000000 $display("FAIL lsavg: still running, state %0d, run %0d", acq.state, r);
        $finish;
    end
    initial begin
        for (i = 0; i < 8; i = i + 1) seen[i] = 0;
        for (i = 0; i < H / 8; i = i + 1) rose[i] = NONE;
        repeat (4) @(posedge clk);
        #2 rst = 0;
        write(`R_TRG_HYST, 6);
        write(`R_ACQ_MODE, 16'h0011);                       // the whole memory written once
        write(`R_ACQ_POST, SIZE);
        write(`R_ACQ_CMD, 1);
        r = 0;
        while (!acq.ready) @(posedge clk);
        for (r = 0; r < 160; r = r + 1) begin
            two = r % 2;
            fast = r / 2 % 4;
            period = 300 + $unsigned($random(seed)) % 900;
            amp = r % 5 == 0 ? 1 : 1 + $unsigned($random(seed)) % 8;
            level_hyst = 12;
            write(`R_TRG_HYST, level_hyst);
            div = fast != 0 ? 1 : 1 + $unsigned($random(seed)) % (r % 3 ? 3 : 20);
            k = r % 5 == 0 && div < 6 ? HALF - (fast != 0 ? 32 : 0) : 16 + 2 * ($unsigned($random(seed)) % 60);
            if (two) k = k / 4 * 4;
            pre = two ? 4 * ($unsigned($random(seed)) % (k / 4)) : 2 * ($unsigned($random(seed)) % (k / 2));
            if (r % 9 == 8) pre = 0;
            post = k - pre;
            delay = r % 3 == 2 ? 2 * ($unsigned($random(seed)) % 90) : 0;
            l2 = 1 + r % 5;
            single = r / 8 % 2;
            noisy = r % 7 == 1;
            write(`R_ACQ_MODE, 16'h0200 | (two ? 0 : 1) | (r % 16 < 8 && r % 3 == 0 ? 16 : 0));
            write(`R_ACQ_FAST, fast != 0 ? fast : 4);
            write(`R_ACQ_DIV0, div);
            write(`R_ACQ_PRE, pre);
            write(`R_ACQ_DELAY0, delay);
            write(`R_ACQ_WAIT0, 2000);
            write(`R_ACQ_WAIT1, 0);
            write(`R_TRG_MODE, 0);
            write(`R_TRG_LEVEL, 0);
            write(`R_AVG_SHIFT, {7'd0, single[0], 5'd0, l2[2:0]});
            read(`R_ACQ_RECORDS, n0);
            write(`R_ACQ_POST, post);                       // two clocks before the start, the closest there is
            {count, news} = 64'd0;
            p_busy = r % 5 == 2;
            write(`R_ACQ_CMD, 1);
            #1 averaged = 1;
            if (p_busy) begin
                repeat (200) @(posedge clk);
                #2 if (acq.state != 3'd1) bad("no wait for the pass");
                p_busy = 0;
                waits = waits + 1;
            end
            repeat (8) @(posedge clk);
            read(`R_ACQ_STATUS, v);
            if (v[5]) bad("refused");
            if (single) begin
                for (i = 0; i < 400000 && acq.repeats; i = i + 1) @(posedge clk);
                repeat (4) @(posedge clk);
                read(`R_ACQ_STATUS, v);
                had = walks;
                if (v[3:0] != 4'hD || count != 1 << l2) bad("Single's end");
                read(`R_AVG_COUNT, v);
                if (v != count) bad("AVG_COUNT read");
                repeat (3000) @(posedge clk);
                if (walks != had) bad("a capture after Single's last");
            end else begin
                if (r % 3 == 0) begin                       // Auto: no signal for a while, then again
                    while (count < 3) @(posedge clk);
                    #2 dead = 1;
                    while (count != 0) @(posedge clk);
                    #2 dead = 0;
                    while (count < 2) @(posedge clk);
                end
                k = $unsigned($random(seed)) % (r % 16 == 1 ? 60 : 12000);
                repeat (k) @(posedge clk);
                read(`R_ACQ_STATUS, v);
                if (v[3]) bad("ready while it runs");
                write(`R_ACQ_CMD, 2);
                read(`R_ACQ_STATUS, v);                     // idle, or done once the walk under way is
                for (i = 0; i < 4 * SIZE && v[3:0] != 4'h0 && !v[3]; i = i + 1) read(`R_ACQ_STATUS, v);
                if (v[3] && acq.walking) bad("done before its walk");
                had = walks;
                stops = stops + 1;
                repeat (3000) @(posedge clk);
                if (walks != had || acq.walking) bad("captures go on after a stop");
                read(`R_ACQ_STATUS, v);
                if (v[2:0] != 0 && v[3:0] != 4'hD) bad("the state after a stop");
            end
            read(`R_ACQ_RECORDS, v);
            if (v - n0 != news || r_ok != (news != 0) || news > 1) bad("a record for each run");
            read(`R_ACQ_PLACE, v);
            if (r_ok && v != {real_c, 15'd0}) bad("ACQ_PLACE");
            if (r % 4 < 2) other(r % 4 == 1 && acq.CIC);
        end
        // refused: N 1 and 64, peak, high resolution, roll, repeat, segments, odd PRE, past half the ring, and fast past
        // its 32 words less; the last is taken
        averaged = 0;
        for (k = 0; k < 11; k = k + 1) begin
            write(`R_ACQ_FAST, k == 9 ? 3 : 0);
            write(`R_ACQ_DELAY0, 0);
            write(`R_ACQ_DIV0, 1);
            write(`R_AVG_SHIFT, k == 0 ? 0 : k == 1 ? 6 : 2);
            write(`R_ACQ_PRE, k == 7 ? 7 : 8);
            write(`R_ACQ_POST, k == 8 ? HALF : k == 9 ? HALF - 38 : 8);
            write(`R_ACQ_MODE, 16'h0201 | (k == 2 ? 4 : k == 3 ? 32 : k == 4 ? 64 : k == 5 ? 128 : k == 6 ? 256 : 0));
            write(`R_ACQ_CMD, 1);
            repeat (8) @(posedge clk);
            read(`R_ACQ_STATUS, v);
            if (v[5] !== (k < 10)) bad("a setting taken or refused wrongly");
            write(`R_ACQ_CMD, 2);
            repeat (200) @(posedge clk);
        end
        $display("nearest samples -1 to 2: %0d %0d %0d %0d", seen[0], seen[1], seen[2], seen[3]);
        if (walks < 800 || replaced < 5 || stops < 50 || waits < 20 || seen[1] < 100 || seen[2] < 100) bad("too little seen");
        if (errors == 0) $display("PASS lsavg (%0d captures averaged, %0d replaced it, %0d stops)", walks, replaced, stops);
        $finish;
    end
endmodule
