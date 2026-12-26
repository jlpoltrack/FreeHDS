#!/usr/bin/env python3
"""Proves the HDS2202S's meas_chan.v against the shared one (Yosys): each register both have, so every published word, is
the same in every clock, whatever the points, clears, joins and publications are. Assumed: a pass's end (over) comes 4 clocks
or more after a point or a clear, and never in two clocks running; run.py's live_ls and trace_ls check that it does.

    python3 gateware/sim/meas_equiv.py          # 0 when proven; a few seconds

It then takes the assumption away and breaks the copy in turn: a proof that still holds then proves nothing."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import run

RTL = run.GW / "rtl"
ENV = """module env(input clk, rst, clr, v, input signed [15:0] lo, hi, input [15:0] idx, input [8:0] unit, input ends, with_prev,
           pub, c_we, input [3:0] c_at, r_at, output [63:0] r_set);
    reg [2:0] q;
    reg o;
    initial {q, o} = 4'd0;
    wire over = ends && (FREE || (!v && !clr && q == 3'd0 && !o));
    always @(posedge clk) {q, o} <= {q[1:0], v || clr, over};
    meas_chan m(.clk(clk), .rst(rst), .clr(clr), .v(v), .lo(lo), .hi(hi), .idx(idx), .unit(unit), .over(over), .with_prev(with_prev),
                .pub(pub), .c_we(c_we), .c_at(c_at), .r_at(r_at), .r_set(r_set));
endmodule
"""


def prove(own, free=0):
    """(proven, the names of the bits that aren't)"""
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        (d / "env.v").write_text(ENV.replace("FREE", f"1'b{free}"))
        (d / "gold.v").write_text((RTL / "meas_chan.v").read_text())
        (d / "gate.v").write_text(own)
        steps = "".join(f"read_verilog -sv env.v {g}.v; hierarchy -top env; proc; flatten; memory_dff; memory_map; opt_clean; "
                        f"rename env {g}; design -stash {g}; " for g in ("gold", "gate"))
        r = subprocess.run([run.tool("yosys"), "-p", steps + "design -copy-from gold -as gold gold; design -copy-from gate -as gate "
                            "gate; equiv_make gold gate eq; hierarchy -top eq; opt -purge; equiv_simple -undef; "
                            "equiv_induct -undef -seq 4; equiv_status"], cwd=d, capture_output=True, text=True, timeout=900)
        if r.returncode:
            sys.exit(r.stdout[-2000:] + r.stderr)
        left = set(re.findall(r"Unproven \$equiv \S+: \\?(\S+)", r.stdout))
        return "Equivalence successfully proven!" in r.stdout, sorted({re.sub(r"\[\d+\]$|_gold$", "", n) for n in left})


def main():
    own = (RTL / "hds2202s/meas_chan.v").read_text()
    ok, left = prove(own)
    print("meas_chan.v: " + ("the same in every clock" if ok else f"NOT proven the same: {', '.join(left)}"))
    print("  without the assumption: " + ", ".join(prove(own, 1)[1]))
    for what, a, b in (("a point ahead forgotten", "took_x ? gt_p : gt_x", "gt_x"),
                       ("the clear forgotten", "c1 || lo < mn", "lo < mn")):
        assert own.count(a) == 1, a
        broken, left = prove(own.replace(a, b))
        print(f"  {what}: " + ("PROVEN ALL THE SAME" if broken else "caught, " + ", ".join(left)))
        ok = ok and not broken
    return not ok


if __name__ == "__main__":
    sys.exit(main())
