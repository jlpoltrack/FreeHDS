#!/usr/bin/env python3
"""Bench check of the fine time and V/div experiment (docs/fine-scale.md): needs a -DFINE_TEST=ON build on the scope and
Gen Out cabled to CH1, nothing else connected.

    fine_check.py time [--at 300ns 3us ...]   # fine timebases: the sine's period on screen, the record's rate, the trigger
    fine_check.py interp [--factors 3 4 6 7 8]  # interpolation factors stock never uses (under 100 ns/div)
    fine_check.py gain                        # the FPGA's display gain while running
    fine_check.py trim [--half both|59|5a]    # the ADC halves' gain trims far from the factory values
    fine_check.py selftest                    # the analysis on synthetic data, no scope

Results go to out/fine/<command>-<time>.json (gain: screenshots too). :DEBug:FINE:OFF, the scope's settings and the
generator are put back at the end, also after an error or Ctrl-C. Run in this repo's .venv, over USB.
"""
import argparse
import json
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
OUT = HERE.parent / "out" / "fine"
KEYS = ("TIM:SCAL", "TIM:OFFS", "CHAN1:PROB", "CHAN1:SCAL", "CHAN1:OFFS", "CHAN1:COUP", "CHAN2:DISP", "TRIG:EDGE:SOUR",
        "TRIG:EDGE:SLOP", "TRIG:EDGE:LEV", "TRIG:SWE", "SOUR:FUNC", "SOUR:FREQ", "SOUR:VOLT", "SOUR:VOLT:OFFS",
        "OUTP:LOAD", "OUTP")
VDIV = 0.2  # V/div for every test: one relay position throughout
TIMES = ["300ns", "700ns", "1.3us", "2.2us", "3us", "3.6us", "7us", "13us", "33us", "70us", "130us", "1.3ms", "7ms"]
LIST_TIMES = ["200ns", "1us", "5us", "100us", "1ms"]  # stock's own steps through the same analysis, for comparison
CLIP = 118
TRIM_STEPS = [4, 8, 16, 32, 48, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 480, 512, 576, 640, 704,
              768, 832, 896]


# --- analysis (selftest covers it) ---------------------------------------------------------------------------

def sine_at(y, f):
    """Least squares y = a sin + b cos + c at f cycles a point: (amplitude, phase, offset, residual RMS)."""
    w = 2 * np.pi * f * np.arange(len(y))
    m = np.column_stack([np.sin(w), np.cos(w), np.ones(len(y))])
    (a, b, c), *_ = np.linalg.lstsq(m, y, rcond=None)
    return float(np.hypot(a, b)), float(np.arctan2(b, a)), float(c), float(np.sqrt(np.mean((y - m @ (a, b, c)) ** 2)))


def fit_sine(y, f0, span=0.2):
    """The sine in y near f0 cycles a point (searched +-span of it): dict f, amp, phase, offset, rms."""
    y = np.asarray(y, float)
    lo, hi = f0 * (1 - span), f0 * (1 + span)
    n = max(9, int((hi - lo) * len(y) * 6))
    for _ in range(5):  # a grid, then closer around its best
        fs = np.linspace(lo, hi, n)
        best = fs[int(np.argmin([sine_at(y, f)[3] for f in fs]))]
        step = fs[1] - fs[0]
        lo, hi, n = best - step, best + step, 9
    amp, ph, off, rms = sine_at(y, best)
    return {"f": float(best), "amp": amp, "phase": ph, "offset": off, "rms": rms}


def rising_near(fit, x):
    """The rising zero crossing (about the sine's own middle) nearest to point x."""
    x0 = -fit["phase"] / (2 * np.pi * fit["f"])
    return x0 + round((x - x0) * fit["f"]) / fit["f"]


def halves(y, f):
    """Amplitude of the even and the odd samples, each one ADC half at 250 MS/s (which is which changes by record)."""
    return tuple(sine_at(y[k::2], 2 * f)[0] for k in (0, 1))


def trim_stop(rows, base):
    """Why a sweep in one direction should end after its last row, or None. Rows: step, amp, rms, peak."""
    r = rows[-1]
    if r["peak"] >= CLIP:
        return "clipped"
    if r["amp"] < 0.25 * base["amp"]:
        return "under a quarter of the amplitude"
    if r["rms"] / r["amp"] > 3 * base["rms"] / base["amp"] + 0.02:
        return "distorted"
    if len(rows) >= 6:  # two flat stretches against the first 32 steps or so
        first = abs(rows[3]["amp"] - base["amp"]) / abs(rows[3]["step"])
        flat = [abs(rows[-k]["amp"] - rows[-k - 1]["amp"]) / abs(rows[-k]["step"] - rows[-k - 1]["step"]) for k in (1, 2)]
        if first > 0 and max(flat) < 0.2 * first:
            return "no longer responds"
    return None


