#!/usr/bin/env python3
"""How much margin the HDS2202S's converter has: its own test pattern read at every pair of its two clock delays, over USB
(or --ble), with FreeHDS and its gateware for that board (docs/hds2202s.md "The sample wires, on the bench").

    python tools/host/adcsweep.py --note cold       # all 64 pairs, about 1.5 minutes: a map a channel, and a file to send us
    python tools/host/adcsweep.py --pair 3,3 --times 40 --pause 15    # one pair again and again while the scope warms up

Nothing needs to be connected to the inputs. Every exit, Ctrl-C too, gives the scope's own delays, its samples and the
settings back; if USB is pulled out meanwhile, switch the scope off and on: nothing of this is stored in it.
The file, out/adcsweep/<time>.json, names the model and the versions, not the serial number.
"""
import argparse
import contextlib
import json
import math
import signal
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import hds25s  # noqa: E402

ERR = hds25s.HDS25SError
OURS = (3, 3)            # what the firmware sets (src/adc_ls.c DELAY)
ID0, FEATURES, BUILD = 0x00, 0x0F, (0x07, 0x06)    # FPGA registers (docs/gateware-registers.md)
ID0_IS, F_LS = 0x4648, 1 << 12
ON, FAILED = 2, 3        # :DEBug:ADC:STATe?
START_S = 6.0            # three tries of a start whose clock doesn't come take 4 s
PAIR_S = 1.3             # a start 0.85 s, the pattern's words, a record, two reads: for the first estimate
KEYS = ("ACQ:MODE", "ACQ:TYPE", "CHAN1:DISP", "CHAN2:DISP", "TIM:SCAL", "TIM:OFFS", "TRIG:SWE")


def do(s, cmd: str) -> None:
    s.write(cmd)
    err = s.query(":SYSTem:ERRor?")
    if not err.startswith("0"):
        raise ERR(f"{cmd}: {err}")


def reg(s, r: int) -> int:
    return int(s.query(f":DEBug:FPGA? {r}"))


def state(s) -> list[int]:
    return [int(x) for x in s.query(":DEBug:ADC:STATe?").split(",")]


def check(s) -> dict:
    """The scope this is for, or a refusal; what the file says of it."""
    idn = s.query("*IDN?").split(",")
    if idn[0] != "FreeHDS" or len(idn) < 4 or idn[1] not in ("HDS2202", "HDS2202S"):
        raise ERR(f"refused: this is for an HDS2202S with FreeHDS, and here answers {' '.join(idn[:2])}")
    if reg(s, ID0) != ID0_IS or not reg(s, FEATURES) & F_LS:
        raise ERR("refused: the FPGA doesn't run FreeHDS's gateware for the HDS2202S (FEATURES bit 12)")
    return {"model": idn[1], "firmware": idn[3], "gateware": "".join(f"{reg(s, r):04X}" for r in BUILD)}


def ready(s) -> bool:
    """Waits for the converter to be on with all its words sent; False if it gave up."""
    end = time.monotonic() + START_S
    while True:
        at, busy, *_ = state(s)
        if at == ON and not busy:
            return True
        if at == FAILED:
            return False
        if at not in (1, ON) or time.monotonic() > end:
            raise ERR(f"the converter doesn't come up: :DEBug:ADC:STATe? {s.query(':DEBug:ADC:STATe?')}")
        time.sleep(0.02)


def record(s) -> None:
    """One new record. Nothing in the pattern reaches a trigger level, so it is forced, again if that came too early."""
    before = s.query("WAV:SEQ?")
    s.write("*CLS")  # without a record yet that was an error
    do(s, "SING")
    end = time.monotonic() + 5.0
    while time.monotonic() < end:
        if s.query("TRIG:STAT?") != "STOP":
            s.write("TFOR")
            time.sleep(0.02)
        elif (now := s.query("WAV:SEQ?")).isdigit() and now != before:
            s.write("*CLS")  # a TFOR that met a stopped scope left an error
            return
    raise ERR("no record of the pattern came in 5 s")


