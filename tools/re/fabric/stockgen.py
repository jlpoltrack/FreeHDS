#!/usr/bin/env python3
"""The generator of an Owon image, run from its traced logic and compared with our model (gateware/sim/gen_model.py).

    python3 tools/re/fabric/stockgen.py IMAGE MAP

Runs the phase, square, table-load and write logic on the generator's clock with bus writes as gen.c makes them. The
block RAMs and the multiplier at x16y0 are outside the map: the table is played as written and the product worked out
here, both stated where used. Places are V6.1.0's (checked as found); only numbers come out. docs/gateware-tracing.md
"""
import collections
import itertools
import os
import random
import sys

import trace
from sim import Sim
from stocknums import Stock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../gateware/sim"))
import gen_model  # noqa: E402

SQ = gen_model.SQUARE_STEP
CLK = "gclk13"                                       # the generator's 125 MHz clock in V6.1.0
STROBE = {"gclk2": 0x84, "gclk8": 0x88, "gclk7": 0x89, "gclk6": 0x8A}   # global write strobes, order found by holds
SEL = {"force": ("cell", 33, 13, 0, "q", 1), "level": ("cell", 31, 5, 0, "q", 1), "bank": ("cell", 39, 14, 0, "q", 0)}
LOAD = ("cell", 36, 14, 0, "q", 0)                   # table load mode: the RAM address is the write counter
ENGINE1 = ("cell", 39, 8, 3, "f", 0)                 # decode of 8B that picks the square's accumulator
SAMPLE_RESET = ("cell", 39, 4, 3, "f", 1)


def runs(seq):
    return [(v, len(list(g))) for v, g in itertools.groupby(seq)]


