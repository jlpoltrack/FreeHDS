"""The FPGA's layer for tb_trace: pictures of random records and views, written from the doc's rules
(docs/gateware-registers.md "Traces"), not from the RTL. The graticule's rule fits stock's real screenshots."""
import math
import random

AW = 10                                 # tb_trace's record: 1,024 words
SIZE = 1 << AW
COLS = 300
BLACK, CH1, CH2, EDGE, DOT = range(5)
FORMATS = ("two", "one", "peak two", "peak one", "hires one", "hires two")


def make(count, seed):
    """First each format zoomed in, then out, inside the record from an odd point, both channels scaled; then any
    view. Case 12's pass ends unshown, as some later ones do."""
    rnd, cases = random.Random(seed), []
    for i in range(count):
        fmt = FORMATS[i % len(FORMATS)] if i < 2 * len(FORMATS) else rnd.choice(FORMATS)
        aimed = i < 2 * len(FORMATS)
        kind = ("noise", "sine")[i % 2] if aimed else rnd.choice(("noise", "sine", "square", "flat", "rails"))
        hires = fmt.startswith("hires")
        period = rnd.choice((7.0, 23.0, 61.0, 150.0))
        scale = rnd.choice((40, 256))
        rec = []
        for k in range(SIZE):
            def sample(ph):
                if kind == "noise":
                    return rnd.randint(-128, 127)
                if kind == "sine":
                    return int(110 * math.sin((k + ph) / period * 2 * math.pi)) + rnd.randint(-3, 3)
                if kind == "square":
                    return 80 if int((k + ph) / period) % 2 else -60
                if kind == "flat":
                    return rnd.choice((0, 5, -5))
                return rnd.choice((-128, 127, 100, -100, -99, 101))
            if hires:
                rec.append((sample(0) * scale + rnd.randint(-128, 127)) & 0xFFFF)
            else:
                rec.append((sample(0) & 0xFF) | (sample(11) & 0xFF) << 8)
        n_words = rnd.choice((SIZE, SIZE, rnd.randrange(2, SIZE + 1), rnd.randrange(2, 64)))
        if aimed:
            n_words = SIZE
        if fmt in ("peak two", "hires two"):
            n_words -= n_words % 2
        npts = points_in(fmt, n_words)
        zoom = ("in" if i < len(FORMATS) else "out") if aimed else rnd.choice(("in", "out", "one", "any"))
        step = {"in": rnd.randint(1, 255), "out": rnd.randint(257, 4 * 256), "one": rnd.choice((0, 256)),
                "any": rnd.randint(0, 65535)}[zoom]
        span = 300 * (step or 256)
        lim = max(0, npts * 256 - span)
        inside = rnd.randint(0, lim)
        if aimed and lim >= 512:                    # from an odd point: a two-point word's second sample first
            p = inside >> 8 | 1
            inside = (p if p * 256 + 255 <= lim else p - 2) * 256 + rnd.randrange(256)
        start = inside if aimed else rnd.choice((rnd.randint(-span, npts * 256), -256, rnd.randint(-2 ** 20, 2 ** 20),
                                                 inside))
        gains = [rnd.randint(64, 1024) if aimed else rnd.choice((256, 256, rnd.randint(0, 1024),
                                                                 rnd.randint(0, 65535))) for _ in (0, 1)]
        cancel = i == 12 or (i > 12 and not cases[-1]["cancel"] and rnd.random() < 0.15)
        pos = [rnd.randint(-40, 40) if aimed else rnd.choice((0, rnd.randint(-150, 150), rnd.randint(-32768, 32767)))
               for _ in (0, 1)]
        cases.append(dict(fmt=fmt, src=i // len(FORMATS) % 2 if aimed else rnd.randrange(2), first=rnd.randrange(SIZE),
                          len=n_words, start=start, step=step, gain_a=gains[0], gain_b=gains[1], pos_a=pos[0],
                          pos_b=pos[1], show=3 if aimed else rnd.choice((3, 3, 1, 2, 0)), grid=rnd.random() < 0.8,
                          busy=rnd.random() < 0.5, cancel=cancel, rec=rec))
    return cases


def points_in(fmt, n_words):
    return 2 * n_words if fmt == "one" else n_words // 2 if fmt in ("peak two", "hires two") else n_words


def text(c):
    one, hires, peak = c["fmt"] in ("one", "peak one", "hires one"), c["fmt"].startswith("hires"), "peak" in c["fmt"]
    return (f"{int(one)} {int(hires)} {int(peak)} {c['src']} {c['first']:x} {c['len']:x} {c['start'] & 0xFFFFFFFF:x} "
            f"{c['step']:x} {c['gain_a']:x} {c['gain_b']:x} {c['pos_a'] & 0xFFFF:x} {c['pos_b'] & 0xFFFF:x} "
            f"{c['show']} {int(c['grid'])} {int(c['busy'])} {int(c['cancel'])} "
            + " ".join(f"{w:04x}" for w in c["rec"]))


def s8(b):
    return (b - 256 if b & 0x80 else b) * 256


