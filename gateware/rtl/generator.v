// The signal generator: a 48-bit DDS at 125 MS/s with AM, FM and bursts from a second, slower sine oscillator.
// Off (the reset state) the DAC sits at mid-scale. Settings wait in staged registers until R_GEN_APPLY.
// out = offset + wave x amplitude; amplitude 0x8000 = full scale. 14-bit straight binary codes.
`include "fh_regs.vh"
module generator #(parameter SINE_HEX = "sine_quarter.hex") (
    input             clk,
    input             rst,
    input             wr,
    input      [7:0]  wa,
    input      [15:0] wd,
    input      [7:0]  ra,
    output reg [15:0] rd,
    input             kill,             // the MCU fell silent: output off
    output reg [13:0] dac,
    output reg        on,
    output reg        sync              // one pulse at each cycle's start
);
    localparam W_SINE = 3'd0, W_SQUARE = 3'd1, W_RAMP = 3'd2, W_TRI = 3'd3, W_ARB = 3'd4, W_NOISE = 3'd5;
    localparam M_AM = 2'd1, M_FM = 2'd2, M_BURST = 2'd3;

    reg [4:0]  mode_st, mode;
    reg [47:0] step_st, step;
    reg [15:0] duty_st, duty, ampl_st, ampl, burst_st, burst;
    reg signed [13:0] offs_st, offs;
    reg [31:0] mstep_st, mstep;
    reg [15:0] mdepth_st, mdepth;
    reg        apply, restart;
    reg [11:0] taddr;
    wire [2:0] wave = mode[2:0];
    wire [1:0] mod = mode[4:3];

    (* ram_style = "bram_9k" *) reg signed [13:0] arb [0:4095];
    reg        t_we;
    reg [11:0] t_wa;
    reg [13:0] t_wd;
    reg signed [13:0] arb_q;

    always @(posedge clk) begin
        apply <= 1'b0;
        t_we <= 1'b0;
        if (wr) case (wa)
            `R_GEN_MODE:   mode_st <= wd[4:0];
            `R_GEN_STEP0:  step_st[15:0] <= wd;
            `R_GEN_STEP1:  step_st[31:16] <= wd;
            `R_GEN_STEP2:  step_st[47:32] <= wd;
            `R_GEN_DUTY:   duty_st <= wd;
            `R_GEN_AMPL:   ampl_st <= wd > 16'h8000 ? 16'h8000 : wd;
            `R_GEN_OFFS:   offs_st <= wd[13:0];
            `R_GEN_BURST:  burst_st <= wd;
            `R_GEN_MSTEP0: mstep_st[15:0] <= wd;
            `R_GEN_MSTEP1: mstep_st[31:16] <= wd;
            `R_GEN_MDEPTH: mdepth_st <= wd;
            `R_GEN_APPLY: begin
                apply <= 1'b1;
                restart <= wd[0];       // 0: the phase runs on through the change
            end
            `R_GEN_ENABLE: on <= wd[0];
            `R_GEN_TADDR:  taddr <= wd[11:0];
            `R_GEN_TDATA: begin
                t_we <= 1'b1;
                t_wa <= taddr;
                t_wd <= wd[13:0];
                taddr <= taddr + 12'd1;
            end
            default: ;
        endcase
        if (kill) on <= 1'b0;
        if (apply) begin
            mode <= mode_st;
            step <= step_st;
            duty <= duty_st;
            ampl <= ampl_st;
            offs <= offs_st;
            burst <= burst_st;
            mstep <= mstep_st;
            mdepth <= mdepth_st;
        end
        rd <= ra == `R_GEN_ENABLE ? {15'd0, on} : 16'd0;
        if (rst) begin
            on <= 1'b0;
            apply <= 1'b0;
            restart <= 1'b0;
            {mode_st, mode} <= 10'd0;
            {step_st, step} <= 96'd0;
            {duty_st, duty} <= 32'h80008000;
            {ampl_st, ampl} <= 32'd0;
            {offs_st, offs} <= 28'd0;
            {burst_st, burst} <= 32'h00010001;
            {mstep_st, mstep} <= 64'd0;
            {mdepth_st, mdepth} <= 32'd0;
            taddr <= 12'd0;
            t_we <= 1'b0;
        end
    end
    always @(posedge clk) if (t_we) arb[t_wa] <= t_wd;
    always @(posedge clk) arb_q <= arb[phase_q[47:36]];

    // A quarter sine, 1024 x 13 bits, one read port for the signal and one for the modulation
    (* ram_style = "bram_9k" *) reg [12:0] sine [0:1023];
    initial $readmemh(SINE_HEX, sine);
    reg [12:0] sq, mq;
    reg [9:0]  sa, ma;
    always @(posedge clk) sq <= sine[sa];
    always @(posedge clk) mq <= sine[ma];

    // Modulating oscillator
    reg [31:0] mphase;
    reg        mwrap;
    reg        mneg1, mneg2;
    reg signed [13:0] m;                // -8191..8191
    reg signed [30:0] fm_p;
    reg [47:0] inc;
    always @(posedge clk) begin
        {mwrap, mphase} <= {1'b0, mphase} + {1'b0, mstep};
        ma    <= mphase[30] ? ~mphase[29:20] : mphase[29:20];
        mneg1 <= mphase[31];
        mneg2 <= mneg1;
        m     <= mneg2 ? -$signed({1'b0, mq}) : $signed({1'b0, mq});
        fm_p  <= m * $signed({1'b0, mdepth});
        // Full depth moves the step by 2^40: +-488 kHz
        inc   <= mod == M_FM ? step + {{6{fm_p[30]}}, fm_p, 11'd0} : step;
        if (rst || (apply && restart)) begin
            mphase <= 32'd0;
            mwrap <= 1'b0;
        end
    end

    // Signal phase; in a burst it stops at its start once the cycles are done
    reg [47:0] phase;
    reg        pwrap;
    reg [15:0] cycles;
    reg        active;
    wire       gated = mod == M_BURST && !active;
    wire [48:0] psum = {1'b0, phase} + {1'b0, inc};
    always @(posedge clk) begin
        pwrap <= 1'b0;
        if (!gated) begin
            phase <= psum[47:0];
            pwrap <= psum[48];
            if (psum[48] && mod == M_BURST) begin
                if (cycles <= 16'd1) begin
                    active <= 1'b0;
                    phase <= 48'd0;
                end
                cycles <= cycles - 16'd1;
            end
        end
        if (mod == M_BURST && mwrap) begin
            active <= 1'b1;
            cycles <= burst;
            phase <= 48'd0;
        end
        sync <= pwrap;
        if (rst || (apply && restart)) begin
            phase <= 48'd0;
            active <= 1'b1;
            cycles <= burst_st;
        end
    end

    // Shapes: phase_q, then two clocks for the tables, then one register for all
    reg [47:0] phase_q;
    reg        gate1, gate2, gate3;
    reg        neg1, neg2;
    reg [15:0] p2, p3;
    reg        sq2, sq3;
    reg [22:0] lfsr;
    reg signed [13:0] w;
    reg signed [13:0] arb_q2;
    wire [13:0] tri_up = p3[15] ? ~p3[14:1] : p3[14:1];
    always @(posedge clk) begin
        phase_q <= phase;
        gate1 <= gated;
        sa    <= phase_q[46] ? ~phase_q[45:36] : phase_q[45:36];
        neg1  <= phase_q[47];
        gate2 <= gate1;
        p2    <= phase_q[47:32];
        sq2   <= phase_q[47:32] < duty;
        neg2  <= neg1;
        gate3 <= gate2;
        p3    <= p2;
        sq3   <= sq2;
        arb_q2 <= arb_q;
        lfsr  <= {lfsr[14:0], lfsr[22:15] ^ lfsr[17:10]};   // x^23 + x^18 + 1, eight steps a clock
        case (wave)
            W_SINE:   w <= neg2 ? -$signed({1'b0, sq}) : $signed({1'b0, sq});
            W_SQUARE: w <= sq3 ? 14'sd8191 : -14'sd8191;
            W_RAMP:   w <= {!p3[15], p3[14:2]};
            W_TRI:    w <= {!tri_up[13], tri_up[12:0]};
            W_ARB:    w <= arb_q2;
            W_NOISE:  w <= lfsr[13:0];
            default:  w <= 14'sd0;
        endcase
        if (gate3) w <= 14'sd0;
        if (rst) lfsr <= 23'h2AAAAA;
    end

    // Amplitude (AM: 1 at the crest, 1 - depth in the trough), offset, limits
    reg [13:0] trough;                  // 0 at the crest, 16382 in the trough
    reg [29:0] cut_p;
    reg [32:0] am_p;
    reg [16:0] level;
    reg signed [31:0] wa_p;
    reg signed [15:0] sum;
    wire [16:0] keep = 17'h10000 - {1'b0, cut_p[29:14]};
    always @(posedge clk) begin
        trough <= 14'd8191 - $unsigned(m);
        cut_p  <= trough * mdepth;
        am_p   <= keep * ampl[15:0];
        level  <= mod == M_AM ? am_p[32:16] : {1'b0, ampl};
        wa_p   <= w * $signed({1'b0, level});
        sum    <= $signed(wa_p[30:15]) + $signed({{2{offs[13]}}, offs});
        if (!on) dac <= 14'h2000;
        else if (sum > 16'sd8191) dac <= 14'h3FFF;
        else if (sum < -16'sd8192) dac <= 14'h0000;
        else dac <= {!sum[13], sum[12:0]};
        if (rst) dac <= 14'h2000;
    end
endmodule
