#!/usr/bin/env python3
"""Checks for the gateware's stages on the scope (docs/gateware-bench.md): what would otherwise be compared by eye.

    python3 tools/gw_bench.py files                          # this machine has the tools and the files not in git
    python3 tools/gw_bench.py image out/backup/<id>/fpgaflash.bin [--numbers]   # stage 1: the unit's FPGA image
    python3 tools/gw_bench.py map out/pinmap/result-1.csv [...]    # stage 1: the pin mapping against the traced bus
    .venv/bin/python tools/gw_bench.py bus [--count N]       # stage 2: SCRATCH over the bus, our gateware only
    .venv/bin/python tools/gw_bench.py sweep OUT.json [--gen] [--dry-run]    # stages 1, 5, 7: readings over SCPI
    python3 tools/gw_bench.py compare BASE.json NEW.json     # stages 5, 7: against stage 1's readings

Verdicts: SAME (exit 0), ASK (exit 2: show the owner before going on), STOP (exit 1: the runbook says what not to do
next). files, image, map and compare are offline. bus and sweep talk to the scope over USB (or --ble): they write no
flash, never select a meter current path, and touch the generator only with --gen; settings are put back.
"""
import argparse
import csv
import datetime
import difflib
import hashlib
import json
import math
import random
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path[:0] = [str(HERE / "re"), str(HERE / "host")]
import fpgaio  # noqa: E402

OUT = ROOT / "out" / "bench"
BALLS = ROOT / "gateware/constraints/balls.csv"
REFERENCE = ROOT / "out/pinmap/fpga-V6.1.0.bin"
MAP = ROOT / "out/fabric/fabric-map.json"
# Not in git; their SHA-256 as recorded in docs/development.md "On another machine"
FILES = {"out/pinmap/pinmap.bin": "c9d6e5bf49d0841d08e83fd40972eefb4537abf0dbbf0177518e64946239d145",
         "out/fabric/fabric-map.json": "04f77a3f60798d8a4f4d3cabef76544ee8e2567732209f54b293179e2a9f6506",
         "out/pinmap/fpga-V6.1.0.bin": "41da9f2a7b8471bf947f6c2f2296ce294bf37ea845bc5310377bccdefd48a013",
         "out/pinmap/pinmap.bit": "7d6f4466cfd173fd8da6bacf573d3f9715987cf824fdc24c66d289a36fa73d84"}
SPI_CONFIG = ("cso_b", "cclk", "mosi", "miso")   # SPI1's balls: undriven, or the MCU can't reach the flash
SAME, STOP, ASK = 0, 1, 2
VDIV = [0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10]   # the scope's ten ranges at probe 1x
COUPLINGS = ("DC", "AC", "GND")
CLIP = 120          # record counts (25 a division) from the middle: at the ADC's edge
GEN_CASES = [("SIN", 1e3, 1.0, 0.0), ("SIN", 1e3, 2.0, 0.0), ("SIN", 1e3, 3.5, 0.0), ("SIN", 1e3, 1.0, -1.0),
             ("SIN", 1e3, 1.0, 1.0), ("SIN", 100.0, 2.0, 0.0), ("SIN", 1e5, 2.0, 0.0), ("SIN", 1e6, 2.0, 0.0),
             ("SQU", 1e3, 2.0, 0.0)]   # shape, Hz, Vpp at High-Z, offset V: all within CH1 at 0.5 V/div


def say(verdict: int, text: str) -> int:
    print(f"{('SAME', 'STOP', 'ASK')[verdict]}: {text}")
    return verdict


def worst(*v: int) -> int:
    return STOP if STOP in v else ASK if ASK in v else SAME


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def traced() -> list[dict]:
    """gateware/constraints/balls.csv: what stock's V6.1.0 does with each ball, as traced."""
    with BALLS.open() as f:
        return list(csv.DictReader(f))


# --- files ---------------------------------------------------------------------------------------------------------

