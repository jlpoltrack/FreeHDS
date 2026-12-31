"""Records for tb_fft, the levels fft_core.v and fft_level.v must give for them bit for bit, and how far those are from an
exact transform's. Standard library only.

    python3 gateware/sim/fft_model.py       # the accuracy, without a simulator
"""
import cmath
import math
import random

N = 16384
# fft_level.v's: 32 log2(1 + x / 32), at each step's middle
CURVE = (1, 2, 3, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 25, 26, 27, 28, 29, 29, 30, 31, 31)


# What 16 bits allow: rounding leaves about 1 LSB rms a bin (2 X, windowed: 1.2 of 2^14 or so), and among 8192 bins one is
# some 10 dB above that. A sine's bin ends at 2^13 to 2^14.5, noise's highest at 5,800 here.
# dB: a level from -30 dB up, the other bins' error rms and at most
SINE, NOISE = (0.15, -81, -70), (0.35, -71, -60)
QUANTUM = 10 ** (0.13 / 20) - 1          # a level's own step and its curve's, as part of the amplitude


def sine(bin_, amp, phase=0.3):
    return [amp * math.cos(2 * math.pi * bin_ * i / N + phase) for i in range(N)]


def records():
    """(name, values): 8-bit samples 64 a count as the capture stores them, but where the name says otherwise."""
    rnd = random.Random(1)
    codes = lambda v: [64 * max(-128, min(127, round(x))) for x in v]
    mix = [a + b + c for a, b, c in zip(sine(37.4, 60), sine(2500.7, 40), sine(8000.2, 5))]
    return [("off-bin sine", codes(sine(1234.5, 120))),
            ("on-bin sine, no window", codes(sine(1000, 120))),
            ("three sines", codes(mix)),
            ("two counts of noise", codes([rnd.gauss(0, 2) for _ in range(N)])),
            ("full-scale square, 16 bits", [32767 if math.sin(2 * math.pi * 3.0 * i / N + 0.01) >= 0 else -32768 for i in range(N)]),
            ("16-bit sine", [round(x) for x in sine(4321.3, 32700)]),
            ("DC at the rail", [-8192] * N),
            ("zero", [0] * N),
            ("-80 dB beside full scale, 16 bits", [round(a + b) for a, b in zip(sine(1500.2, 32000), sine(5000.4, 3.2))])]


def text(values):
    """A record as tb_fft reads it: a pair a line, the even value in the high half."""
    return "".join(f"{a & 0xFFFF:04x}{b & 0xFFFF:04x}\n" for a, b in zip(values[::2], values[1::2]))


def turns():
    """(cos, sin) of every 1/16384 turn, as fft_twiddle.v interpolates them."""
    table = [min(131071, round(131072 * math.sin(2 * math.pi * (8 * i + 4) / N))) for i in range(512)]
    line = lambda v, d: (((v >> 7) * 201 >> 9) * (d - 4) + 4) >> 3
    out = []
    for a in range(N):
        i, d = a >> 3 & 511, a & 7
        s, c = table[i], table[511 - i]
        s, c = s + line(c, d), c - line(s, d)
        out.append(((c, s), (-s, c), (-c, -s), (s, -c))[a >> 12])
    return out


def halved(x, by):
    """x / 2^by, a half to the even neighbour."""
    return x if by == 0 else (x >> by) + ((x & (1 << by) - 1) + (x >> by & 1) > 1 << by - 1)


