#!/usr/bin/env python3
"""Build random EG4X20 designs of our own with TD, for fabric.py to learn the chip's routing from.

    FREEHDS_TD_DIR=<TD install> python3 tools/re/fabric/designs.py WORK KIND FIRST_SEED COUNT [--jobs 3]

KIND: logic (registers, adders, memories, multipliers on 4 clocks), clocks (the same on 8 to 12 clocks, with resets and
enables from pads), edges (nearly every ball used), strobes (clocks made by logic). Each design takes 10 to 25 s and
leaves in WORK/KIND/s<seed> the routed netlist TD writes as text (phy.pnl), the name of every bit it set (bits.log)
and the image (x.bin). Finished ones are kept. Touches no hardware. docs/gateware-tracing.md
"""
import argparse
import json
import os
import random
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(HERE, "..", "fpgaio-db.json")) as f:
    DB = json.load(f)
BALLS = [b for b in DB["balls"] if b not in DB["refused"]]
CLOCK_BALLS = [b for b in BALLS if DB["balls"][b]["clock"]]
TIMEOUT = 400  # s per TD run
TCL = """import_device eagle_20.db -package EG4X20BG256
read_hdl top.v -top top
read_adc top.adc
optimize_rtl
optimize_gate
legalize_phy_inst
place
route
write_pnl phy.pnl
bitgen -bin x.bin -no_date_info -info -log_file bits.log
"""


def constraints(named):
    return "".join("set_pin_assignment { %s } { LOCATION = %s; IOSTANDARD = LVCMOS33; }\n" % x for x in named)


def bus(name, balls):
    return [("%s[%d]" % (name, i), b) for i, b in enumerate(balls)]


def module(ports, body):
    return "module top(%s);\n%s\nendmodule\n" % (", ".join(ports), "\n".join(body))


