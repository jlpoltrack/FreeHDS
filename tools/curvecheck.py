#!/usr/bin/env python3
"""The sin(x)/x curve drawn by the MCU against the FPGA's own, on a scope whose FPGA has one (docs/hds2202s-curve.md).

    .venv/bin/python tools/curvecheck.py [--ch1] [--quick] [--probe 10]      # USB, some 4 minutes; Gen Out to CH1 and CH2 (--ch1: CH1 alone)

:DEBug:CURVe switches one build between the two, so each check is the same scope, probe and signal both ways:
  same       a stopped Single of a sine, zoomed and moved: the 600 points and the trace's pixels equal, one channel and two
  trigger    running, bursts with a holdoff, DC and AC coupled, long and short records: the burst's cycle on the screen
  rate       pictures a second, reads again, captures stopped, a picture's time, main-loop passes and frames a second
  refs       two references shown before, under and after the curve: their data, their display and the picture
An FPGA image without REF_SHOW bit 2 (0.26.0's) draws the MCU's curve in the references' colour and has captures stopped for
some reads: both are said, and the trigger's spread is then shown, not judged. Settings and the generator are given back;
references go only to empty places, cleared after. Shots that differ go to out/curvecheck/. Exit code 1: a check failed.
"""
import argparse
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "host"))
import numpy as np  # noqa: E402

import hds25s  # noqa: E402
import oscm  # noqa: E402
import screenpng  # noqa: E402
from respcheck import status  # noqa: E402

KEYS = ("TIM:SCAL", "TIM:OFFS", "TIM:VERN", "CHAN1:SCAL", "CHAN1:PROB", "CHAN1:OFFS", "CHAN1:COUP", "CHAN2:SCAL", "CHAN2:PROB",
        "CHAN2:OFFS", "CHAN2:COUP", "CHAN2:DISP", "ACQ:MODE", "ACQ:TYPE", "ACQ:MDEP", "TRIG:MODE", "TRIG:EDGE:SOUR", "TRIG:EDGE:SLOP", "TRIG:EDGE:LEV",
        "TRIG:SWE", "TRIG:COUP", "TRIG:HOLD", "SOUR:ARB:WAVE", "SOUR:FUNC", "SOUR:FREQ", "SOUR:VOLT", "SOUR:VOLT:OFFS", "OUTP", "MEAS:DISP")
TOP, BOTTOM, LEFT, RIGHT = 20, 219, 12, 310      # the traces' rows and columns on the panel
OUT = HERE.parent / "out" / "curvecheck"
FIELDS = ("forced", "by", "on", "colours", "pictures", "again", "stops", "us", "us_max")

fails = 0


def say(ok: bool | None, text: str) -> None:
    global fails
    fails += ok is False
    print({True: "ok   ", False: "FAIL ", None: "     "}[ok] + text, flush=True)


def curve(s) -> dict:
    f = s.query(":DEBug:CURVe?").split(",")
    if len(f) != len(FIELDS):
        raise SystemExit(f":DEBug:CURVe? answered {f}: this firmware can't draw the curve")
    return {k: v if i < 2 else int(v) for i, (k, v) in enumerate(zip(FIELDS, f))}


def by(s, who: str) -> dict:
    s.write(f":DEBug:CURVe {who}")
    time.sleep(0.4)
    return curve(s)


def shot(s) -> tuple[bytes, np.ndarray]:
    """The screen's PNG and the plot's pixels as RGB565."""
    data = oscm.read_screen_png(s)
    pal, pix = screenpng.read_png(data)
    img = np.array(pal, dtype=np.uint16)[np.array(pix)].reshape(screenpng.H, screenpng.W)
    return data, img[TOP:BOTTOM + 1, LEFT:RIGHT + 1]


def points(s, ch: int) -> np.ndarray:
    return np.frombuffer(s.query_ieee(f":DEBug:WAVe:SCReen{ch}?", 5000), dtype=np.int8)


def reg(s, r: int) -> int:
    return int(s.query(f":DEBug:FPGA? 0x{r:02X}"), 0)


def setup(s, two: bool, freq: str, tb: str) -> None:
    # after a Single the sweep stays Single and RUN takes only one more record: Auto first
    for c in ("TRIG:SWE AUTO", "RUN", f"CHAN2:DISP {'ON' if two else 'OFF'}", "SOUR:FUNC SIN", f"SOUR:FREQ {freq}", "TRIG:COUP DC", "TRIG:HOLD 0",
              "TRIG:EDGE:LEV 0", f"TIM:SCAL {tb}", "TIM:OFFS 0"):
        s.write(c)
    time.sleep(0.5)


def single(s) -> None:
    s.write("SING")
    end = time.time() + 5
    while s.query("TRIG:STAT?") != "STOP":
        if time.time() > end:
            raise SystemExit("no trigger: is Gen Out on CH1?")
        time.sleep(0.05)