def model(values, hann, turn):
    """The levels of one record, to the bit."""
    times = lambda re, im, t: ((re * t[0] + im * t[1] + 65536) >> 17, (im * t[0] - re * t[1] + 65536) >> 17)
    z = list(zip(values[::2], values[1::2]))
    expo, half = 0, N // 4
    while half:
        big = max(max(v, ~v) for pair in z for v in pair)
        by = 2 if big >= 1 << 14 else 1 if big >= 1 << 13 else 0
        expo += by
        for a in range(N // 2):
            if not a & half:
                (ar, ai), (br, bi) = z[a], z[a + half]
                z[a] = halved(ar + br, by), halved(ai + bi, by)
                z[a + half] = times(halved(ar - br, by), halved(ai - bi, by), turn[(a & half - 1) * (N // 2 // half)])
        half >>= 1
    order = [int(f"{k:013b}"[::-1], 2) for k in range(N // 2)]
    x = []
    for k in range(N // 2 + 1):
        (ar, ai), (br, bi) = z[order[k % (N // 2)]], z[order[-k % (N // 2)]]
        pr, pi = times(ai + bi, br - ar, turn[k])
        x.append((ar + br + pr, ai - bi + pi))
    levels = []
    for k in range(N // 2):
        before = x[k - 1] if k else (x[1][0], -x[1][1])
        y = [2 * x[k][j] - ((before[j] + x[k + 1][j]) if hann else 0) >> 2 for j in (0, 1)]
        power = sum(max(-1 << 17, min((1 << 17) - 1, v)) ** 2 for v in y)
        if power < 16:                      # under the rounding's noise: the leading one's search ends there
            power = 0
        else:
            e = power.bit_length() - 1
            f = (power << 5 >> e) - 32
            power = 32 * e + CURVE[f]
        levels.append(power + 64 * expo)
    return levels


def fft(x):
    n = len(x)
    if n == 1:
        return x
    e, o = fft(x[::2]), fft(x[1::2])
    t = [cmath.exp(-2j * cmath.pi * k / n) * o[k] for k in range(n // 2)]
    return [a + b for a, b in zip(e, t)] + [a - b for a, b in zip(e, t)]


def powers(values, hann):
    """|Y|^2 in fft_level's units: 2 X[k] - X[k-1] - X[k+1], or 2 X[k]; X is twice the transform over four (two bits
    dropped)."""
    x = fft([complex(v) for v in values])
    y = [2 * x[k] - ((x[k - 1] + x[k + 1]) if hann else 0) for k in range(N // 2)]
    return [abs(v / 2) ** 2 for v in y]


def report(levels):
    """(ok, text): each record's levels against the model's, bit for bit, and against the exact ones."""
    turn = turns()
    ok, text = len(levels) == len(records()) * N // 2, ""
    for r, (name, values) in enumerate(records()):
        got = levels[r * (N // 2):(r + 1) * (N // 2)]
        want = powers(values, r != 1)
        wrong = [k for k, (g, m) in enumerate(zip(got, model(values, r != 1, turn))) if g != m]
        if wrong:
            ok = False
            text += f"{name}: {len(wrong)} levels differ from the model's, the first in bin {wrong[0]} FAIL\n"
        top = max(want)
        if top == 0:
            bad = max(got) > 0
            text += f"{name}: highest level {max(got)}{' FAIL' if bad else ''}\n"
            ok &= not bad
            continue
        have = [2 ** (g / 32) if g else 0 for g in got]
        near = [abs(10 * math.log10(h / w)) if h else 99 for h, w in zip(have, want) if w >= top * 1e-3]
        # What the arithmetic adds: a bin's amplitude error past the level's own step, against the highest bin's amplitude
        err = [max(0, abs(math.sqrt(h) - math.sqrt(w)) - QUANTUM * math.sqrt(w)) / math.sqrt(top) for h, w in zip(have, want) if w < top * 1e-3]
        worst = 20 * math.log10(max(max(err), 1e-9))
        rms = 10 * math.log10(max(sum(e * e for e in err) / len(err), 1e-18))
        limits = NOISE if "noise" in name else SINE
        bad = any(v > limit for v, limit in zip((max(near), rms, worst), limits))
        ok &= not bad
        text += (f"{name}: peak bin {got.index(max(got))}, within {max(near):.2f} dB down to -30 dB ({len(near)} bins), below that "
                 f"off by {rms:.1f} dB rms, {worst:.1f} dB at most{' FAIL' if bad else ''}\n")
    return ok, text


if __name__ == "__main__":
    turn = turns()
    print(report([level for r, (_, values) in enumerate(records()) for level in model(values, r != 1, turn)])[1], end="")
