"""What the capture (rtl/acquire.v, trigger.v) must give, written from docs/gateware-registers.md and not from the Verilog:
random settings and signals for tb_acq, and the check of what came back. Exact to the clock and the bit."""
import math
import random

SIZE = 256              # words, as tb_acq's record
TWO, ONE, ILV = 0, 1, 2
RISE, FALL = 0, 1
FIRST = 8               # the signal's sample that opens the first window (fitted: no other number passes)
FORCE = -2              # clocks from a force command to the trigger it makes (fitted)


def signal(rnd, n):
    """One lane: noise, a noisy sine, steps, or a quiet line with single-sample spikes."""
    kind = rnd.choice("nsqgw")
    amp, mid, per = rnd.uniform(5, 140), rnd.uniform(-40, 40), rnd.uniform(5, 900)
    out, walk = [], 0
    for i in range(n):
        if kind == "n":
            v = rnd.randint(-128, 127)
        elif kind == "s":
            v = mid + amp * math.sin(2 * math.pi * i / per) + rnd.gauss(0, 2)
        elif kind == "q":
            v = mid + (amp if int(i / per) % 2 else -amp)
        elif kind == "g":
            v = mid + (rnd.choice((-amp, amp)) if rnd.random() < 0.01 else 0)
        else:
            walk = max(-128, min(127, walk + rnd.randint(-6, 6)))
            v = walk
        out.append(max(-128, min(127, round(v))))
    return out