def same(s, two: bool, quick: bool, trace: tuple[int, int, int]) -> None:
    views = (("100ns", 0), ("50ns", 0), ("20ns", 0), ("20ns", 1.3e-7), ("10ns", 0), ("5ns", 0), ("5ns", -4e-8), ("1us", 0))
    for freq in ("1MHz", "10MHz", "25MHz")[1 if quick else 0:]:
        setup(s, two, freq, "100ns")
        by(s, "AUTO")
        single(s)
        got = {}
        for who in ("AUTO", "MCU"):
            by(s, who)
            for v in views:
                s.write(f"TIM:SCAL {v[0]}")
                s.write(f"TIM:OFFS {v[1]}")
                time.sleep(0.3)
                got[who, v] = curve(s), [points(s, ch) for ch in ((1, 2) if two else (1,))], shot(s)
        for v in views:
            (_, p0, (png0, a)), (c, p1, (png1, b)) = got["AUTO", v], got["MCU", v]
            lines = v[0] == "1us"
            off = sum(int((x != y).sum()) for x, y in zip(p0, p1))
            if c["on"] and not c["colours"]:        # one colour for both: place and shape
                diff = int((np.isin(a, trace) != np.isin(b, trace)).sum())
            else:
                diff = int(sum(((a == t) != (b == t)).sum() for t in trace))
            ok = off == 0 and diff == 0 and c["on"] == (not lines) and c["by"] == "MCU"
            say(ok, f"{freq} at {v[0]}/div, {v[1] * 1e9:g} ns, {'two channels' if two else 'one'}: {off} points and {diff} pixels differ, "
                    f"{'lines' if lines else 'the curve in ' + ('its channel colours' if c['colours'] else 'the references colour')}, {c['us']} us")
            if diff:
                OUT.mkdir(parents=True, exist_ok=True)
                name = f"{freq}-{v[0]}-{v[1] * 1e9:g}-{1 + two}ch"
                (OUT / f"{name}-fpga.png").write_bytes(png0)
                (OUT / f"{name}-mcu.png").write_bytes(png1)
        by(s, "AUTO")


def trigger(s, quick: bool) -> None:
    """AMPALT: ten cycles whose height differs, so the height on the screen names the cycle the trigger took."""
    setup(s, False, "1kHz", "100ns")
    for c in ("SOUR:FUNC ARB", "SOUR:ARB:WAVE AMPALT", "SOUR:FREQ 100kHz", "TRIG:SWE NORM", "TRIG:HOLD 9.5us"):
        s.write(c)
    for coup in ("DC", "AC"):
        for depth in (65536, 4096):
            s.write(f"TRIG:COUP {coup}")
            s.write(f"ACQ:MDEP {depth}")
            time.sleep(0.5)
            if s.query("TRIG:STAT?") == "STOP":
                say(False, f"trigger {coup}, records of {depth}: the scope is stopped, nothing to judge")
                continue
            spread = {}
            for who in ("AUTO", "MCU"):
                a = by(s, who)
                tops = []
                for _ in range(20 if quick else 60):
                    time.sleep(0.03)
                    tops.append(int(points(s, 1).max()))
                b = curve(s)
                t = np.array(tops)
                spread[who] = int((np.abs(t - np.median(t)) > 3).sum())
                print(f"       {who}: tops {t.min()} to {t.max()}, {spread[who]} of {len(t)} on another cycle, {b['stops'] - a['stops']} captures "
                      f"stopped, {b['again'] - a['again']} reads again")
            judged = b["colours"] == 1
            say(spread["MCU"] <= spread["AUTO"] + 1 if judged else None,
                f"trigger {coup}, records of {depth}: {spread['AUTO']} by the FPGA's, {spread['MCU']} by the MCU's off the cycle"
                + ("" if judged else " (this image has its captures stopped)"))
    s.write("SOUR:FUNC SIN")


def rate(s, both: bool) -> None:
    for two in ((False, True) if both else (False,)):
        for tb in ("5ns", "20ns", "100ns"):
            for depth in (65536, 4096):
                setup(s, two, "10MHz", tb)
                s.write(f"ACQ:MDEP {depth}")
                line = {}
                for who in ("AUTO", "MCU"):
                    a, c0 = (by(s, who), status(s))[::-1]
                    n0 = curve(s)
                    time.sleep(3)
                    b, n1 = status(s), curve(s)
                    dt = (b["millis"] - a["millis"]) / 1000
                    line[who] = (b["loops"] - a["loops"]) / dt, (b["frames"] - a["frames"]) / dt, (n1["pictures"] - n0["pictures"]) / dt, n1, n0
                (l0, f0, *_), (l1, f1, p, n1, n0) = line["AUTO"], line["MCU"]
                say(16 <= p <= 21 and (depth > 4096 or f1 >= f0 * 0.9),    # frames wander by themselves with long records
                    f"{tb}/div, {1 + two} channel(s), records of {depth}: {p:.1f} pictures/s of {n1['us']} us (longest {n1['us_max']}), "
                    f"{n1['again'] - n0['again']} reads again, {n1['stops'] - n0['stops']} stops in 3 s; "
                    f"loop passes/s {l0:.0f} and {l1:.0f}, frames/s {f0:.1f} and {f1:.1f} (FPGA's, MCU's)")
    by(s, "AUTO")


