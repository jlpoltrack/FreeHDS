// One sample's step of the trigger's sequencer: its crossings of both levels in, the kind's state and a candidate out,
// then holdoff. Crossings in one sample go upwards from the lower level, downwards from the upper one.
module trig_step (
    input      [2:0]  kind,
    input      [1:0]  sel,          // 0 rising, positive, entering; 1 falling, negative, leaving; 2 and 3 either
    input      [1:0]  cond,
    input             r1, f1,       // crossings of level 1
    input             rH, fH, rL, fL,   // and of the upper and the lower level
    input             g1, g2, gh,   // from a mark (the hold's) before this clock, T1, T2, HOLD are reached
    input             eq, n1, atn,  // Nth edge: one more crossing reaches N; N is 1; the count is at N
    input             z1, z2, o1, o2, oh,   // T1 or T2 is 0; T1, T2, HOLD at most 1
    input             mk_in,        // a mark in this clock's earlier sample: 1 since then
    input             hmk_in,
    input      [4:0]  st_in,        // {valid, mark is a rise, runt above, runt below, an edge seen}
    output reg [4:0]  st_out,
    output reg        edge_o,       // Nth edge: a crossing, and whether it starts a new count
    output reg        idle_o,
    output reg        mk,           // a mark in this sample
    output            fire,
    output reg [1:0]  lev           // where it crossed: 0 level 1, 1 the upper level, 2 the lower, 3 nowhere (timeout)
);
    localparam EDGE = 3'd0, PULSE = 3'd1, RUNT = 3'd2, WINDOW = 3'd3, SLOPE = 3'd4, TIMEOUT = 3'd5, NTH = 3'd6;
    reg        v, up, p, n, sn, cand;
    wire       rise_ok = sel != 2'd1, fall_ok = sel != 2'd0;
    wire       a1 = mk_in ? o1 : g1, a2 = mk_in ? o2 : g2;  // reached, from a mark before this sample
    function width_ok(input [1:0] how, input t1_reached, input t2_reached);
        case (how)
            2'd0: width_ok = !t1_reached;
            2'd1: width_ok = t1_reached;
            2'd2: width_ok = t1_reached && !t2_reached;
            default: width_ok = !t1_reached || t2_reached;
        endcase
    endfunction
    always @* begin
        {v, up, p, n, sn} = st_in;
        {edge_o, idle_o} = 2'b00;
        mk = 1'b0;
        cand = 1'b0;
        lev = 2'd0;
        case (kind)
            EDGE: cand = (rise_ok && r1) || (fall_ok && f1);
            PULSE: begin
                cand = v && ((f1 && up && rise_ok) || (r1 && !up && fall_ok)) && width_ok(cond, a1, a2);
                if (r1 || f1) {v, up, mk} = {1'b1, r1, 1'b1};
            end
            RUNT: begin
                if (rL) p = 1'b1;
                if (rH) begin
                    if (n && fall_ok) {cand, lev} = {1'b1, 2'd1};
                    {p, n} = 2'b00;
                end
                if (fH) n = 1'b1;
                if (fL) begin
                    if (p && rise_ok) {cand, lev} = {1'b1, 2'd2};
                    {p, n} = 2'b00;
                end
            end
            WINDOW: begin
                if (rL && rise_ok) {cand, lev} = {1'b1, 2'd2};
                else if (rH && fall_ok) {cand, lev} = {1'b1, 2'd1};
                if (fH && rise_ok) {cand, lev} = {1'b1, 2'd1};
                else if (fL && fall_ok) {cand, lev} = {1'b1, 2'd2};
            end
            SLOPE: begin
                if (rL) {v, up, mk} = 3'b111;
                if (rH) begin
                    if (v && up && rise_ok) {cand, lev} = {width_ok(cond, mk ? z1 : a1, mk ? z2 : a2), 2'd1};
                    v = 1'b0;
                end
                if (fH) {v, up, mk} = 3'b101;
                if (fL) begin
                    if (v && !up && fall_ok) {cand, lev} = {width_ok(cond, mk ? z1 : a1, mk ? z2 : a2), 2'd2};
                    v = 1'b0;
                end
            end
            TIMEOUT: begin
                if ((sel == 2'd0 && f1) || (sel == 2'd1 && r1)) v = 1'b0;
                if ((sel == 2'd0 && r1) || (sel == 2'd1 && f1) || (sel[1] && (r1 || f1))) {v, mk} = 2'b11;
                if (v && (mk ? z1 : a1)) {cand, lev, v} = {1'b1, 2'd3, 1'b0};
            end
            NTH: if ((rise_ok && r1) || (fall_ok && f1)) begin
                {edge_o, idle_o} = {1'b1, !sn || (!z1 && a1) || (z1 && atn)};   // T1 0: every Nth crossing
                {sn, mk} = 2'b11;
                cand = idle_o ? n1 : eq;
            end
            default: ;
        endcase
        st_out = {v, up, p, n, sn};
    end
    assign fire = cand && (hmk_in ? oh : gh);
endmodule