def files(_a) -> int:
    v = SAME
    for rel, want in FILES.items():
        p = ROOT / rel
        got = sha256(p) if p.exists() else None
        if got != want:
            optional = rel.endswith(".bit")   # only the JTAG rescue needs it
            v = worst(v, ASK if optional else STOP)
            print(f"{'missing' if got is None else 'DIFFERS'}: {rel}" + (" (JTAG rescue only)" if optional else ""))
        else:
            print(f"ok: {rel}")
    for tool, need in (("openocd", True), ("openFPGALoader", False), ("arm-none-eabi-gcc", True)):
        if not shutil.which(tool):
            v = worst(v, STOP if need else ASK)
            print(f"missing: {tool} on PATH" + ("" if need else " (JTAG rescue only)"))
    if shutil.which("arm-none-eabi-gcc"):
        ver = subprocess.run(["arm-none-eabi-gcc", "--version"], capture_output=True, text=True).stdout.split("\n")[0]
        if "15.3" not in ver:
            v = worst(v, STOP)
            print(f"DIFFERS: {ver} (CMakeLists.txt takes only Arm GNU Toolchain 15.3.Rel2)")
    py = ROOT / ".venv/bin/python"
    if not py.exists() or subprocess.run([str(py), "-c", "import usb, numpy, bleak"], capture_output=True).returncode:
        v = worst(v, STOP)
        print("missing: .venv with tools/requirements.txt (uv venv && uv pip install -r tools/requirements.txt)")
    for img in ("build/install.bin", "build/app.bin"):
        if not (ROOT / img).exists():
            v = worst(v, STOP)
            print(f"missing: {img} (cmake -S . -B build && cmake --build build --parallel)")
    backups = sorted(ROOT.glob("out/backup/*/fpgaflash.bin"))
    print(f"backups here: {len(backups)}" + (" (gateware.py then needs --backup)" if len(backups) > 1 else ""))
    git = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--branch"], capture_output=True, text=True)
    head, *changed = git.stdout.splitlines() or ["?"]
    print(f"git: {head.lstrip('# ')}" + (f", {len(changed)} files changed" if changed else ", clean"))
    return say(v, "all there" if v == SAME else "see above")


# --- image ---------------------------------------------------------------------------------------------------------

def io_rows(path: Path) -> dict[str, list[str]]:
    db = fpgaio.load_db()
    bits, _ = fpgaio.read_bits(str(path))
    return {r[0]: r for r in fpgaio.rows(fpgaio.decode(bits, db), db)}


def check_balls(unit: dict[str, list[str]], table: list[dict], refused: dict) -> list[str]:
    """Every traced ball used the same way, nothing else used but SPI1's balls, and those undriven."""
    way = {"inout": "in/out", "in": "in", "out": "out"}
    want = {r["ball"]: way[r["direction"]] for r in table}
    spi = {b for b, names in refused.items() if names[0] in SPI_CONFIG}
    bad = [f"{b}: traced {d} ({next(r['signal'] for r in table if r['ball'] == b)}), this image "
           f"{unit[b][3] if b in unit else 'unused'}" for b, d in want.items() if b not in unit or unit[b][3] != d]
    bad += [f"{b}: used ({r[3]}) though the traced table has nothing there" for b, r in unit.items()
            if b not in want and b not in spi and r[3] != "unused"]
    bad += [f"{b}: SPI1 ball {refused[b][0]} is {unit[b][3]}" for b in spi
            if b in unit and unit[b][3] not in ("in", "unused")]
    return bad


def check_columns(unit: dict, ref: dict) -> list[str]:
    """fpgaio's other columns (standard, drive, slew, pull, registers, data, notes) against the reference's."""
    names = fpgaio.HEAD
    out = []
    for b in sorted(set(unit) | set(ref), key=fpgaio.ball_order):
        u, r = unit.get(b), ref.get(b)
        if not u or not r:
            out.append(f"{b}: {'only in this image' if u else 'only in the reference'}")
            continue
        out += [f"{b} {names[i]}: reference {r[i]!r}, this image {u[i]!r}" for i in range(3, 11) if u[i] != r[i]]
    return out


def norm(text: str) -> str:
    """Cell places, clock numbers and counts differ between builds of the same logic."""
    text = re.sub(r"x\d+y\d+_\d+\.\d+", "cell", text)
    text = re.sub(r"gclk\d+", "gclk", text)
    return re.sub(r"\b\d+ (cells|regs|neighbours)", r"n \1", text)