def refs(s, trace: tuple[int, int, int]) -> None:
    _, held, shown, _ = s.query("REF:STAT?").split(",")
    held, shown = int(held), int(shown)
    free = [n for n in (1, 2, 3, 4) if not held >> (n - 1) & 1][:2]
    if len(free) < 2:
        say(None, "references: no two places are empty, so this isn't checked")
        return
    try:
        setup(s, False, "1MHz", "20ns")
        for n in free:
            s.write(f"REF{n}:SAVE CHAN1")
            time.sleep(1)
            s.write("TRIG:EDGE:LEV 0.05")
            time.sleep(0.3)
        single(s)
        was = [s.query_ieee(f"REF{n}:DATA?") for n in free]
        pics = []
        for who in ("AUTO", "MCU", "AUTO"):
            c = by(s, who)
            pics.append((c, shot(s)))
            say([s.query_ieee(f"REF{n}:DATA?") for n in free] == was and all(s.query(f"REF{n}:DISP?") == "1" for n in free),
                f"references {free}, the curve by {c['by']}: still held and shown")
        (_, (_, a)), (c, (_, b)), (_, (_, e)) = pics
        lost = int((np.isin(a, trace) & ~np.isin(b, trace)).sum())
        say(c["on"] == 1 and lost == 0, f"under the MCU's curve {lost} pixels of the traces and references are missing")
        say(bool((a == e).all()), f"after it {int((a != e).sum())} pixels differ from before")
    finally:
        by(s, "AUTO")
        for n in free:
            end = time.time() + 3    # refused (-221) while the last one's spare sector is being erased
            while int(s.query("REF:STAT?").split(",")[1]) >> (n - 1) & 1 and time.time() < end:
                s.write(f"REF{n}:CLEar")
                time.sleep(0.2)
            if int(s.query("REF:STAT?").split(",")[1]) >> (n - 1) & 1:
                say(False, f"reference {n} is still held: clear it by hand")
        for n in (1, 2, 3, 4):
            if shown >> (n - 1) & 1:
                s.write(f"REF{n}:DISP ON")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ch1", action="store_true", help="Gen Out goes to CH1 alone")
    ap.add_argument("--quick", action="store_true", help="fewer sines and reads")
    ap.add_argument("--probe", type=int, choices=(1, 10), default=1, help="the probes' switch (1); 10 for sines above some 5 MHz")
    a = ap.parse_args()
    with hds25s.HDS25S() as s:
        print(s.idn())
        c = curve(s)
        if c["by"] not in ("FPGA", "NONE") or c["forced"] == "MCU" or not reg(s, 0x0F) & 0x200:
            raise SystemExit("this scope's FPGA has no curve of its own to compare with, or :DEBug:CURVe is on MCU")
        trace = tuple(reg(s, r) for r in (0xC2, 0xC3, 0xCB))
        with s.kept(*KEYS):
            for cmd in ("TRIG:MODE EDGE", "ACQ:TYPE NORM", "ACQ:MODE RTIM", "SOUR:VOLT 1", "SOUR:VOLT:OFFS 0", "OUTP ON", "TRIG:EDGE:SOUR CHAN1",
                        "TRIG:EDGE:SLOP POS", "MEAS:DISP OFF"):   # the readings differ: the FPGA's are of the curve
                s.write(cmd)
            for ch in (1, 2):
                for cmd in (f"PROB {a.probe}", "SCAL 0.2", "OFFS 0", "COUP DC"):
                    s.write(f"CHAN{ch}:{cmd}")
            rows = {r: s.query(f"DISP:CONT? {r}").split(",")[0] for r in ("INTERPOLATION", "PERSISTENCE")}
            try:
                s.write("DISP:CONT INTERPOLATION,1")    # Sinc; Linear would have no curve to compare
                s.write("DISP:CONT PERSISTENCE,0")
                for two in (False, True)[:1 if a.ch1 else 2]:
                    same(s, two, a.quick, trace)
                trigger(s, a.quick)
                rate(s, not a.ch1)
                refs(s, trace)
            finally:
                s.write(":DEBug:CURVe AUTO")
                for r, v in rows.items():
                    s.write(f"DISP:CONT {r},{v}")
    print("all checks passed" if not fails else f"{fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