class Gen:
    """The traced generator: the 14 sample registers into the multiplier and every register on its clock behind."""

    def __init__(self, k):
        self.k, self.n, self.t = k, k.n, k.t
        if any(len(k.strobes.get(c, ())) != (14 if i == 0x84 else 16) for c, i in STROBE.items()):
            raise SystemExit("the generator's write strobes aren't V6.1.0's, whose places this tool has: not compared")
        n = self.n
        # The multiplier at x16y0 is unmapped: its pins are those of dsp[0] at x16y27, 27 rows down
        self.a = [n.src(*self.shift(n.into[16, 27, "dsp[0].a[%d]" % i])) for i in range(14)]
        self.b = [n.src(*self.shift(n.into[16, 27, "dsp[0].b[%d]" % i])) for i in range(16)]
        if self.a[13][0] == "none":                  # a pattern our designs never set: the one sample bit left over
            mine = {n.inputs(n.inputs(g)[1]["d"])[1]["d"] for g in self.a[:13]}
            by_d = {n.inputs(g)[1]["d"]: g for g in self.on_clock()}
            users = [g for g in self.slot_users(SEL["force"]) if g in by_d and g not in mine]
            if len(users) != 1:
                raise SystemExit("the generator isn't placed as in V6.1.0, which this tool's places are: not compared")
            self.a[13] = by_d[by_d[users[0]]]
            print("multiplier: a13's wire has a switch pattern the map lacks; the sample bit left over is %s, "
                  "two registers on" % self.nm(users[0]))
        self.groups = collections.defaultdict(dict)
        for g in self.on_clock(any_clock=True):
            r = n.inputs(g)[1]
            b = self.t.ball(r["d"])
            if b in trace.DATA and r["clk"][0] == "clock" and r["clk"][1] in STROBE:
                self.groups[r["clk"][1]][trace.DATA.index(b)] = g
        assert len(self.groups["gclk2"]) == 14 and all(len(self.groups[c]) == 16 for c in STROBE if c != "gclk2")
        outs = self.a[:13] + [self.a[13]] + list(SEL.values()) + [LOAD]
        self.s = Sim(n, outs + self.counter())
        assert self.s.clock == ("clock", CLK) and not self.s.falling
        known = set(k.reg.values()) | {g for v in self.groups.values() for g in v.values()}
        odd = [g for g in self.s.foreign if g not in known]
        self.nwe = next(g for g in odd if self.t.ball(n.inputs(g)[1]["clk"]) == "D16")
        self.f84 = next(g for g in odd if n.inputs(g)[1]["clk"][1:2] == ("gclk2",))
        assert len(odd) == 2
        self.ball = {}
        for g in self.s.regs:
            for q in ("d", "ce", "sr"):
                for c in n.cone(self.s.regs[g][0][q])[0]:
                    if c[0] == "block" and self.t.ball(c):
                        self.ball[self.t.ball(c)] = c
        self.watch, self.rows = [], []
        self.idle()

    @staticmethod
    def shift(w):
        return w[0], w[1] - 27, w[2]

    def nm(self, g):
        return "x%dy%d_%d%s%d" % g[1:] if g[0] == "cell" else self.t.name(g, False)

    def on_clock(self, any_clock=False):
        for x, y, k in self.t.slices():
            for i in (0, 1):
                g = ("cell", x, y, k, "q", i)
                c = self.n.inputs(g)[1]["clk"]
                if any_clock or c[:2] == ("clock", CLK):
                    yield g

    def slot_users(self, g):
        out = []
        for x, y, k in self.t.slices():
            for o, i in itertools.product(("f", "fx"), (0, 1)):
                c = ("cell", x, y, k, o, i)
                kind, ins = self.n.inputs(c)
                if kind == "lut" and g in ins.values() and any(v[0] == "block?" for v in ins.values()):
                    out.append(c)
        return sorted(set(out))

    def counter(self):
        """The table's write counter: the registers 83 clears."""
        out = []
        for g in self.on_clock():
            if self.t.name(self.n.inputs(g)[1]["sr"], False) == "write 83":
                out.append(g)
        return out

    # ---- the bus, as stocknums drives it, with the two write flags the simulator can't clock ----

    def idle(self):
        s = self.s
        s.inputs[self.ball["D14"]] = s.inputs[self.ball["D16"]] = 1
        for b in self.t.order:
            s.inputs[self.ball[b]] = 0

    def step(self):
        s = self.s
        for f in (self.nwe, self.f84):
            if s.value(self.n.inputs(f)[1]["sr"]):
                s.inputs[f] = 0
        if self.watch:
            self.rows.append([s.value(g) for g in self.watch])
        s.step()

    def write(self, index, v, low=3, gap=6):
        """NE and NWE low for `low` clocks; registers take the data as the write ends."""
        s = self.s
        for b, at in self.t.order.items():
            s.inputs[self.ball[b]] = index >> at & 1
        s.inputs[self.ball["D14"]] = s.inputs[self.ball["D16"]] = 0
        s.inputs[self.nwe] = 1
        for _ in range(low):
            self.step()
        if any(i == index for i, _ in self.k.reg):
            self.k.write(s, index, v)
        for c, i in STROBE.items():
            if i == index:
                for b, g in self.groups[c].items():
                    s.inputs[g] = v >> b & 1
        if index == 0x84:
            s.inputs[self.f84] = 1
        self.idle()
        for _ in range(gap):
            self.step()

    def w48(self, base, v):
        for j in range(3):
            self.write(base + j, v >> 16 * j & 0xFFFF)

    def vec(self, regs):
        return sum(self.s.value(g) << i for i, g in enumerate(regs))


def find_phases(gen):
    """The 48-bit accumulators: registers matching bit i of (c - c0) x step, c counted from the write to 82."""
    step = SQ + 0x123456780
    gen.write(0x8B, 0)
    gen.write(0x80, step & 0xFFFF)
    gen.write(0x81, step >> 16 & 0xFFFF)
    gen.watch, gen.rows = list(gen.s.slot), []
    gen.write(0x82, step >> 32)
    for _ in range(300):
        gen.step()
    rows, regs = gen.rows, gen.watch
    gen.watch = []
    found = collections.defaultdict(dict)
    for j, g in enumerate(regs):
        col = [r[j] for r in rows]
        if len(set(col[40:])) < 2:
            continue
        for c0, i in itertools.product(range(12), range(48)):
            if all(col[c] == ((c - c0) * step >> i & 1) for c in range(40, len(rows))):
                found[c0][i] = g
    full = {c0: m for c0, m in found.items() if len(m) >= 40}
    return [full[c0] for c0 in sorted(full)], sorted(full)