def trace_rows(text: str) -> dict[str, str]:
    """trace.py's ball lines ("%-4s %-7s %-10s %s"), normalised."""
    rows = {}
    for line in text.splitlines():
        m = re.match(r"([A-T]\d{1,2}) +(in/out|out) ", line)
        if m:
            rest = line[13:]
            regs, src = ("", rest.strip()) if rest.startswith(" ") else rest.split(" ", 1)
            rows[m[1]] = f"{m[2]} {regs} {norm(src.strip())}"
    return rows


def check_trace(text: str, table: list[dict]) -> list[str]:
    """The bus as trace.py reads it, against the traced table's bus balls."""
    sig = {r["signal"]: r["ball"] for r in table}
    out = []
    m = re.search(r"address, bit 0 first: ([A-T0-9 ]+); strobes, the same in every write: (.*)", text)
    addr = " ".join(sig[f"bus_a[{i}]"] for i in range(8))
    if not m or m[1].strip() != addr:
        out.append(f"address order {m[1] if m else '?'}, traced {addr}")
    if not m or m[2].split() != [f"{sig['bus_ne']}=0", f"{sig['bus_nwe']}=0"]:
        out.append(f"write strobes {m[2] if m else '?'}, traced {sig['bus_ne']} and {sig['bus_nwe']} low")
    m = re.search(r"data balls drive at (\S+) (\S+),", text)
    if not m or [m[1], m[2]] != [f"{sig['bus_ne']}=0", f"{sig['bus_noe']}=0"]:
        out.append(f"read strobes {m.group(1, 2) if m else '?'}, traced {sig['bus_ne']} and {sig['bus_noe']} low")
    m = re.search(r"data as in V6.1.0, bit 0 first: ([A-T0-9 ]+);.* (\d+) don't", text)
    data = " ".join(sig[f"bus_d[{i}]"] for i in range(16))
    if not m or m[1].strip() != data or m[2] != "0":
        out.append("data order not confirmed by the carry chains")
    return out


def run_tool(script: str, image: Path, *extra: str) -> tuple[int, str]:
    p = subprocess.run([sys.executable, str(HERE / "re/fabric" / script), str(image), str(MAP), *extra],
                       capture_output=True, text=True, timeout=1200)
    return p.returncode, p.stdout + p.stderr


def image(a) -> int:
    img, out = Path(a.image), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    db, table = fpgaio.load_db(), traced()
    unit = io_rows(img)
    print(f"{img}: SHA-256 {sha256(img)}; {sum(r[3] != 'unused' for r in unit.values())} balls used")
    bad = check_balls(unit, table, db["refused"])
    v = say(STOP, "balls or directions differ from the traced table:\n  " + "\n  ".join(bad)) if bad else \
        say(SAME, f"every ball and direction as traced ({len(table)} balls, SPI1 undriven)")
    ref = REFERENCE if REFERENCE.exists() else None
    if ref:
        cols = check_columns(unit, io_rows(ref))
        v = worst(v, say(ASK, "I/O settings differ from V6.1.0's:\n  " + "\n  ".join(cols)) if cols else
                  say(SAME, "every ball's I/O settings as V6.1.0's"))
    else:
        v = worst(v, say(ASK, f"{REFERENCE.relative_to(ROOT)} missing: only balls and directions were compared"))
    if not MAP.exists():
        return worst(v, say(STOP, f"{MAP.relative_to(ROOT)} missing: trace.py can't run"))
    rc, text = run_tool("trace.py", img)
    (out / "unit-trace.txt").write_text(text)
    bus = check_trace(text, table) + ([f"trace.py stopped: {text.strip().splitlines()[-1]}"] if rc else [])
    v = worst(v, say(STOP, "the bus differs:\n  " + "\n  ".join(bus)) if bus else
              say(SAME, "bus: address order, strobes and data order as traced"))
    if ref:
        rc_r, text_r = run_tool("trace.py", ref)
        (out / "reference-trace.txt").write_text(text_r)
        u, r = trace_rows(text), trace_rows(text_r)
        diff = [f"{b}: V6.1.0 {r.get(b, '-')}\n      this  {u.get(b, '-')}" for b in sorted(set(u) | set(r),
                key=fpgaio.ball_order) if u.get(b) != r.get(b)]
        v = worst(v, say(ASK, f"{len(diff)} outputs have other sources than V6.1.0's:\n  " + "\n  ".join(diff)) if diff
                  else say(SAME, f"all {len(u)} outputs have V6.1.0's sources"))
    if a.numbers and not ref:
        v = worst(v, say(ASK, "--numbers needs the reference image: not run"))
    if a.numbers and ref:
        for script in ("stocknums.py", "stockfront.py", "stockgen.py"):
            (rc_u, tu), (_, tr) = run_tool(script, img), run_tool(script, ref)
            (out / f"unit-{script[:-3]}.txt").write_text(tu)
            d = list(difflib.unified_diff(norm(tr).splitlines(), norm(tu).splitlines(), "V6.1.0", "this image",
                                          lineterm="", n=0))
            v = worst(v, say(ASK, f"{script}: differs from V6.1.0's\n" + "\n".join(d[:60])) if d or rc_u else
                      say(SAME, f"{script}: as V6.1.0's"))
    print(f"outputs in {out} (not for git: they describe Owon's image)")
    return v


