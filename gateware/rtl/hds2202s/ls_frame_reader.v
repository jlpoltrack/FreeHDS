// The frame as a stream of pixels, left to right from the top row: the interface every panel driver builds on.
// start (one clock) begins a frame, also in the middle of one. A pixel moves when valid and ready are both high; up to
// four in 6 clocks (the panel takes one in 19). The first is there 8 clocks after start.
module ls_frame_reader #(parameter WORDS = 19200) (
    input             clk,
    input             rst,
    input             start,
    // frame store
    output            re,
    output reg [14:0] raddr,
    input      [15:0] rdata,
    // palette
    output     [3:0]  value,
    input      [15:0] value_rgb,
    // pixels
    output reg        valid,
    input             ready,
    output reg [15:0] rgb,
    output reg        hole,         // pixel value 0: what lies below shows through
    output reg        first,
    output reg        last
);
    // Two words: cur, whose pixels go out, and rdata, the next. Taking one asks for another, in rdata 6 clocks after
    // the take; the last pixel of a word waits for that.
    reg [15:0] cur;
    reg [2:0]  fill;                // steps still to go before rdata holds the first word, asked for at 5
    reg [2:0]  wait_;               // and until it holds the next
    reg        fetch;
    reg [1:0]  sub;                 // pixel within cur
    reg        run;                 // cur is valid
    reg        load;                // rdata moves to cur at the next chance
    reg [14:0] left;                // words still to show, cur included
    reg        top;                 // the next pixel is the frame's first
    initial begin
        left = WORDS[14:0];
        {raddr, valid, rgb, hole, first, last, cur, fill, fetch, sub, run, load, top, wait_} = {15'd0, 20'd0, 16'd0, 12'd0};
    end
    wire       move = !valid || ready;
    wire       go = run && (sub != 2'd3 || wait_ == 3'd0);
    wire       next = load || (go && move && sub == 2'd3);
    assign re = fetch || fill == 3'd5;
    // Stock's order: the low byte holds the left pair, the high nibble the left pixel
    assign value = sub == 2'd0 ? cur[7:4] : sub == 2'd1 ? cur[3:0] : sub == 2'd2 ? cur[15:12] : cur[11:8];

    always @(posedge clk) begin
        fetch <= next;
        if (re) raddr <= raddr + 15'd1;
        load <= fill == 3'd1;
        if (fill != 3'd0) fill <= fill - 3'd1;
        wait_ <= next ? 3'd5 : wait_ == 3'd0 ? wait_ : wait_ - 3'd1;
        if (next) cur <= rdata;
        if (load) run <= 1'b1;
        if (move) begin
            valid <= go;
            rgb   <= value_rgb;
            hole  <= value == 4'd0;
            first <= go && top;
            last  <= go && left == 15'd1 && sub == 2'd3;
            if (go) begin
                top <= 1'b0;
                sub <= sub + 2'd1;
                if (sub == 2'd3) begin
                    left <= left - 15'd1;
                    if (left == 15'd1) run <= 1'b0;
                end
            end
        end
        if (start || rst) begin
            raddr <= 15'd0;
            fill  <= start ? 3'd5 : 3'd0;
            wait_ <= 3'd0;
            fetch <= 1'b0;
            load  <= 1'b0;
            run   <= 1'b0;
            sub   <= 2'd0;
            left  <= WORDS[14:0];
            top   <= 1'b1;
            valid <= 1'b0;
        end
    end
endmodule