def multiplier(k, gen):
    print("multiplier (x16y0, unmapped): A = sample bits 0-13, B = 5B bits %s" % " ".join(
        str(int(gen.t.name(g, False)[4:])) if gen.t.name(g, False).startswith("5B.D") else "open" for g in gen.b))
    n = k.n
    sums, carry = [], []
    for ball in "A10 B10 A9 C9 A8 B8 A7 C7 A6 B6 A5 B5 A4 C4".split():
        g = n.inputs(n.inputs(k.pin(ball))[1]["d"])[1]["d"]
        sums.append(g)
        carry.append(sorted(c[3] if c[0] == "block" else "x16y%d %s" % (c[2], c[3])
                            for c in n.inputs(g)[1].values() if c[0] in ("block", "block?")))
    print("   DAC bit 0 adds %s; bit 13 adds %s" % (carry[0], carry[-1]))
    dsp2 = [n.src(*n.into[16, 18, "dsp[2].b[%d]" % i]) for i in range(13)]
    s = Sim(n, dsp2)
    bad = 0
    for v in list(range(0xFFE0, 0x10000)) + [random.Random(1).randrange(65536) for _ in range(300)]:
        k.write(s, 0x5B, v)
        for _ in range(3):
            s.step()
        bad += sum(s.value(g) << i for i, g in enumerate(dsp2)) != (0xFFFE - v & 0xFFFF) >> 3
    a0 = n.root(*n.into[16, 18, "dsp[2].a[0]"])
    print("   dsp[2] at x16y18 (output register): B = ((FFFE - 5B) mod 65536) >> 3, %d of 332 values wrong; "
          "A = 1 (a0 %s, a1-a17 gnd)" % (bad, " ".join(map(str, a0))))
    worst = collections.Counter()
    for amp in gen_model.AMPS + [0xFFFF, 0x8000, 7, 0]:
        g = gen_model.Gen()
        g.unlocked, g.open, g.on, g.amp, g.table = True, 8, 1, amp, list(range(0, 16384, 2))
        for smp in range(0, 16384, 3):
            g.table[0] = smp
            worst[stock_code(smp, amp) - g.code(0)] += 1
    # Only the offset term above is run; the multiplier is outside the map, so its product's bits are assumed
    print("   assumed (multiplier unmapped): DAC = (sample x 5B)[29:16] + B above, mod 2^14; minus our model's"
          " code over %d levels x 5462 samples: %s" % (len(gen_model.AMPS) + 4, dict(sorted(worst.items()))))


def stock_code(smp, amp):
    return ((smp * amp >> 16) + ((0xFFFE - amp & 0xFFFF) >> 3)) & 0x3FFF


def decodes(k, gen):
    n, t = k.n, gen.t
    hits = []
    for e in range(16):
        env = {k.reg[0x8B, "D%d" % b]: e >> b & 1 for b in range(4)}
        hits.append((e, n.value(ENGINE1, env, {}), n.value(SAMPLE_RESET, env, {})))
    print("8B: square's accumulator chosen at %s; sample forced to 0 at %s; 8C-8F decoded: %s" % (
        [e for e, a, _ in hits if a], [e for e, _, b in hits if b],
        sorted("%02X" % i for i, _ in k.reg if 0x8C <= i <= 0x8F) or "none"))
    r = t.reads()
    print("reads answered among 5B, 80-90: %s" % (sorted("%02X" % i for i in (r[1] if r else ()) if i == 0x5B or
                                                         0x80 <= i <= 0x90) or "none"))
    print("90 in the phase logic: %s; 90 resets the DAC's registers: %s" % (
        k.reg[0x90, "D0"] in gen.s.foreign,
        all(n.inputs(n.inputs(k.pin(b))[1]["d"])[1]["sr"] == k.reg[0x90, "D0"] or
            n.inputs(k.pin(b))[1]["sr"] == k.reg[0x90, "D0"] for b in ("A10", "C4"))))


def square(gen, p38, ce38, hi, lo, clocks):
    gen.write(0x8B, 1)
    gen.w48(0x85, hi)
    gen.w48(0x88, lo)
    gen.w48(0x80, SQ)
    seq = []
    for _ in range(clocks):
        seq.append((gen.vec([p38.get(i, ("const", 0)) for i in range(48)]), gen.s.value(ce38),
                    gen.s.value(SEL["force"]), gen.s.value(SEL["level"])))
        gen.step()
    return seq


def model_square(hi, lo, clocks):
    g = gen_model.Gen()
    g.unlocked, g.open, g.on, g.engine, g.step, g.half_hi, g.half_lo = True, 8, 1, 1, SQ, hi, lo
    p, hold, out = 0, lo, []
    for _ in range(clocks):
        out.append(p)
        p, hold = g.next(p, hold)
    return out


def period_codes(phases, table):
    """Table codes of one whole period, from the second fall of bit 47 on."""
    top = [p >> 47 for p in phases]
    falls = [c for c in range(1, len(top)) if top[c - 1] and not top[c]]
    a, b = falls[1], falls[2]
    return [table[p >> 35] for p in phases[a:b]], phases[a:b]