# --- map -----------------------------------------------------------------------------------------------------------

def bus_lines(table: list[dict]) -> dict[str, str]:
    sig = {r["signal"]: r["ball"] for r in table}
    lines = {f"D{i}": sig[f"bus_d[{i}]"] for i in range(16)} | {f"A{16 + i}": sig[f"bus_a[{i}]"] for i in range(8)}
    return lines | {"NE": sig["bus_ne"], "NOE": sig["bus_noe"], "NWE": sig["bus_nwe"]}


def check_map(paths: list[Path], table: list[dict]) -> int:
    want, runs, v = bus_lines(table), [], SAME
    for p in paths:
        with p.open() as f:
            rows = {r["line"]: r for r in csv.DictReader(f)}
        runs.append({k: r["ball"] for k, r in rows.items()})
        bad = [f"{k}: found {rows[k]['ball'] if k in rows else 'nothing'}, traced {b}" for k, b in want.items()
               if k not in rows or rows[k]["ball"] != b]
        notes = [f"{k}: {r['note']}" for k, r in rows.items() if r["note"]]
        v = worst(v, say(STOP, f"{p}: the mapping differs from the trace:\n  " + "\n  ".join(bad)) if bad else
                  say(SAME, f"{p}: all 27 bus lines on the traced balls"))
        if notes:
            v = worst(v, say(ASK, f"{p}: notes\n  " + "\n  ".join(notes)))
    if any(r != runs[0] for r in runs[1:]):
        v = worst(v, say(STOP, "the runs disagree with each other"))
    return v


# --- the scope -----------------------------------------------------------------------------------------------------

class Dry:
    """--dry-run: prints what would be sent, answers as an idle scope on stock's gateware would."""
    def __init__(self):
        self.sent = []

    def write(self, cmd):
        self.sent.append(cmd)
        print(f"  > {cmd}")

    def query(self, cmd):
        self.sent.append(cmd)
        print(f"  ? {cmd}")
        return {"*IDN?": "FreeHDS,HDS25S,dry,dry", ":SYST:GATE:INFO?": "C84015,stock,0,851968,786432,160",
                ":SYST:ERR?": "0,\"No error\"", "OUTP?": "0"}.get(cmd, "<as found>")

    def measure(self, ch, item):
        self.query(f":MEASure:CHANnel{ch}:{item}?")
        return float("nan")

    def counts(self, ch):
        self.query(f"WAV:DATA? (CH{ch})")
        return {}, [0]

    def close(self):
        pass


def connect(a):
    if a.dry_run:
        return Dry()
    import hds25s
    return hds25s.HDS25S(ble=a.ble) if a.ble else hds25s.HDS25S()


def open_firmware(s) -> str:
    idn = s.query("*IDN?")
    if not idn.startswith("FreeHDS,"):
        raise SystemExit(f"STOP: {idn!r} is not FreeHDS's main image")
    return idn