def measure(s, pair: tuple[int, int]) -> dict:
    """Both channels at one pair of delays: the wrong bits on each one's eight wires, None without a clock."""
    v = pair[0] * 8 + pair[1]
    do(s, f":DEBug:ADC:DELays {v},{v}")
    out = {"first": pair[0], "second": pair[1], "values": 0, "ch1": None, "ch2": None}
    if ready(s):
        if s.query(":DEBug:ADC:PATTern?") != "1":
            do(s, ":DEBug:ADC:PATTern ON")
            if not ready(s):
                raise ERR("the converter gave up while its pattern was switched on")
        record(s)
        for ch in (1, 2):
            n, *wrong = (int(x) for x in s.query(f":DEBug:ADC:LANes? {ch}").split(","))
            if n < 1000 or len(wrong) != 8:
                raise ERR(f"CH{ch}: a record of {n} values and {len(wrong)} wires")
            out["values"], out[f"ch{ch}"] = n, wrong
    out["state"] = s.query(":DEBug:ADC:STATe?")
    return out


SIGNALS = [getattr(signal, n) for n in ("SIGINT", "SIGTERM", "SIGHUP", "SIGBREAK") if hasattr(signal, n)]  # Windows has no HUP


def deaf() -> None:
    for k in SIGNALS:
        signal.signal(k, signal.SIG_IGN)


@contextlib.contextmanager
def ends():
    """Ctrl-C, a kill and a closed terminal all end the run through its clean-up, which another one can't cut short."""
    def stop(num, frame):
        deaf()
        raise KeyboardInterrupt

    old = {k: signal.signal(k, stop) for k in SIGNALS}
    try:
        yield
    finally:
        for k, was in old.items():
            signal.signal(k, was)


@contextlib.contextmanager
def bench(s):
    """Around the measurements: the settings a record needs; on every exit the converter's own delays and samples."""
    with s.kept(*KEYS):
        do(s, ":DEBug:ADC:END")  # whatever an earlier run left
        was_up, was = ready(s), s.query(":DEBug:ADC:DELays?")
        try:
            # LANes? needs every sample: at 100 ns/div the record is at 1 GSa/s whatever length ACQ:MDEP has set
            for cmd in ("ACQ:MODE RTIM", "ACQ:TYPE NORM", "CHAN1:DISP ON", "CHAN2:DISP ON", "TIM:SCAL 1e-7", "TIM:OFFS 0"):
                do(s, cmd)
            yield
        except BaseException:
            time.sleep(0.5)  # the longest a reply takes that is still on its way
            raise
        finally:
            deaf()
            try:
                s.link.drain()
                s.write("*CLS")
                do(s, ":DEBug:ADC:END")
                up = ready(s)
                now, pattern = s.query(":DEBug:ADC:DELays?"), s.query(":DEBug:ADC:PATTern?")
                if now != was or pattern != "0" or up < was_up:
                    raise ERR(f"delays {now}, were {was}; pattern {pattern}; converter {'on' if up else 'given up'}")
            except (ERR, OSError) as e:
                print(f"the converter's delays are not given back ({e}): switch the scope off and on")
                raise


def good(p: dict, chs=("ch1", "ch2")) -> bool:
    return all(p[ch] is not None and not any(p[ch]) for ch in chs)


def middle(ok: set) -> tuple[tuple[int, int], float] | None:
    """The good pair farthest from every bad one and from the map's edge, in steps; of equals the nearest to OURS."""
    bad = [(a, b) for a in range(-1, 9) for b in range(-1, 9) if (a, b) not in ok]
    if not ok:
        return None
    far = {p: min(math.dist(p, q) for q in bad) for p in ok}
    best = min(ok, key=lambda p: (-round(far[p], 6), math.dist(p, OURS), p))
    return best, far[best]


def mark(wrong: list | None) -> str:
    """'.' for no wrong bit, else the power of ten of their number, x without a clock."""
    return "x" if wrong is None else "." if not any(wrong) else str(len(str(sum(wrong))) - 1)