def make(count, seed):
    rnd, cases = random.Random(seed), []
    for i in range(count):
        fmt, peak = rnd.choice((TWO, ONE, ILV)), rnd.random() < 0.4
        div = rnd.choice((1, 1, 2, 3, 4, 7, 10))
        total = rnd.choice((SIZE, SIZE, rnd.randint(2, SIZE), 2))
        pre = rnd.choice((0, total // 2, rnd.randint(0, total - 1), total - 1))
        post = total - pre
        if fmt == TWO and peak:
            pre, post = pre & ~1, max(post & ~1, 2)
        if i % 25 == 24:                    # settings it must refuse
            what = rnd.randrange(5)
            if what == 0:
                post = SIZE - pre + 1 + (pre & 1)
            elif what == 1:
                post = 0
            elif what == 2:
                div = 0
            else:
                fmt, peak, pre, post = TWO, True, 4 - what % 2, 5 + what % 2
        auto = rnd.random() < 0.4
        wait = rnd.choice((0, 1, 50, 700))
        act, at = rnd.choice(((0, 0),) * 4 + ((3, 0),) * 2 + ((1, rnd.randint(20, 1500)), (2, rnd.randint(20, 900))))
        n = 24 + (pre + post) * max(div, 1) * 2 + 1500
        if fmt == ILV:
            both = signal(rnd, 2 * n)
            a, b = both[0::2], both[1::2]
        else:
            a, b = signal(rnd, n), signal(rnd, n)
        level = rnd.choice((0, rnd.randint(-128, 127), rnd.choice(a)))
        cases.append(dict(fmt=fmt, peak=peak, src=rnd.randrange(2), auto=auto, div=div, pre=pre, post=post, wait=wait,
                          edge=rnd.randrange(4), tsrc=rnd.randrange(2), level=level,
                          hyst=rnd.choice((0, 1, 5, 12, 60, 255)), act=act, at=at, a=a, b=b))
    return cases


def text(c):
    mode = c["fmt"] | c["peak"] << 2 | c["src"] << 3 | c["auto"] << 4
    head = (mode, c["div"], c["pre"], c["post"], c["wait"], c["edge"] | c["tsrc"] << 2, c["level"], c["hyst"], c["act"],
            c["at"], len(c["a"]))
    return " ".join(map(str, head)) + "\n" + " ".join(f"{(b & 255) << 8 | a & 255:04x}" for a, b in zip(c["a"], c["b"]))


def crossings(c):
    """(clock, lane, how far back in 1/256 sample) of every crossing that counts, from the first window on."""
    if c["fmt"] == ILV:
        seq = [(i, lane, v) for i in range(FIRST, len(c["a"])) for lane, v in ((0, c["a"][i]), (1, c["b"][i]))]
    else:
        lane = c["b"] if c["tsrc"] else c["a"]
        seq = [(i, 0, lane[i]) for i in range(FIRST, len(lane))]
    level, hyst = c["level"], max(c["hyst"], 1)
    up = down = False
    seen, prev = {}, None
    for i, lane, v in seq:
        if i > FIRST:                       # the first window's first clock does not count yet
            hit = (c["edge"] != FALL and up and v >= level) or (c["edge"] != RISE and down and v <= level)
            if hit and i not in seen:
                seen[i] = (lane, 256 * abs(v - level) // abs(v - prev))
            up = v <= level - hyst or (up and v < level)
            down = v >= level + hyst or (down and v > level)
        prev = v
    return seen


def refused(c):
    return (c["pre"] + c["post"] > SIZE or c["post"] == 0 or c["div"] == 0 or
            (c["fmt"] == TWO and c["peak"] and (c["pre"] | c["post"]) & 1))


def window(c, start, clocks):
    """The words of the window opening at sample start."""
    a, b = c["a"], c["b"]
    x = b if c["fmt"] == ONE and c["src"] else a

    def word(high, low):
        return (high & 255) << 8 | low & 255
    if c["peak"]:
        cut = slice(start, start + clocks)
        if c["fmt"] == TWO:
            return [word(min(b[cut]), min(a[cut])), word(max(b[cut]), max(a[cut]))]
        both = x[cut] + (b[cut] if c["fmt"] == ILV else [])
        return [word(max(both), min(both))]
    if c["fmt"] == TWO or (c["fmt"] == ILV and c["div"] == 1):
        return [word(b[start], a[start])]
    return [word(x[start + c["div"]], x[start])]


def check(c, line):
    """'' when the result is right, else what is wrong."""
    got = line.split()[1:]
    status, frac, sub1, sub0 = (int(x, 16) for x in got[:4])
    if refused(c):
        return "" if status == 0x20 else f"not refused: status {status:x}"
    per = 2 if c["fmt"] == TWO and c["peak"] else 1
    clocks = c["div"] * (2 if c["peak"] or c["fmt"] == ONE or (c["fmt"] == ILV and c["div"] > 1) else 1)
    armed = FIRST + c["pre"] // per * clocks
    seen = crossings(c)
    real = min((i for i in seen if i >= armed), default=None)
    other = [armed + c["wait"] + 1] if c["auto"] else []
    if c["act"] == 1:
        other.append(max(armed, c["at"] + FORCE))
    at = min([i for i in (real, *other) if i is not None], default=None)
    end = None if at is None else at - (at - FIRST) % clocks + c["post"] // per * clocks
    if c["act"] == 2 and (end is None or end > c["at"] - 8):
        if end is not None and end < c["at"] + 8:
            return ""                       # done or stopped, within the command's own delay
        return "" if status & 0x0F == 0 else f"not stopped: status {status:x}"
    if at is not None and abs(end - len(c["a"])) < 16:
        return ""                           # the signal ended with the capture
    if at is None or end > len(c["a"]):
        return "" if not status & 8 else f"a trigger from nothing: status {status:x}"
    want = 5 | 8 | (16 if at == real else 0)
    if status != want:
        return f"status {status:x}, expected {want:x}"
    if (sub1 << 16 | sub0) != (at - FIRST) % clocks:
        return f"trigger {sub1 << 16 | sub0} clocks into its window, expected {(at - FIRST) % clocks}"
    lane, back = seen[at] if at == real else (0, 0)
    if frac != lane << 8 | back:
        return f"fraction {frac:x}, expected {lane << 8 | back:x}"
    begin = at - (at - FIRST) % clocks - c["pre"] // per * clocks
    words = [w for k in range((c["pre"] + c["post"]) // per) for w in window(c, begin + k * clocks, clocks)]
    read = [int(x, 16) if "x" not in x else -1 for x in got[4:-1]]
    if read != words:
        bad = [k for k, (g, w) in enumerate(zip(read, words)) if g != w]
        return f"{len(bad)} of {len(words)} words wrong, the first at {bad[0] if bad else 'the end'}"
    if int(got[-1], 16) != (c["pre"] + c["post"]) % SIZE:
        return f"position {got[-1]} after the last read"
    return ""