def s16(w):
    return w - 65536 if w & 0x8000 else w


def points(c):
    """Each point: {channel: (low, high)}, values 16 bits (an 8-bit sample on top)."""
    words = [c["rec"][(c["first"] + i) % SIZE] for i in range(c["len"])]
    fmt, out = c["fmt"], []
    if fmt == "two":
        out = [{0: (s8(w & 255),) * 2, 1: (s8(w >> 8),) * 2} for w in words]
    elif fmt == "one":
        for w in words:
            out += [{c["src"]: (s8(w & 255),) * 2}, {c["src"]: (s8(w >> 8),) * 2}]
    elif fmt == "peak one":                     # {max, min}
        out = [{c["src"]: (s8(w & 255), s8(w >> 8))} for w in words]
    elif fmt == "peak two":                     # {B min, A min}, {B max, A max}
        out = [{0: (s8(words[j] & 255), s8(words[j + 1] & 255)), 1: (s8(words[j] >> 8), s8(words[j + 1] >> 8))}
               for j in range(0, len(words) - 1, 2)]
    elif fmt == "hires one":
        out = [{c["src"]: (s16(w),) * 2} for w in words]
    else:                                       # hires two: A, B
        out = [{0: (s16(words[j]),) * 2, 1: (s16(words[j + 1]),) * 2} for j in range(0, len(words) - 1, 2)]
    return out


def at_edge(pts, e, ch):
    """The trace's value at position e (1/256 point): the point there, or between it and the next; None outside."""
    t, f = e >> 8, e & 255
    if not 0 <= t < len(pts) or ch not in pts[t]:
        return None
    if f == 0:
        return pts[t][ch]
    if t + 1 >= len(pts):
        return None
    a, b = pts[t][ch], pts[t + 1][ch]
    return tuple(a[i] + (b[i] - a[i]) * f // 256 for i in (0, 1))


def columns(c):
    """Each of the 300 entries (x 11-310): for A and B, (top row, bottom row) or None."""
    pts, step = points(c), c["step"] or 256
    rows = []                                   # each column's (top, bottom) or None, before the pen
    for col in range(COLS):
        e0, e1 = c["start"] + col * step, c["start"] + (col + 1) * step
        spans = []
        for ch, gain, pos in ((0, c["gain_a"], c["pos_a"]), (1, c["gain_b"], c["pos_b"])):
            vals = [v for v in (at_edge(pts, e0, ch), at_edge(pts, e1, ch)) if v is not None]
            vals += [pts[k][ch] for k in range(max(0, (e0 >> 8) + 1), min(len(pts), (e1 >> 8) + 1)) if ch in pts[k]]
            if not vals:
                spans.append(None)
                continue
            lo, hi = min(v[0] for v in vals), max(v[1] for v in vals)
            spans.append((119 - pos - hi * gain // 65536, 119 - pos - lo * gain // 65536))
        rows.append(spans)
    out = []
    for i in range(COLS):                       # the pen: columns i - 2 to i, a row wider each way, clipped
        ent = []
        for ch in (0, 1):
            got = [rows[j][ch] for j in (i - 2, i - 1, i) if j >= 0 and rows[j][ch] is not None]
            ent.append((clip(min(g[0] for g in got) - 1), clip(max(g[1] for g in got) + 1)) if got else None)
        out.append(ent)
    return out


def clip(r):
    return min(max(r, 20), 219)


def grat(x, y):
    """EDGE for the border and the ticks inside it, DOT for the dots and centre axes, BLACK elsewhere."""
    if (x in (10, 311) and 19 <= y <= 220) or (y in (19, 220) and 10 <= x <= 311):
        return EDGE
    if not (11 <= x <= 310 and 20 <= y <= 219):
        return BLACK
    m5x, m5y = (x - 10) % 5 == 0, (y - 19) % 5 == 0
    if (y in (20, 21, 218, 219) and m5x and x != 310) or (x in (11, 12, 309, 310) and m5y and y != 219):
        return EDGE
    if x == 310 or y == 219:
        return BLACK
    if (((x - 10) % 25 == 0 or 159 <= x <= 161) and m5y) or (((y - 19) % 25 == 0 or 118 <= y <= 120) and m5x):
        return DOT
    return BLACK


def pictures(cases):
    """A cancelled pass leaves the last drawn columns, with this case's channels and graticule."""
    out, last = [], [[None, None]] * COLS
    for c in cases:
        if not c["cancel"]:
            last = columns(c)
        out.append(picture(c, last))
    return out


def picture(c, cols):
    rows = []
    for y in range(240):
        line = []
        for x in range(320):
            v = grat(x, y) if c["grid"] else BLACK
            if 11 <= x <= 310 and 20 <= y <= 219:
                for ch, colour in ((1, CH2), (0, CH1)):        # CH1 over CH2
                    sp = cols[x - 11][ch]
                    if c["show"] >> ch & 1 and sp and sp[0] <= y <= sp[1]:
                        v = colour
            line.append(str(v))
        rows.append("".join(line))
    return rows