def report(pairs: list[dict]) -> list[str]:
    at = {(p["first"], p["second"]): p for p in pairs}
    row = lambda ch, a: " ".join(mark(at[a, b][ch]) if (a, b) in at else " " for b in range(8))  # noqa: E731
    out = [f"First delay down, second across; . no wrong bit in {max(p['values'] for p in pairs)} samples, else the power of "
           "ten of them, x no clock", "", "    CH1               CH2", "    0 1 2 3 4 5 6 7   0 1 2 3 4 5 6 7"]
    out += [f"{a}   {row('ch1', a)}   {row('ch2', a)}" for a in range(8)] + [""]
    for name, chs in (("CH1", ("ch1",)), ("CH2", ("ch2",)), ("both", ("ch1", "ch2"))):
        ok = {k for k, p in at.items() if good(p, chs)}
        m = middle(ok)
        out.append(f"{name}: {len(ok)} of {len(at)} pairs good" + (
            f", the middle {m[0][0]},{m[0][1]}, {m[1]:.1f} steps from the nearest bad one or the map's edge" if m else ""))
    ours = at.get(OURS)
    if ours:
        out.append(f"The firmware's {OURS[0]},{OURS[1]}: {'good' if good(ours) else 'WRONG BITS'}")
    return out


def sweep(s, pairs: list, say=print) -> None:
    t0 = time.monotonic()
    say(f"64 pairs of delays, about {64 * PAIR_S / 60:.1f} minutes; Ctrl-C ends it early and gives everything back")
    for a in range(8):
        for b in range(8):
            pairs.append(measure(s, (a, b)))
        spent = time.monotonic() - t0
        say(f"first delay {a} done, {len(pairs)} of 64, about {spent / len(pairs) * (64 - len(pairs)):.0f} s left")


def repeat(s, pairs: list, pair, times: int, pause: float, say=print) -> None:
    t0 = time.monotonic()
    say(f"{pair[0]},{pair[1]} {times} times, about {(times * PAIR_S + (times - 1) * pause) / 60:.1f} minutes")
    for k in range(times):
        if k:
            time.sleep(pause)
        p = measure(s, pair) | {"at_s": round(time.monotonic() - t0, 1)}
        pairs.append(p)
        say(f"{k + 1:>4} of {times}, {p['at_s']:>6.1f} s: wrong bits CH1 {p['ch1'] or 'no clock'}, CH2 {p['ch2'] or 'no clock'}")


def run(s, a, say=print) -> int:
    """Measures, prints and writes the file, also what a run cut short has; 1 for such a one."""
    pairs: list[dict] = []
    out = {"scope": check(s), "time": time.strftime("%Y-%m-%d %H:%M:%S"), "note": a.note, "ended": "whole"}
    try:
        with ends(), bench(s):
            if a.pair:
                repeat(s, pairs, a.pair, a.times, a.pause, say)
            else:
                sweep(s, pairs, say)
    except KeyboardInterrupt:
        out["ended"] = "stopped by hand"
    except (ERR, OSError) as e:  # OSError: USB pulled out
        out["ended"] = str(e)
    if out["ended"] != "whole":
        say(f"ended early: {out['ended']}")
    if pairs:
        if not a.pair:
            out["map"] = report(pairs)
            say("\n" + "\n".join(out["map"]))
        a.out.parent.mkdir(parents=True, exist_ok=True)
        a.out.write_text(json.dumps(out | {"pairs": pairs}, indent=1) + "\n", encoding="utf-8")
        say(f"written: {a.out}")
    return int(out["ended"] != "whole")


def pair_of(text: str) -> tuple[int, int]:
    a, b = (int(x) for x in text.split(","))
    if not (0 <= a <= 7 and 0 <= b <= 7):
        raise ValueError(text)
    return a, b


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--note", default="", help="kept in the file: cold, warm, which scope")
    p.add_argument("--pair", type=pair_of, metavar="FIRST,SECOND", help="only this pair of delays, 0-7 each, for both channels")
    p.add_argument("--times", type=int, default=10, help="how often, with --pair (default 10)")
    p.add_argument("--pause", type=float, default=0.0, help="seconds between two, with --pair")
    p.add_argument("--out", type=Path, default=HERE.parents[1] / "out/adcsweep" / time.strftime("%Y%m%d-%H%M%S.json"))
    p.add_argument("--ble", action="store_true", help="over the BLE bridge, USB unplugged")
    p.add_argument("--ble-name", default="HDS25S", help="the bridge's BLE name (default HDS25S)")
    a = p.parse_args(argv)
    try:
        with hds25s.HDS25S(ble=a.ble_name if a.ble else None) as s:
            return run(s, a)
    except (ERR, OSError) as e:
        print(e, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
