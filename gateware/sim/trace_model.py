"""The traces and graticule as stock draws them, for tb_trace: pictures from random records, written from the doc's
rules (docs/gateware-registers.md "Traces"), not from the RTL."""
import random

AW = 10                                 # tb_trace's record: 1,024 words
SIZE = 1 << AW
COLS = 300
BLACK, CH1, CH2, EDGE, DOT = range(5)


def make(count, seed):
    rnd, cases = random.Random(seed), []
    for i in range(count):
        one, hires = rnd.random() < 0.5, rnd.random() < 0.3
        kind = rnd.choice(("noise", "sine", "square", "flat", "rails"))
        rec = []
        for k in range(SIZE):
            def sample(ph):
                if kind == "noise":
                    return rnd.randint(-128, 127)
                if kind == "sine":
                    return int(110 * __import__("math").sin((k + ph) / 37.0)) + rnd.randint(-3, 3)
                if kind == "square":
                    return 80 if (k + ph) // 23 % 2 else -60
                if kind == "flat":
                    return rnd.choice((0, 5, -5))
                return rnd.choice((-128, 127, 100, -100, -99, 101))
            if hires:
                rec.append((sample(0) * 256 + rnd.randint(-128, 127)) & 0xFFFF)
            else:
                rec.append((sample(0) & 0xFF) | (sample(11) & 0xFF) << 8)
        cases.append(dict(one=one, hires=hires, src=rnd.randrange(2), first=rnd.randrange(SIZE),
                          start=rnd.randrange(SIZE), step=rnd.choice((0, 1, 1, 2, 3, 4, 7, rnd.randint(1, 40))),
                          show=rnd.choice((3, 3, 1, 2, 0)), grid=rnd.random() < 0.8, busy=rnd.random() < 0.5, rec=rec))
    return cases


def text(c):
    return (f"{int(c['one'])} {int(c['hires'])} {c['src']} {c['first']:x} {c['start']:x} {c['step']:x} {c['show']} "
            f"{int(c['grid'])} {int(c['busy'])} " + " ".join(f"{w:04x}" for w in c["rec"]))


def signed(b):
    return b - 256 if b & 0x80 else b


def columns(c):
    """Each column's span for A and B: (top row, bottom row) or None."""
    step = c["step"] or 1
    out, last = [], [None, None]
    for col in range(COLS):
        mn, mx, ls = [None, None], [None, None], [None, None]
        for k in range(col * step, (col + 1) * step):
            idx = c["start"] + k
            w = c["rec"][(c["first"] + idx) % SIZE]
            lo, hi = signed(w & 0xFF), signed(w >> 8)
            if c["hires"]:
                got = {c["src"] if c["one"] else idx & 1: [hi]}
            elif c["one"]:
                got = {c["src"]: [lo, hi]}
            else:
                got = {0: [lo], 1: [hi]}
            for ch, vals in got.items():
                mn[ch] = min(vals + ([mn[ch]] if mn[ch] is not None else []))
                mx[ch] = max(vals + ([mx[ch]] if mx[ch] is not None else []))
                ls[ch] = vals[-1]
        spans = []
        for ch in (0, 1):
            pts = ([mn[ch], mx[ch]] if mn[ch] is not None else []) + ([last[ch]] if last[ch] is not None else [])
            spans.append((row(max(pts)), row(min(pts))) if pts else None)
            if ls[ch] is not None:
                last[ch] = ls[ch]
        out.append(spans)
    return out


def row(s):
    return min(max(120 - s, 20), 219)


def picture(c):
    cols = columns(c)
    rows = []
    for y in range(240):
        line = []
        for x in range(320):
            inside = 11 <= x <= 310 and 20 <= y <= 219
            v = BLACK
            if c["grid"]:
                if ((x in (10, 311) and 19 <= y <= 220) or (y in (19, 220) and 10 <= x <= 311)):
                    v = EDGE
                elif inside and (((x - 11) % 25 == 0 and (y - 20) % 5 == 0) or
                                 ((y - 20) % 25 == 0 and (x - 11) % 5 == 0)):
                    v = DOT
            if inside:
                for ch, colour in ((1, CH2), (0, CH1)):        # CH1 over CH2
                    sp = cols[x - 11][ch]
                    if c["show"] >> ch & 1 and sp and sp[0] <= y <= sp[1]:
                        v = colour
            line.append(str(v))
        rows.append("".join(line))
    return rows