def bus(a, s=None) -> int:
    """SCRATCH (09) written and read back over :DEBug:FPGA; refused unless our gateware answers."""
    s = s or connect(a)
    try:
        open_firmware(s)
        running = s.query(":SYST:GATE:INFO?").split(",")[1]
        rd = lambda r: int(s.query(f":DEBug:FPGA? {r}"))  # noqa: E731
        ids = [rd(0x00), rd(0x04), rd(0x49)]
        if running != "freehds" or ids != [0x4648, 0x4453, 1]:
            return say(STOP, f"refused: gateware {running}, ID0/ID1/READY {[f'{x:04X}' for x in ids]}: "
                             "register 09 is ours only under FreeHDS's gateware")
        print(f"VERSION {rd(0x05):04X}, BUILD {rd(0x07):04X}{rd(0x06):04X}, STATUS {rd(0x08):04X}")
        pats = [1 << i for i in range(16)] + [0xFFFF ^ 1 << i for i in range(16)] + [0, 0xFFFF, 0xAAAA, 0x5555]
        rng = random.Random(a.seed)
        pats += [rng.randrange(0x10000) for _ in range(max(0, a.count - len(pats)))]
        errors, bits, t0 = 0, 0, time.monotonic()
        for p in pats:
            s.write(f":DEBug:FPGA 9,{p}")
            got = rd(9)
            if got != p:
                errors, bits = errors + 1, bits | (got ^ p)
        s.write(":DEBug:FPGA 9,0")
        err = s.query(":SYST:ERR?")
        dt = time.monotonic() - t0
        print(f"{len(pats)} writes and reads in {dt:.1f} s; {errors} wrong" + (f", bits {bits:04X}" if errors else ""))
        if not err.startswith("0"):
            return say(STOP, f"the scope reported {err}")
        return say(STOP, "the bus loses data") if errors else say(SAME, "SCRATCH held every value")
    finally:
        s.close()


def keys(gen: bool) -> list[str]:
    k = [f"CHAN{c}:{x}" for c in (1, 2) for x in ("DISP", "PROB", "SCAL", "OFFS", "COUP")]
    k += ["TIM:SCAL", "TIM:OFFS", "TRIG:EDGE:SOUR", "TRIG:EDGE:SLOP", "TRIG:EDGE:LEV", "TRIG:SWE"]
    return k + (["SOUR:FUNC", "SOUR:FREQ", "SOUR:VOLT", "SOUR:VOLT:OFFS", "OUTP:LOAD"] if gen else [])