# --- the scope -------------------------------------------------------------------------------------------------

def connect():
    sys.path.append(str(HERE / "host"))
    import hds25s  # noqa: E402
    return hds25s.HDS25S()


def put(s, cmd):
    """A command the scope must take: its error queue is read after it."""
    s.write(cmd)
    err = s.query("SYST:ERR?")
    if not err.startswith("0"):
        raise RuntimeError(f"{cmd}: {err}")


class Bench:
    """The loopback set up for a sine, everything put back on exit."""

    def __init__(self, s, vpp):
        self.s = s
        self.vpp = vpp

    def __enter__(self):
        s = self.s
        s.write("*CLS")
        s.write(":DEB:FINE:OFF")
        err = s.query("SYST:ERR?")
        if not err.startswith("0"):
            sys.exit(f"no :DEBug:FINE on this firmware ({err}): build with -DFINE_TEST=ON (docs/fine-scale.md)")
        s.write("SYST:MODE SCOP")
        time.sleep(0.3)
        self.ran = s.trigger_status() != "STOP"
        self.keep = {k: s.query(f"{k}?") for k in KEYS}
        try:
            s.write("RUN")
            for c in ("CHAN2:DISP 0", "CHAN1:PROB 1", f"CHAN1:SCAL {VDIV}", "CHAN1:OFFS 0", "CHAN1:COUP DC", "TIM:OFFS 0",
                      "TRIG:EDGE:SOUR CHAN1", "TRIG:EDGE:SLOP POS", "TRIG:EDGE:LEV 0", "TRIG:SWE AUTO", "OUTP:LOAD INF",
                      "SOUR:FUNC SIN", "SOUR:VOLT:OFFS 0", f"SOUR:VOLT {self.vpp}", "SOUR:FREQ 1000", "OUTP ON"):
                put(s, c)
            time.sleep(1)
        except BaseException:
            self.__exit__()
            raise
        return self

    def __exit__(self, *exc):
        s = self.s
        s.write(":DEB:FINE:OFF")
        for k, v in self.keep.items():  # scales before offsets and levels; the output last
            s.write(f"{k} {v}")
        s.write("RUN" if self.ran else "STOP")

    def freq(self, hz):
        """Sets the sine and returns the frequency the generator reports."""
        put(self.s, f"SOUR:FREQ {hz:.6g}")
        return float(self.s.query("SOUR:FREQ?"))

    def screen(self):
        """300 columns, counts above the centre: the middle of each column's (max, min)."""
        v = np.frombuffer(self.s.query_ieee(":DEB:WAV:SCR1?"), dtype=np.int8).astype(float)
        return v.reshape(-1, 2).mean(axis=1)

    def record(self):
        pre, y = self.s.counts(1)
        return pre, y.astype(float)


def fine_state(s):
    on, tdiv, *rest = s.query(":DEB:FINE:TIM?").split(",")
    return dict(zip(("div", "mul", "step", "interp", "shift"), map(int, rest)), on=on == "1", tdiv=float(tdiv))


def measure_time(b, name, st, periods):
    """One timebase already set: a sine of about PERIODS on screen against the columns, the record and the trigger."""
    tdiv = st["tdiv"]
    hz = b.freq(min(periods / (12 * tdiv), 20e6))
    time.sleep(1.0 + 40 * tdiv)
    per = hz * tdiv / 25  # periods a column
    scr = fit_sine(b.screen(), per)
    pre, y = b.record()
    rec = fit_sine(y, hz * pre["xinc"], 0.1)
    edge = rising_near(scr, 150) - 150
    t0 = rising_near(rec, -pre["xorig"] / pre["xinc"]) + pre["xorig"] / pre["xinc"]
    row = {"name": name, **st, "hz": hz, "screen_err_pct": 100 * (scr["f"] / per - 1), "rate_hz": 1 / pre["xinc"],
           "record_err_pct": 100 * (rec["f"] / (hz * pre["xinc"]) - 1), "edge_cols": edge, "t0_samples": t0,
           "screen_rms": scr["rms"] / max(scr["amp"], 1e-9), "record_rms": rec["rms"] / max(rec["amp"], 1e-9),
           "amp": scr["amp"]}
    samples_col = (st["step"] or 1) / (st["interp"] or 1)
    row["ok"] = bool(abs(row["screen_err_pct"]) < 2 and abs(row["record_err_pct"]) < 0.5 and
                     abs(edge) < max(3, 0.5 / samples_col) and row["screen_rms"] < 0.15)  # tbcheck.py's limits, about
    print(f"{'ok  ' if row['ok'] else 'FAIL'} {name:>7} {tdiv * 1e6:10.4f} us/div  12={st['div']:<6} 14={st['mul']} 1E={st['step']:<3} "
          f"25={st['interp']:<3} screen {row['screen_err_pct']:+6.2f} %  record {row['record_err_pct']:+6.3f} %  "
          f"edge {edge:+6.2f} columns  t0 {t0:+6.2f} samples  residual {100 * row['screen_rms']:.1f} %")
    return row