def logic(seed, many=False):
    """Random registers behind random logic, mostly close by; many: more clocks, global resets, longer ways."""
    r = random.Random(seed)
    if many:
        nck = r.choice((8, 10, 12))
        cks = r.sample(CLOCK_BALLS, min(nck, len(CLOCK_BALLS)))
        sizes, far, reach = (1200, 2200, 3200), .1, 250
    else:
        cks = r.sample(CLOCK_BALLS, 4)
        sizes, far, reach = (1500, 3000, 4500), .04, 60
    nck = len(cks)
    rest = [b for b in BALLS if b not in cks]
    r.shuffle(rest)
    nin = r.randint(30, 70)
    ins, outs = rest[:nin], rest[nin:nin + r.randint(60, 90)]
    size = r.choice(sizes)

    def near(i):
        return "r[%d]" % (r.randrange(size) if r.random() < far else (i + r.randint(-reach, reach)) % size)

    def vec(i, n):
        return "{%s}" % ",".join(near(i) for _ in range(n))

    ports = ["input ck%d" % i for i in range(nck)]
    ports += ["input [%d:0] di" % (nin - 1), "output reg [%d:0] do_" % (len(outs) - 1)]
    body = ["reg [%d:0] r;" % (size - 1), "reg [%d:0] dq; always @(posedge ck0) dq <= di;" % (nin - 1)]
    i = 0
    while i < size:
        ck, edge = r.randrange(nck), r.choice(("posedge", "posedge", "negedge"))
        kind, n = r.random(), min(r.choice((4, 8, 8, 16)), size - i)
        if many:
            ce = r.choice((near(i), "dq[0]", "dq[1]", "di[2]"))
            rs = r.choice((near(i), "dq[3]", "di[4]", "di[5]"))
        else:
            ce, rs = near(i), near(i)
        mode = r.randrange(5)
        sens = "%s ck%d" % (edge, ck) + (" or posedge " + rs if mode == 3 else "")
        pre = ""
        if mode in (2, 3):
            pre = "if (%s) r[%d:%d] <= %d'd%d; else " % (rs, i + n - 1, i, n, r.randrange(1 << n))
        if mode in (1, 3, 4):
            pre += "if (%s) " % ce
        if kind < .25 and n >= 8:
            x, y = vec(i, n), vec(i, n)
            ex = "%s %s %s" % (x, r.choice("+-"), y)
        elif kind < .32 and n >= 8:
            x, y = vec(i, n), vec(i, n)
            ex = "{%d{%s < %s}} ^ %s" % (n, x, y, y)
        else:
            terms = []
            for _ in range(n):
                k = r.choice((1, 2, 3, 4, 4, 4, 5, 6))
                s = [near(i) for _ in range(k)]
                if r.random() < .08:
                    s[0] = "dq[%d]" % r.randrange(nin)
                e = s[0]
                for q in s[1:]:
                    e = "(%s %s %s%s)" % (e, r.choice("&|^"), r.choice(("", "~")), q)
                terms.append(e)
            ex = "{%s}" % ",".join(terms)
        body.append("always @(%s) %sr[%d:%d] <= %s;" % (sens, pre, i + n - 1, i, ex))
        i += n
    hang = []
    for m in range(r.randint(3, 10)):
        wd, aw = r.choice(((9, 10), (8, 10), (16, 9), (4, 11), (8, 12), (16, 11)))
        at = r.randrange(size)
        body.append("reg [%d:0] m%d [0:%d]; reg [%d:0] q%d; always @(posedge ck%d) begin if (%s) m%d[%s] <= %s; end "
                    "always @(posedge ck%d) q%d <= m%d[%s];"
                    % (wd - 1, m, (1 << aw) - 1, wd - 1, m, r.randrange(nck), near(at), m, vec(at, aw), vec(at, wd),
                       r.randrange(nck), m, m, vec(at, aw)))
        hang.append("q%d" % m)
    for m in range(r.randint(1, 8)):
        n, at = r.choice((9, 18)), r.randrange(size)
        body.append("reg [%d:0] p%d; always @(posedge ck%d) p%d <= %s * %s;"
                    % (2 * n - 1, m, r.randrange(nck), m, vec(at, n), vec(at, n)))
        hang.append("p%d" % m)
    k = len(outs)
    for o in range(k):  # everything must be seen: each output folds one slice of the registers
        s = "^r[%d:%d]" % ((o + 1) * size // k - 1, o * size // k) + "".join(" ^ ^" + h for h in hang[o::k])
        body.append("always @(posedge ck%d) do_[%d] <= %s;" % (r.randrange(nck), o, s))
    pins = [("ck%d" % i, c) for i, c in enumerate(cks)] + bus("di", ins) + bus("do_", outs)
    return module(ports, body), constraints(pins)


def clocks(seed):
    return logic(seed, many=True)


def edges(seed):
    """Nearly every ball used, little logic: fills the wires along the chip's edges."""
    r = random.Random(seed * 7919)
    cks = r.sample(CLOCK_BALLS, r.choice((2, 5, 9)))

    def side(b):
        return DB["balls"][b]["site"][:2]

    rest = [b for b in BALLS if b not in cks]
    r.shuffle(rest)
    n = len(rest) * r.choice((3, 4, 5)) // 10
    ins, outs = rest[:n], rest[n:]
    same = r.random() < .6
    body = ["reg [%d:0] dq; always @(posedge ck0) dq <= di;" % (n - 1)]
    for o, b in enumerate(outs):
        near = [i for i, x in enumerate(ins) if side(x) == side(b)] if same else []
        near = near if len(near) > 3 else list(range(n))
        t = ["%s[%d]" % (r.choice(("di", "dq")), r.choice(near)) for _ in range(r.choice((1, 1, 2, 4, 5)))]
        e, k = (" %s " % r.choice("&|^")).join(t), r.random()
        if k < .3:
            body.append("assign do_[%d] = %s;" % (o, e))
            continue
        c = r.randrange(len(cks))
        ce = "if (dq[%d]) " % r.choice(near) if r.random() < .4 else ""
        rs = r.choice(near)
        if r.random() < .4:
            body.append("reg o%d; always @(posedge ck%d or posedge dq[%d]) if (dq[%d]) o%d <= %d; else %so%d <= %s; "
                        "assign do_[%d] = o%d;" % (o, c, rs, rs, o, r.randrange(2), ce, o, e, o, o))
        else:
            body.append("reg o%d; always @(posedge ck%d) %so%d <= %s; assign do_[%d] = o%d;" % (o, c, ce, o, e, o, o))
    ports = ["input ck%d" % i for i in range(len(cks))]
    ports += ["input [%d:0] di" % (n - 1), "output [%d:0] do_" % (len(outs) - 1)]
    pins = [("ck%d" % i, c) for i, c in enumerate(cks)] + bus("di", ins) + bus("do_", outs)
    return module(ports, body), constraints(pins)


def strobes(seed):
    """Clocks made by logic, through global buffers or left to the tool: how they enter the clock network."""
    r = random.Random(seed * 104729)
    balls = list(BALLS)
    r.shuffle(balls)
    n, nin = r.choice((4, 8, 11, 14)), 12
    ad, di, outs = balls[:12], balls[12:12 + nin], balls[12 + nin:12 + nin + 70]
    body = []
    for c in range(n):
        picked = r.sample(range(12), r.choice((4, 8, 10)))
        t = " & ".join(("" if r.random() < .5 else "~") + "ad[%d]" % i for i in picked)
        buf = "EG_LOGIC_BUFG b%d(.i(w%d), .o(k%d));" % (c, c, c) if seed % 3 else "assign k%d = w%d;" % (c, c)
        body.append("wire w%d = %s; wire k%d; " % (c, t, c) + buf)
    for o in range(len(outs)):
        body.append("reg o%d, p%d; always @(posedge k%d) begin p%d <= di[%d]; o%d <= p%d ^ di[%d]; end "
                    "assign do_[%d] = o%d;"
                    % (o, o, o % n, o, r.randrange(nin), o, o, r.randrange(nin), o, o))
    ports = ["input [11:0] ad", "input [%d:0] di" % (nin - 1), "output [%d:0] do_" % (len(outs) - 1)]
    return module(ports, body), constraints(bus("ad", ad) + bus("di", di) + bus("do_", outs))


KINDS = dict(logic=logic, clocks=clocks, edges=edges, strobes=strobes)


def build(td, work, kind, seed):
    d = os.path.join(work, kind, "s%d" % seed)
    os.makedirs(d, exist_ok=True)
    if os.path.exists(os.path.join(d, "ok")):
        return seed, "kept", 0
    text, adc = KINDS[kind](seed)
    for name, t in (("top.v", text), ("top.adc", adc), ("b.tcl", TCL)):
        with open(os.path.join(d, name), "w") as f:
            f.write(t)
    start = time.time()
    with open(os.path.join(d, "out.txt"), "w") as log:
        try:
            rc = subprocess.run([td, "-b", "b.tcl", "-log", "build.log"], cwd=d, stdout=log, stderr=subprocess.STDOUT,
                                stdin=subprocess.DEVNULL, timeout=TIMEOUT).returncode
        except subprocess.TimeoutExpired:
            rc = "timeout"
    if rc == 0 and all(os.path.exists(os.path.join(d, x)) for x in ("bits.log", "phy.pnl", "x.bin")):
        with open(os.path.join(d, "ok"), "w") as f:
            f.write("1")
        return seed, "ok", round(time.time() - start)
    return seed, "FAILED (%s), see %s/out.txt" % (rc, d), round(time.time() - start)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("work")
    p.add_argument("kind", choices=KINDS)
    p.add_argument("first", type=int)
    p.add_argument("count", type=int)
    p.add_argument("--jobs", type=int, default=3)
    a = p.parse_args()
    td = os.path.join(os.environ.get("FREEHDS_TD_DIR", ""), "bin", "td.sh")
    if not os.path.exists(td):
        sys.exit("set FREEHDS_TD_DIR to the TD install")
    bad = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for s, state, took in ex.map(lambda s: build(td, a.work, a.kind, s), range(a.first, a.first + a.count)):
            print("%s s%d: %s, %d s" % (a.kind, s, state, took), flush=True)
            bad += state.startswith("FAILED")
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
