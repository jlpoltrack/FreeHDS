#!/usr/bin/env python3
"""Check the pin mapping (docs/gateware-pinmap.md): lint, the MCU's code against the gateware, the MCU program's build.

    python3 gateware/pinmap/run.py [--td]     # --td: also place and route (FREEHDS_TD_*, see tools/gw_build.py)

Needs verilator (as gateware/sim/run.py), a C++ compiler and arm-none-eabi-gcc. Outputs: build/pinmap/. No bitstream.
"""
import argparse
import concurrent.futures
import importlib.util
import os
import pathlib
import re
import shutil
import subprocess
import sys

import balls

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / "build" / "pinmap"
# TD's remarks that are right as they are: NE and NOE switch the drivers of balls that are inputs of the same choice (a
# loop only on paper: a data ball is never NE or NOE), and net names lost to the pads
EXPECTED = re.compile(r"SYN-5025|SYN-5033 .*\(28\)|SYN-5054 .*'bus\[")
# scenario, seed, oscillator MHz (203 to 377 by DS300)
CASES = [("plain", 1, 290), ("plain", 2, 203), ("plain", 3, 377), ("plain", 4, 251.3), ("again", 5, 290), ("copy", 6, 340),
         ("moved", 7, 290), ("dead", 8, 290), ("missing", 9, 290), ("stock", 10, 290), ("other", 11, 290)]


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run(cmd, **kw):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900, **kw)
    return r.returncode, r.stdout


def simulate(verilator):
    rtl = str(HERE / "rtl/pinmap_core.v")
    flags = ["-Wall", "-Wextra", "-Werror", "-O2"]
    rc, text = run(["cc", *flags, "-c", str(HERE / "mcu/pinmap.c"), "-o", str(OUT / "pinmap.o")])
    if rc:
        return False, text
    rc, text = run([verilator, "--cc", "--exe", "--build", "-O3", "-Wall", "-GIDLE_BITS=20", f"-GN={len(balls.balls())}",
                    "-CFLAGS", "-O2", "--Mdir", str(OUT / "obj"), "-o", "cosim", rtl, str(HERE / "sim/cosim.cpp"),
                    str(OUT / "pinmap.o")])
    if rc or "%Warning" in text:
        return False, text
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        done = list(pool.map(lambda c: run([str(OUT / "obj/cosim"), *map(str, c), str(OUT / f"{c[0]}-{c[1]}.bin")]), CASES))
    return all(rc == 0 and "PASS" in t for rc, t in done), "".join(t for _, t in done)


def mcu_program():
    cc = shutil.which("arm-none-eabi-gcc")
    if not cc:
        return False, "arm-none-eabi-gcc not found\n"
    # All in RAM, so code and data share a segment on purpose: hence no RWX warning
    rc, text = run([cc, "-mcpu=cortex-m4", "-mthumb", "-Os", "-std=c11", "-ffreestanding", "-nostdlib", "-Wall", "-Wextra",
                    "-Werror", "-isystem", str(next(ROOT.glob("third_party/CMSIS*/CMSIS/Core/Include"), ROOT)), "-ffunction-sections", "-Wl,--fatal-warnings",
                    "-Wl,--no-warn-rwx-segments", "-T", str(HERE / "mcu/ram.ld"),
                    str(HERE / "mcu/main.c"), str(HERE / "mcu/pinmap.c"), "-lgcc", "-o", str(OUT / "pinmap.elf")])
    return rc == 0, text


def td():
    gw = load(ROOT / "tools/gw_build.py")
    host, folder = os.environ.get("FREEHDS_TD_HOST"), os.environ.get("FREEHDS_TD_DIR")
    if not host or not folder:
        return False, "TD: FREEHDS_TD_HOST and FREEHDS_TD_DIR not set\n"
    work = OUT / "td"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir()
    shutil.copytree(HERE / "rtl", work / "rtl")
    for f in ("build.tcl", "timing.sdc"):
        shutil.copy(HERE / f, work)
    (work / "pins.adc").write_text(balls.pin_file())
    r = gw.td_run(work, host, folder)
    log = r.stdout + r.stderr
    (OUT / "td.log").write_text(log)
    if r.returncode or "FREEHDS: build finished" not in log:
        return False, "\n".join(x for x in log.splitlines() if "ERROR" in x)[-2000:] + f"\nTD failed: {OUT / 'td.log'}\n"
    area, timing = (work / "route.area").read_text(), (work / "route.timing").read_text()
    used = {n: int(re.search(rf"^\s*#{n}\s+(\d+)", area, re.M)[1]) for n in ("lut", "reg")}
    slack = [float(re.search(rf"{n}:\s*(-?[\d.]+)ns", timing)[1]) for n in ("SWNS", "HWNS")]
    rows = re.findall(r"^([1-9])\. (checking .*)\((\d+)\) \(", (work / "check.timing").read_text(), re.M)
    lost = [f"{what}: {n}" for _, what, n in rows if int(n)] or ([] if len(rows) == 9 else ["check.timing changed"])
    warn = sorted(w for w in set(re.findall(r"\b[A-Z]+-\d+ (?:CRITICAL-)?WARNING: .*", log)) if not EXPECTED.search(w))
    warn += lost
    text = "".join(f"  {w[:200]}\n" for w in warn)
    text += (f"TD: {used['lut']} LUTs, {used['reg']} registers, worst slack {slack[0]} ns setup, {slack[1]} ns hold at the "
             f"fastest oscillator; no bitstream\n")
    return min(slack) >= 0 and not warn, text


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--td", action="store_true")
    a = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    verilator = load(ROOT / "gateware/sim/run.py").tool("verilator")
    jobs = [("simulation", lambda: simulate(verilator)), ("MCU program", mcu_program)] + ([("TD", td)] if a.td else [])
    failed = []
    with concurrent.futures.ThreadPoolExecutor() as pool:
        for (name, _), (ok, text) in zip(jobs, pool.map(lambda j: j[1](), jobs)):
            print(text, end="")
            if not ok:
                failed.append(name)
    print("pinmap: " + ("FAILED: " + ", ".join(failed) if failed else "all passed"))
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