def cmd_time(s, a):
    import hds25s
    rows = []
    with Bench(s, 1.0) as b:
        print("stock's steps:")
        for name in LIST_TIMES:
            put(s, f"TIM:SCAL {name}")
            w = [int(x) for x in s.query(":DEB:WIND?").split(",")]
            st = {"tdiv": float(s.query("TIM:SCAL?")), "div": 0, "mul": 0, "step": w[2], "interp": 0, "shift": w[1], "on": False}
            rows.append(measure_time(b, name, st, 5))
        print("fine (12 = divider, 14 = rate x, 1E = samples a column, 25 = interpolation):")
        for name in a.at or TIMES:
            put(s, f":DEB:FINE:TIM {name}")
            st = fine_state(s)
            row = measure_time(b, name, st, 5)
            row["asked"] = hds25s.parse_si(name.rstrip("s"))
            rows.append(row)
    late = [r for r in rows if r["on"] and abs(r["edge_cols"]) >= 1]
    if late:
        print("trigger off by a column or more; *likely* fix, to try with :DEB:FINE:SHIF:")
        for r in late:
            print(f"  {r['name']}: {round(r['edge_cols'] * r['step']):+d}")
    return rows


def cmd_interp(s, a):
    rows = []
    with Bench(s, 1.0) as b:
        for k in [1, 2, 5, 10] + a.factors:  # stock's first
            put(s, f":DEB:FINE:RAW 1,2,1,{k}")
            rows.append(measure_time(b, f"x{k}" + ("" if k in (1, 2, 5, 10) else " new"), fine_state(s), 3))
    return rows


def cmd_gain(s, a):
    """The same sine at each display gain: the screen readout, the measurement and the record in counts, and the picture."""
    OUT.mkdir(parents=True, exist_ok=True)
    rows = []
    with Bench(s, 0.5) as b:
        put(s, "TIM:SCAL 200us")
        hz = b.freq(1000)
        for pos in (0, 1):  # in divisions: does it scale about the position?
            put(s, f"CHAN1:OFFS {pos * VDIV}")
            for g in (0x400, 0x300, 0x355, 0x500, 0x600, 0x800, 0xA00):
                put(s, f":DEB:FINE:GAIN 1,{g}")
                time.sleep(1.2)
                f = fit_sine(b.screen(), hz * 200e-6 / 25)
                png = s.query_raw("DISP:DATA? PNG", 5000)
                name = f"gain-{g / 1024:.2f}-pos{pos}.png"
                (OUT / name).write_bytes(png)
                pp = s.measure(1, "PKPK")
                rec = b.record()[1]
                rows.append({"gain": g / 1024, "pos_div": pos, "screen_amp": f["amp"], "screen_mid": f["offset"], "pkpk_v": pp,
                             "record_pp": float(rec.max() - rec.min()), "png": name})
                base = next(r for r in rows if r["pos_div"] == pos)
                print(f"pos {pos} div  gain x{g / 1024:.3f}: screen readout x{f['amp'] / base['screen_amp']:.3f} about "
                      f"{f['offset']:+.1f} counts, record {rows[-1]['record_pp']:.0f} counts pp, Pk-pk {pp:.3f} V, {name}")
            put(s, ":DEB:FINE:GAIN 1,1024")
    print(f"Look at the pictures in {OUT}: the trace must grow by the gain about its position, whatever the readout says.")
    return rows