def stops(seq):
    """(table index, clocks) of every stop: a run of the enable low."""
    out, c = [], 0
    for v, cnt in runs(x[1] for x in seq):
        if not v:
            out.append((seq[c][0] >> 35, cnt))
        c += cnt
    return out[1:-1]


def square_report(gen, p38, ce38):
    table = gen_model.square_table()
    for hi, lo in ((100, 100), (37, 5), (0x267, 0x267), (0, 0)):
        n_ = 4 * (hi + lo + 20) + 400
        seq = square(gen, p38, ce38, hi, lo, n_)
        top = runs(p >> 47 for p, *_ in seq)[1:-1]
        mine, mp = period_codes(model_square(hi, lo, n_), table)
        theirs, _ = period_codes([p for p, *_ in seq], table)
        print("square HIGH=%d LOW=%d: stock stops (table index, clocks) %s; bit 47 (level, clocks) %s" % (
            hi, lo, stops(seq)[:2], top[:2]))
        print("   model stops (table index, clocks) %s" % [(p >> 35, c) for p, c in runs(mp) if c > 1][:2])
        print("   forced flats (force, level, clocks) %s" % runs((f, lvl) for _, _, f, lvl in seq)[1:5])
        print("   one period, (code, clocks): stock %s" % runs(theirs))
        print("                               model %s" % runs(mine))


def dds_report(gen, p33):
    """80 written alone while the DDS runs: whether the step changes before 82."""
    gen.write(0x8B, 0)
    gen.w48(0x80, 0x10000)
    gen.write(0x80, 0x0100)
    b = []
    for _ in range(4):
        b.append(gen.vec([p33.get(i, ("const", 0)) for i in range(48)]))
        gen.step()
    print("DDS: 80 = 0100 written alone after a step of 10000: the phase then moves by %s a clock (bits 0-1 unread)"
          % sorted("%X" % ((y - x) % (1 << 48)) for x, y in zip(b, b[1:])))


def load_report(gen):
    regs = gen.counter()
    seen, vals = [], []
    gen.write(0x83, 0)
    seen.append(("83 = 0", 0, gen.s.value(LOAD), gen.s.value(SEL["bank"])))
    for i in range(8193):
        vals.append([gen.s.value(g) for g in regs])
        gen.write(0x84, i & 0x3FFF, gap=3)
        if i in (0, 1, 8190, 8191, 8192):
            for _ in range(8):                       # past the 84 flag's synchroniser
                gen.step()
            seen.append(("%d writes of 84" % (i + 1), i + 1, gen.s.value(LOAD), gen.s.value(SEL["bank"])))
    vals.append([gen.s.value(g) for g in regs])
    order = {}
    for j in range(len(regs)):
        for b in range(13):
            if all(v[j] == (c >> b & 1) for c, v in enumerate(vals[:8192])):
                order[b] = j
    count = [sum(v[order[b]] << b for b in order) for v in vals]
    gen.write(0x83, 1)
    seen.append(("83 = 1", None, gen.s.value(LOAD), gen.s.value(SEL["bank"])))
    print("table load: the write counter (%d bits, bit order found) reads its write count up to %d writes; "
          "after 8192 writes it reads %d" % (len(order), max(c for c in range(8192) if count[c] == c), count[8192]))
    print("   (when, writes, load mode, RAM bank select): %s" % seen)


def staging(gen, p38, ce38):
    """A write to 85 alone while the square runs: whether a hold takes it before 87."""
    square(gen, p38, ce38, 100, 100, 600)
    gen.write(0x85, 20)
    later = []
    for _ in range(1200):
        later.append(gen.s.value(ce38))
        gen.step()
    print("85 = 20 written alone mid-run: holds after it %s" % [c for v, c in runs(later)[1:-1] if not v][:4])


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    k = Stock(*sys.argv[1:])
    gen = Gen(k)
    multiplier(k, gen)
    decodes(k, gen)
    (p38, p33), starts = find_phases(gen)
    ce38 = k.n.inputs(p38[min(p38)])[1]["ce"]
    print("accumulators: %d and %d bits found, starting %d and %d clocks after a write to 82 begins (reset by its "
          "decode); the first stops in engine 1" % (len(p38), len(p33), starts[0], starts[1]))
    square_report(gen, p38, ce38)
    staging(gen, p38, ce38)
    dds_report(gen, p33)
    load_report(gen)


if __name__ == "__main__":
    main()