def median(f, n=3) -> float:
    v = sorted(f() for _ in range(n))
    return float("nan") if any(math.isnan(x) for x in v) else v[n // 2]


def read_ch(s, ch: int) -> dict:
    out = {k: median(lambda: s.measure(ch, item)) for k, item in
           (("aver", "AVER"), ("pkpk", "PKPK"), ("freq", "FREQ"), ("max", "MAX"), ("min", "MIN"))}
    c = s.counts(ch)[1]
    peak = int(max(abs(int(x)) for x in c)) if len(c) else 0
    return out | {"peak_counts": peak, "clipped": peak >= CLIP}


def sweep(a, s=None, sleep=time.sleep) -> int:
    s = s or connect(a)
    settle = 0 if a.dry_run else a.settle
    rec = {"tool": "gw_bench sweep", "when": datetime.datetime.now().isoformat(timespec="seconds"), "note": a.note}
    try:
        rec["idn"] = open_firmware(s).split(",")[3]   # the version only: the serial stays out of the record
        rec["gateware"] = s.query(":SYST:GATE:INFO?").split(",")[1]
        if s.query("OUTP?") not in ("0", "OFF"):
            return say(STOP, "the generator's output is on: switch it off first (OUTP OFF)")
        was = {k: s.query(k + "?") for k in keys(a.gen)}
        try:
            for c in ("SYST:MODE SCOP", "RUN", "TIM:SCAL 0.0002", "TIM:OFFS 0", "TRIG:SWE AUTO", "TRIG:EDGE:SOUR CHAN1",
                      "TRIG:EDGE:SLOP POS", "TRIG:EDGE:LEV 0", "CHAN1:DISP 1", "CHAN2:DISP 1", f"CHAN1:PROB {a.probe}",
                      f"CHAN2:PROB {a.probe}"):
                s.write(c)
            rec["probe"], rec["ranges"] = a.probe, []
            for v in VDIV:   # couplings inside a range: the attenuator moves only twice a channel
                vd = v * a.probe
                for ch in (1, 2):
                    s.write(f"CHAN{ch}:SCAL {vd:g}")
                    s.write(f"CHAN{ch}:OFFS 0")
                for coup in COUPLINGS:
                    for ch in (1, 2):
                        s.write(f"CHAN{ch}:COUP {coup}")
                    sleep(settle)
                    for ch in (1, 2):
                        r = {"ch": ch, "vdiv": vd, "coupling": coup} | read_ch(s, ch)
                        rec["ranges"].append(r)
                        print(f"CH{ch} {vd:g} V/div {coup:3}: mean {r['aver']:+.4g} V, pk-pk {r['pkpk']:.4g} V, "
                              f"{r['freq']:.5g} Hz" + (" (clipped)" if r["clipped"] else ""))
            if a.gen:
                rec["gen"] = gen_sweep(s, settle, sleep)
        finally:
            if a.gen:
                s.write("OUTP OFF")
            for k, v in sorted(was.items(), key=lambda kv: ":PROB" not in kv[0]):   # probes before their scales
                s.write(f"{k} {v}")
        err = s.query(":SYST:ERR?")
        if not err.startswith("0"):
            return say(STOP, f"the scope refused a setting: {err}")
    finally:
        s.close()
    if not a.dry_run:
        Path(a.out).parent.mkdir(parents=True, exist_ok=True)
        Path(a.out).write_text(json.dumps(rec, indent=1) + "\n")
        print(f"saved {a.out}")
    return SAME


def gen_sweep(s, settle, sleep) -> list[dict]:
    """The generator on the loopback (Gen Out to CH1, no terminator), read by CH1."""
    for c in ("OUTP:LOAD INF", "CHAN2:DISP 0", "CHAN1:COUP DC", "CHAN1:SCAL 0.5", "CHAN1:OFFS 0"):
        s.write(c)
    rows = []
    for i, (shape, f, amp, offs) in enumerate(GEN_CASES):
        for c in (f"SOUR:FUNC {shape}", f"SOUR:FREQ {f:g}", f"SOUR:VOLT {amp:g}", f"SOUR:VOLT:OFFS {offs:g}",
                  f"TIM:SCAL {0.25 / f:g}", f"TRIG:EDGE:LEV {offs:g}"):
            s.write(c)
        if not i:
            s.write("OUTP ON")
        sleep(settle)
        r = {"shape": shape, "freq_set": f, "amp_set": amp, "offs_set": offs} | {
            k: median(lambda: s.measure(1, item)) for k, item in (("pkpk", "PKPK"), ("aver", "AVER"), ("freq", "FREQ"),
                                                                  ("vamp", "VAMP"))}
        rows.append(r)
        print(f"gen {shape} {f:g} Hz {amp:g} Vpp {offs:+g} V: pk-pk {r['pkpk']:.4g} V, mean {r['aver']:+.4g} V, "
              f"{r['freq']:.6g} Hz")
    return rows


# --- compare -------------------------------------------------------------------------------------------------------

def near(a: float, b: float, tol: float) -> bool:
    if math.isnan(a) or math.isnan(b):
        return math.isnan(a) and math.isnan(b)
    return abs(a - b) <= tol


def compare(a) -> int:
    base, new = (json.loads(Path(p).read_text()) for p in (a.base, a.new))
    print(f"base: {base['when']} gateware {base['gateware']} ({base.get('note', '')}); "
          f"new: {new['when']} gateware {new['gateware']} ({new.get('note', '')})")
    bad, skipped = [], 0
    nr = {(r["ch"], r["vdiv"], r["coupling"]): r for r in new.get("ranges", [])}
    for r in base.get("ranges", []):
        k = (r["ch"], r["vdiv"], r["coupling"])
        n = nr.get(k)
        if n is None:
            bad.append(f"CH{k[0]} {k[1]:g} V/div {k[2]}: not in the new run")
            continue
        if r["clipped"] or n["clipped"]:
            skipped += 1
            continue
        div = a.tol_div * r["vdiv"]
        checks = [("mean", "aver", div), ("pk-pk", "pkpk", max(div, a.tol_pct / 100 * abs(r["pkpk"])))]
        if not math.isnan(r["pkpk"]) and r["pkpk"] > 2 * r["vdiv"]:   # a signal, not noise: its frequency counts
            checks.append(("frequency", "freq", a.tol_freq / 100 * abs(r["freq"])))
        bad += [f"CH{k[0]} {k[1]:g} V/div {k[2]} {name}: {r[key]:.4g} then {n[key]:.4g}" for name, key, tol in checks
                if not near(r[key], n[key], tol)]
    ng = {(g["shape"], g["freq_set"], g["amp_set"], g["offs_set"]): g for g in new.get("gen", [])}
    for g in base.get("gen", []):
        k = (g["shape"], g["freq_set"], g["amp_set"], g["offs_set"])
        n = ng.get(k)
        if n is None:
            bad.append(f"gen {k}: not in the new run")
            continue
        checks = [("pk-pk", "pkpk", a.tol_pct / 100 * abs(g["pkpk"])),
                  ("mean", "aver", 0.05 + a.tol_pct / 100 * abs(g["aver"])),
                  ("frequency", "freq", a.tol_freq / 100 * abs(g["freq"]))]
        bad += [f"gen {k[0]} {k[1]:g} Hz {k[2]:g} Vpp {k[3]:+g} V {name}: {g[key]:.4g} then {n[key]:.4g}"
                for name, key, tol in checks if not near(g[key], n[key], tol)]
    if skipped:
        print(f"{skipped} range readings clipped in one run: not compared")
    return say(STOP, f"{len(bad)} readings differ:\n  " + "\n  ".join(bad)) if bad else say(SAME, "as in the base run")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("files", help="tools and files not in git, with their hashes")
    p = sub.add_parser("image", help="an FPGA flash image against the traced table and V6.1.0")
    p.add_argument("image")
    p.add_argument("--numbers", action="store_true", help="also stocknums, stockfront, stockgen (minutes)")
    p.add_argument("--out", default=str(OUT))
    p = sub.add_parser("map", help="pin mapping results (CSV from gateware.py map) against the traced bus")
    p.add_argument("csv", nargs="+")
    for name, help_ in (("bus", "SCRATCH over the bus, our gateware only"), ("sweep", "readings over SCPI")):
        p = sub.add_parser(name, help=help_)
        p.add_argument("--ble", nargs="?", const="HDS25S", help="over the BLE bridge (its name)")
        p.add_argument("--dry-run", action="store_true", help="print what would be sent; no scope" if name == "sweep"
                       else argparse.SUPPRESS)
        if name == "bus":
            p.add_argument("--count", type=int, default=2000, help="writes and reads (default 2000)")
            p.add_argument("--seed", type=int, default=1)
        else:
            p.add_argument("out")
            p.add_argument("--gen", action="store_true", help="also the generator on the loopback (Gen Out to CH1)")
            p.add_argument("--probe", type=int, default=1, choices=(1, 10), help="the probe setting of both channels")
            p.add_argument("--note", default="", help="what is connected, e.g. 'inputs open'")
            p.add_argument("--settle", type=float, default=0.8, help="seconds after each change")
    p = sub.add_parser("compare", help="two sweep files")
    p.add_argument("base")
    p.add_argument("new")
    p.add_argument("--tol-div", type=float, default=0.2, help="mean and small pk-pk, in divisions")
    p.add_argument("--tol-pct", type=float, default=3.0, help="pk-pk, percent")
    p.add_argument("--tol-freq", type=float, default=0.5, help="frequency, percent")
    a = ap.parse_args(argv)
    if a.cmd == "bus" and a.dry_run:
        ap.error("bus has no dry run: it refuses anything but our gateware anyway")
    return {"files": files, "image": image, "map": lambda a: check_map([Path(p) for p in a.csv], traced()),
            "bus": bus, "sweep": sweep, "compare": compare}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