def cmd_trim(s, a):
    """59 and 5A in growing steps both ways at 250 MS/s, until the response ends (trim_stop) or the limit."""
    out = {"half": a.half, "freq": a.freq, "rows": []}

    def point(b, hz, step):
        d59, d5a = (step if a.half != "5a" else 0), (step if a.half != "59" else 0)
        put(s, f":DEB:FINE:TRIM {d59},{d5a}")
        time.sleep(0.5)
        pre, y = b.record()
        f = fit_sine(y, hz * pre["xinc"], 0.02)
        h = halves(y, f["f"])
        r59, r5a = (int(x) for x in s.query(":DEB:FINE:TRIM?").split(",")[2:])
        return {"step": step, "r59": r59, "r5a": r5a, "amp": f["amp"], "offset": f["offset"], "rms": f["rms"],
                "peak": float(np.abs(y).max()), "halves": h, "mismatch_pct": 200 * abs(h[0] - h[1]) / max(sum(h), 1e-9)}

    def show(r, base, why=""):
        print(f"{r['step']:+5d}  59={r['r59']:<4} 5A={r['r5a']:<4}  gain x{r['amp'] / base['amp']:.4f}  offset "
              f"{r['offset'] - base['offset']:+6.2f} counts  residual {100 * r['rms'] / r['amp']:5.2f} %  halves differ "
              f"{r['mismatch_pct']:5.2f} %  {why}")

    with Bench(s, 0.6) as b:
        put(s, "TIM:SCAL 2us")
        hz = b.freq(a.freq)
        time.sleep(1)
        base = point(b, hz, 0)
        show(base, base, "factory values")
        out["rows"].append(base)
        for sign in (-1, 1):
            rows = []
            for step in TRIM_STEPS:
                if max(base["r59"], base["r5a"]) + sign * step > a.max or min(base["r59"], base["r5a"]) + sign * step < 0:
                    print(f"       register limit (--max {a.max})")
                    break
                rows.append(point(b, hz, sign * step))
                why = trim_stop(rows, base)
                show(rows[-1], base, f"stop: {why}" if why else "")
                if why:
                    break
            out["rows"] += rows
            again = point(b, hz, 0)
            show(again, base, "back at the factory values")
            out["rows"].append(again)
    good = [r["amp"] / base["amp"] for r in out["rows"] if r["peak"] < CLIP and r["rms"] / r["amp"] < 3 * base["rms"] / base["amp"] + 0.02]
    print(f"usable gain x{min(good):.3f} to x{max(good):.3f}; a vernier between stock's steps needs x0.400 to x1 (or x1 to x2.5)")
    return out


def selftest():
    rng = np.random.default_rng(1)
    x = np.arange(300)
    y = 60 * np.sin(2 * np.pi * (x - 152.5) / 61.3) + 3 + rng.normal(0, 1, 300)
    f = fit_sine(y, 1 / 60)
    assert abs(1 / f["f"] - 61.3) < 0.1 and abs(f["amp"] - 60) < 0.5 and abs(f["offset"] - 3) < 0.3, f
    assert abs(rising_near(f, 150) - 152.5) < 0.1, rising_near(f, 150)
    n = np.arange(8000)
    y = np.where(n % 2, 1.01, 0.99) * 40 * np.sin(2 * np.pi * 0.004 * n)
    h = halves(y, fit_sine(y, 0.00401, 0.02)["f"])
    assert abs(h[0] - 39.6) < 0.05 and abs(h[1] - 40.4) < 0.05, h

    def sweep(gain, steps=TRIM_STEPS):
        base = {"step": 0, "amp": 40.0, "rms": 0.4, "peak": 41.0}
        rows = []
        for st in steps:
            amp = 40 * gain(st)
            rows.append({"step": st, "amp": amp, "rms": 0.4, "peak": amp + 1})
            if why := trim_stop(rows, base):
                return st, why
        return None, None
    assert sweep(lambda st: 1 - 0.0014 * st)[1] == "under a quarter of the amplitude"
    assert sweep(lambda st: 1 - 0.0014 * min(st, 100))[1] == "no longer responds"
    assert sweep(lambda st: 1 + 0.004 * st)[1] == "clipped"
    assert sweep(lambda st: 1 + 0.0014 * st)[0] is None
    print("selftest ok")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("time")
    p.add_argument("--at", nargs="+", metavar="S/DIV", help="instead of the built-in list, e.g. 300ns 1.3ms")
    p = sub.add_parser("interp")
    p.add_argument("--factors", type=int, nargs="+", default=[3, 4, 6, 7, 8])
    sub.add_parser("gain")
    p = sub.add_parser("trim")
    p.add_argument("--half", choices=["both", "59", "5a"], default="both")
    p.add_argument("--freq", type=float, default=1e6, help="the sine, Hz (default 1 MHz; try 20e6 for the bandwidth)")
    p.add_argument("--max", type=int, default=1023, help="highest register value (default 1023: 10 bits, a guess)")
    sub.add_parser("selftest")
    a = ap.parse_args()
    if a.cmd == "selftest":
        return selftest()
    with connect() as s:
        print(s.idn())
        result = {"idn": s.idn(), "result": globals()[f"cmd_{a.cmd}"](s, a)}
    OUT.mkdir(parents=True, exist_ok=True)
    path = OUT / f"{a.cmd}-{time.strftime('%Y%m%d-%H%M%S')}.json"
    path.write_text(json.dumps(result, indent=1))
    print(f"saved {path}")


if __name__ == "__main__":
    main()
