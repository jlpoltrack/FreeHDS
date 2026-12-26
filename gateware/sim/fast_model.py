"""What a capture of eight samples a clock must give (docs/hds2202s.md): random settings and signals for tb_fast, and the
check of what came back, sample by sample at 1 GSa/s. The kinds that watch one sample in eight take acq_model.py's
trigger; the plain edge over all eight and every place among them are worked out here."""
import random

import acq_model as am
from acq_model import EDGE, FIRST, FORCE, NTH, ONE, PULSE, SIZE, TIMEOUT, TWO

FREE = 32               # words a fast record leaves free


def double(x):
    """rtl/hds2102/ls_double.v: between each two samples their mean, rounded down."""
    return [v for a, b in zip(x, x[1:] + x[-1:]) for v in (a, (a + b) >> 1)]


def make(count, seed, doubled=False):
    """doubled: the HDS2102's, four samples a clock with their means between, never at 1 GSa/s (docs/hds2102.md)."""
    rnd, cases = random.Random(seed), []
    for i in range(count):
        fast = rnd.choice((0, 1, 2, 2, 2) if doubled else (0, 1, 2, 3, 3))
        fmt, src = rnd.choice((TWO, ONE)), rnd.randrange(2)
        peak, div, extra = False, 1, 0
        limit = SIZE - FREE if fast else SIZE
        if fast == 0:
            peak = rnd.random() < 0.4
            div = rnd.choice((1, 1, 2, 3, 5, 9))
        total = rnd.choice((limit, limit, rnd.randint(2, limit), rnd.randint(1, 20)))
        pre = rnd.choice((0, total // 2, rnd.randint(0, total - 1), total - 1))
        post = total - pre
        delay = rnd.choice((0, 0, 0, rnd.randint(1, 40), rnd.randint(1, 500), pre, max(0, pre - 1)))
        if fmt == TWO and peak:
            pre, post, delay = pre & ~1, max(post & ~1, 2), delay & ~1
        bad = None
        if i % 40 == 39:                    # what it must refuse
            bad = rnd.randrange(6)
            if bad == 0:
                fast, post, peak, div = rnd.randint(1, 3), limit + 1 - pre + FREE, False, 1
            elif bad == 1:
                fast, div, peak = rnd.randint(1, 3), 2, False
            elif bad == 2:
                fast, peak, div, pre, post, delay = rnd.randint(1, 3), True, 1, 4, 4, 0
            elif bad < 5:
                extra = 1 << 5 if bad == 3 else 1 << 9  # high resolution, averaging: not in this image
            else:
                fmt = am.ILV
        kind = rnd.choice((EDGE, EDGE, EDGE, EDGE, PULSE, am.RUNT, am.WINDOW, am.SLOPE, TIMEOUT, NTH))
        clocks = 700 + (pre + post + delay + 60) * div * 2 // (1 << max(0, fast - 1))
        real = [signal(rnd, 4 * clocks) for _ in range(2)] if doubled else None
        lanes = [double(x) for x in real] if doubled else [signal(rnd, 8 * clocks) for _ in range(2)]
        tsrc = rnd.randrange(2)
        some = lanes[tsrc]
        level = rnd.choice((0, rnd.randint(-100, 100), rnd.choice(some), rnd.choice(some)))
        auto = rnd.random() < 0.3
        act, at = rnd.choice(((0, 0),) * 6 + ((1, rnd.randint(40, 400)), (2, rnd.randint(40, 400))))
        cases.append(dict(fmt=fmt, src=src, peak=peak, hires=False, extra=extra, roll=False, auto=auto, div=div, fast=fast,
                          eight=1 if fast == 0 else rnd.randrange(2), pre=pre, post=post, delay=delay,
                          wait=rnd.choice((0, 1, 50, 300)), edge=rnd.randrange(4), tsrc=tsrc, kind=kind,
                          ac=rnd.choice((0, 0, 0, 0, 3, 8)), level=level, level2=rnd.choice(some),
                          hyst=rnd.choice((0, 1, 5, 12, 40)), cond=rnd.randrange(4), t1=rnd.randint(0, 12),
                          t2=rnd.randint(0, 30), hold=rnd.choice((0, 0, 0, 1, 2, 9, 60)), count=rnd.choice((1, 2, 3)),
                          act=act, at=at, A=lanes[0], B=lanes[1], until=clocks, bad=bad, detail=True, real=real))
    return cases


def crossings(x, gap, level):
    """[(way, place)] of a plain edge over samples x: where the line between two of them crosses the level."""
    out, up, down = [], x[0] <= level - gap, x[0] >= level + gap
    for i in range(1, len(x)):
        v, p = x[i], x[i - 1]
        if (up and v >= level) or (down and v <= level):
            out.append((up, i - abs(v - level) / abs(v - p)))
        up, down = v <= level - gap or (up and v < level), v >= level + gap or (down and v > level)
    return out


def doubled_report(cases, lines):
    """(ok, text) of the HDS2102's: no record holds a mean but for peak detect's, whose extremes stay between its samples and
    the next, and the plain edge finds the same crossings in the doubled samples as in the samples alone, in the same places."""
    wrong = means = whole = 0
    for c, line in zip(cases, lines):
        got = line.split()[1:]
        if not int(got[0], 16) & 8 or c["bad"] is not None:
            continue
        there = [set(v & 255 for v in x) for x in c["real"]]
        lanes = ("low", "high") if c["fmt"] == TWO else (("low", "low"), ("high", "high"))[c["src"]]
        for w in got[7:]:
            for v, lane in ((int(w, 16) & 255, lanes[0]), (int(w, 16) >> 8, lanes[1])):
                if v not in there[lane == "high"]:
                    means += 1
                    wrong += not c["peak"]
        whole += 1
    found = missed = 0
    far = []
    for c in cases:
        x = c["real"][c["tsrc"]]
        gap = max(c["hyst"], 1)
        a, b = crossings(x, gap, c["level"]), crossings(double(x), gap, c["level"])
        found += len(a)
        missed += len(a) != len(b) or any(p[0] != q[0] for p, q in zip(a, b))
        far += [(abs(2 * p - q), abs(x[int(-(-p // 1))] - x[int(-(-p // 1)) - 1])) for (_, p), (_, q) in zip(a, b)]
    steep = [e for e, rise in far if rise >= 10]
    text = (f"doubled: {whole} records without a mean but {means} of peak detect's points, {wrong} elsewhere; {found} plain crossings, "
            f"{missed} signals with others than their samples alone; places off by at most {max(e for e, _ in far):.2f} ns, "
            f"{max(steep):.2f} where the signal moves 10 counts or more a sample, {sum(steep) / len(steep):.3f} on average there\n")
    return not wrong and not missed and found > 1000 and max(steep) < 0.2, text


def signal(rnd, n):
    """1 GSa/s samples: noise, sines and squares from 3 ns to microseconds long, spikes of 1 ns, a walk."""
    if rnd.random() < 0.15:                 # a run of steps, each many clocks long: for the kinds with times
        out, v = [], 0
        while len(out) < n:
            v = rnd.choice((-90, -30, 0, 30, 90))
            out += [v] * rnd.randint(1, 200)
        return out[:n]
    return am.signal(rnd, n, "nsqgw")


def text(c):
    mode = c["fmt"] | c["peak"] << 2 | c["src"] << 3 | c["auto"] << 4 | c["extra"]
    trg = c["edge"] | c["tsrc"] << 2 | c["kind"] << 4 | c["ac"] << 8
    head = (mode, c["div"], c["pre"], c["post"], c["wait"], trg, c["level"], c["hyst"], c["act"], c["at"], c["until"],
            c["level2"], c["cond"], c["t1"], c["t2"], c["hold"], c["count"], c["fast"] | c["eight"] << 2,
            c["delay"])
    rows = []
    for k in range(c["until"]):
        rows.append("".join(f"{v & 255:02x}" for lane in (c["B"], c["A"]) for v in reversed(lane[8 * k:8 * k + 8])))
    return " ".join(map(str, head)) + "\n" + " ".join(rows)


def back_of(x0, x1, level):
    """How far before sample x1 the line from x0 crossed, in 1/256 sample, as a long division gives it."""
    return 256 * abs(x1 - level) // abs(x1 - x0)


def triggers(c):
    """{clock: (sample, back)} of every trigger that counts; the sample's number at 1 GSa/s."""
    x = c["B"] if c["tsrc"] else c["A"]
    out = {}
    if c["kind"] == EDGE and c["ac"] == 0:
        gap, level = max(c["hyst"], 1), c["level"]
        up = down = False
        mark = None
        for i in range(FIRST + 1, c["until"]):
            hit = None
            for j in range(8 * i, 8 * i + 8):
                v = x[j]
                if ((up and v >= level and c["edge"] != 1) or (down and v <= level and c["edge"] != 0)) and hit is None:
                    hit = j
                up = v <= level - gap or (up and v < level)
                down = v >= level + gap or (down and v > level)
            if hit is not None and (mark is None or i - mark >= c["hold"]):
                mark = i
                out[i] = (hit, back_of(x[hit - 1], x[hit], level))
        return out
    slow = dict(c, a=c["A"][::8], b=c["B"][::8])
    for i, (at, v, prev) in am.crossings(slow).items():
        if at is None:
            out[i] = (8 * i, 0)
            continue
        level = at + x[8 * i] - v           # as the raw samples have it: AC coupling took a mean off
        for j in range(8 * i - 7, 8 * i + 1):
            if j == 8 * i or (x[j] <= level if v < prev else x[j] >= level):
                break
        # with AC coupling the mean may have moved past a sample, not the signal: no crossing to place
        crossed = x[j - 1] > level >= x[j] if v < prev else x[j - 1] < level <= x[j]
        out[i] = (j, back_of(x[j - 1], x[j], level) if crossed else None)
    return out


def towards_0(n, d):
    return n // d if n >= 0 else -(-n // d)


def check(c, line):
    """'' when the result is right, else what is wrong."""
    got = line.split()[1:]
    status, frac, sub1, sub0, place, count1, count0 = (int(x, 16) for x in got[:7])
    count = count1 << 16 | count0
    if c["bad"] is not None:
        return "" if status == 0x20 else f"not refused: status {status:x}"
    fast, two = c["fast"], c["fmt"] == TWO
    if fast:
        step = 8 >> fast                    # samples from a point to the next
        long = step if two else 2 * step    # and a word's
        per, clocks = 8 // long, 1
        armed = FIRST + -(-(c["pre"] + 8) // per)
    else:
        clocks, per = am.clocks_of(c)
        armed = FIRST + c["pre"] // per * clocks
    seen = triggers(c)
    real = min((i for i in seen if i >= armed), default=None)
    other = [armed + c["wait"] + 1] if c["auto"] else []
    if c["act"] == 1:
        other.append(max(armed, c["at"] + FORCE))
    at = min([i for i in (real, *other) if i is not None], default=None)
    if at is not None:
        phase = (at - FIRST) % clocks
        if fast:
            windows = c["delay"] // per - (-(c["post"] + per - 1 + c["delay"] % per) // per)
        else:
            windows = (c["delay"] + c["post"]) // per * clocks
        end = at - phase + windows
    if c["act"] == 2 and (at is None or end > c["at"] - 8):
        if at is not None and end < c["at"] + 8:
            return ""                       # done or stopped, within the command's own delay
        return "" if status & 0x0F == 0 else f"not stopped: status {status:x}"
    if at is not None and abs(end - c["until"]) < 32:
        return ""                           # the signal ended with the capture
    if at is None or end > c["until"]:
        if c["kind"] == TIMEOUT:
            return ""                       # the last sample, held, times out after the signal's end
        return "" if not status & 8 else f"a trigger from nothing: status {status:x}"
    want = 5 | 8 | (16 if at == real else 0)
    if status != want:
        return f"status {status:x}, expected {want:x} at {at}"
    j, back = seen[at] if at == real else (8 * at, 0)
    if back is None:                        # the bits are what they are
        return "" if c["ac"] else "no step at a crossing"
    words = c["pre"] + c["post"]
    if fast:
        first = j // long
        frac_want, sub_want = 256 * (j % long) - back, 0
        place_want = towards_0(frac_want, step)
        count_want = (at - FIRST + windows) * per
        first += c["delay"] - c["pre"]
        x = c["B"] if c["src"] else c["A"]
        if two:
            record = [(c["B"][k * long] & 255) << 8 | c["A"][k * long] & 255 for k in range(first, first + words)]
        else:
            record = [(x[k * long + step] & 255) << 8 | x[k * long] & 255 for k in range(first, first + words)]
    else:
        frac_want, sub_want = 256 * (j - 8 * at) - back, phase
        point = c["div"] * (2 if c["peak"] else 1)
        place_want = towards_0(2048 * phase + frac_want, 8 * point)
        count_want = (at - FIRST) // clocks * per + c["delay"] + c["post"]
        begin = at - phase + (c["delay"] - c["pre"]) // per * clocks
        record = [w for k in range(words // per) for w in slow_window(c, 8 * (begin + k * clocks), 8 * clocks)]
    if frac != frac_want & 0xFFFF:
        return f"fraction {frac:x}, expected {frac_want & 0xFFFF:x} (sample {j} back {back}, clock {at})"
    if (sub1 << 16 | sub0) != sub_want:
        return f"trigger {sub1 << 16 | sub0} clocks into its window, expected {sub_want}"
    if place & 0x7FF != place_want & 0x7FF or place >> 15 != (at == real):
        return f"place {place:x}, expected {place_want & 0x7FF:x}"
    if count != count_want:
        return f"{count} words written, expected {count_want}"
    read = [int(w, 16) if "x" not in w else -1 for w in got[7:]]
    if read != record:
        bad = [k for k, (g, w) in enumerate(zip(read, record)) if g != w]
        return f"{len(bad)} of {words} words wrong, the first at {bad[0] if bad else 'the end'}: {read[:4]} want {record[:4]}"
    return ""


def slow_window(c, start, n):
    """A window's words below 125 MSa/s: extremes over every sample of 1 GSa/s, else the clocks' first ones."""
    two, a, b = c["fmt"] == TWO, c["A"], c["B"]
    x = b if c["src"] and not two else a

    def word(high, low):
        return (high & 255) << 8 | low & 255
    if c["peak"]:
        if two:
            return [word(min(b[start:start + n]), min(a[start:start + n])),
                    word(max(b[start:start + n]), max(a[start:start + n]))]
        return [word(max(x[start:start + n]), min(x[start:start + n]))]
    return [word(b[start], a[start])] if two else [word(x[start + 8 * c["div"]], x[start])]


def report(cases, lines):
    wrong = [(i, why) for i, (c, line) in enumerate(zip(cases, lines)) if (why := check(c, line))]
    status = [int(line.split()[1], 16) for line in lines]
    done = [c for c, s in zip(cases, status) if s & 8]
    kinds = {"triggered": sum(s & 16 > 0 for s in status), "forced or timed": sum(s & 24 == 8 for s in status),
             "refused": sum(s & 32 > 0 for s in status), "stopped or waiting": sum(s & 40 == 0 for s in status)}
    rates = {r: sum(c["fast"] == r for c in done) for r in range(4)}
    text = ("fast captures: " + ", ".join(f"{n} {k}" for k, n in kinds.items()) + "; finished at DIV, 250, 500, 1000 MSa/s: "
            + ", ".join(map(str, rates.values())) + f"; {len(wrong)} wrong\n")
    for i, why in wrong[:10]:
        text += f"  {i}: {why}; {({k: v for k, v in cases[i].items() if k not in ('A', 'B', 'real')})}\n"
    if cases[0]["real"]:
        del rates[3]
        same, more = doubled_report(cases, lines)
        wrong, text = wrong or not same, text + more
    ok = len(lines) == len(cases) and not wrong and all(n > 3 for n in kinds.values()) and min(rates.values()) > 10
    return ok, text
