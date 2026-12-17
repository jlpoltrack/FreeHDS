#!/usr/bin/env python3
"""Build the FPGA gateware (gateware/): Yosys for resource figures, and Anlogic's TD for place, route and timing.

    python3 tools/gw_build.py            # Yosys, then TD if it is configured
    python3 tools/gw_build.py --no-td    # Yosys only
    python3 tools/gw_build.py --commit HASH   # in a git archive copy: the commit it was made from

TD runs where the environment says, and nowhere else:
    FREEHDS_TD_DIR    TD's folder on the build host (the one holding bin/td.sh)
    FREEHDS_TD_HOST   ssh name of the build host; "localhost" for this machine
Yosys comes from PATH, $OSS_CAD_SUITE/bin or SDKs/oss-cad-suite beside the Repos folder. Reports go to build/gateware/.
No bitstream is written until gateware/constraints/pins.adc exists (gateware/constraints/README.md).
"""
import argparse
import concurrent.futures
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
GW = ROOT / "gateware"
OUT = ROOT / "build" / "gateware"
# EG4X20BG256 (DS303): what the figures are measured against
LUTS, REGS, M9K, M32K = 19600, 19600, 64, 16
FIT = 0.75          # stay below this share so place and route still meets 125 MHz (docs/gateware-capabilities.md)
TD_TIMEOUT = 1800
# The frame store and the record power up with whatever they hold, so nothing is lost with TD's block RAM initialisation off
TD_EXPECTED = re.compile(r'SYN-6562 WARNING: The init value of "core/(store|record)/')
TD_VERSION = "Release_2026.2_SP1"
# Lines whose first or last register must sit in the pad: bus and ADC in; bus, the ADC's clocks and the pixels out
PAD_INPUTS, PAD_OUTPUTS = 27 + 16, 16 + 2 + 17
MUST_STAY = ("EG_PHY_PLL", "EG_LOGIC_MBOOT")


def build_id(commit):
    """28 bits of the commit, then 1 in the lowest bit when gateware/ has uncommitted changes."""
    if commit:
        return int(commit[:7], 16) << 4

    def git(*a):
        return subprocess.run(["git", "-C", str(ROOT), *a], capture_output=True, text=True, check=True).stdout.strip()
    if not (ROOT / ".git").exists():
        sys.exit("not a git work tree: give the commit with --commit")
    dirty = bool(git("status", "--porcelain", "--", "gateware"))
    return int(git("rev-parse", "HEAD")[:7], 16) << 4 | dirty


def stage(ident):
    """A clean copy of what the tools read, with the generated files."""
    work = OUT / "work"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    shutil.copytree(GW / "rtl", work / "rtl")
    shutil.copytree(GW / "constraints", work / "constraints")
    shutil.copy(GW / "build.tcl", work)
    (work / "rtl/build_id.vh").write_text(f"`define FH_BUILD_ID 32'h{ident:08X}\n")
    files = [p.relative_to(work).as_posix() for p in sorted(work.glob("rtl/**/*.v")) ]
    (work / "sources.tcl").write_text("set sources {" + " ".join(files) + "}\n")
    return work, files


def yosys(work, files):
    exe = None
    for place in (os.environ.get("OSS_CAD_SUITE"), ROOT.parent.parent / "SDKs" / "oss-cad-suite"):
        if place and (pathlib.Path(place) / "bin/yosys").exists():
            exe = str(pathlib.Path(place) / "bin/yosys")
            break
    exe = exe or shutil.which("yosys") or sys.exit("yosys not found: put it on PATH or set OSS_CAD_SUITE")
    # Yosys's own black box of the PLL lacks load_reg, which TD's primitive has: use one with it
    (work / "pll_bb.v").write_text(pll_black_box())
    script = (f"read_verilog -lib +/anlogic/cells_sim.v +/anlogic/eagle_bb.v; read_verilog -lib -overwrite pll_bb.v; "
              f"read_verilog -Irtl {' '.join(files)}; hierarchy -check -top fh_top; "
              "synth_anlogic -top fh_top -run flatten:; check -assert; tee -o stat.txt stat")
    r = subprocess.run([exe, "-l", "yosys.log", "-p", script], cwd=work, capture_output=True, text=True, timeout=900)
    log = work / "yosys.log"
    if log.exists():
        shutil.copy(log, OUT)
    if r.returncode:
        sys.exit(f"Yosys failed, see {OUT / 'yosys.log'}:\n" + (r.stdout + r.stderr)[-2000:])
    warn = sorted({w for w in re.findall(r"^Warning: .*", log.read_text(), re.M)})
    cells = dict(_cells((work / "stat.txt").read_text()))
    # The chip has 4-input LUTs: a LUT5 is two of them and a multiplexer, a LUT6 four
    luts = sum(n * {"AL_MAP_LUT5": 2, "AL_MAP_LUT6": 4}.get(c, 1) for c, n in cells.items()
               if c.startswith("AL_MAP_LUT")) + cells.get("AL_MAP_ADDER", 0)
    gone = [c for c in MUST_STAY if not cells.get(c)]
    regs = cells.get("AL_MAP_SEQ", 0)
    brams = {c: n for c, n in cells.items() if "BRAM" in c}
    print(f"Yosys: {luts} LUTs incl. {cells.get('AL_MAP_ADDER', 0)} adder bits ({luts / LUTS:.1%} of {LUTS}), "
          f"{regs} registers ({regs / REGS:.1%}), block RAM {brams or 'none'}")
    for w in warn:
        print("  " + w)
    if gone:
        print(f"  synthesis removed {', '.join(gone)}")
    if luts > FIT * LUTS:
        print(f"  over {FIT:.0%} of the LUTs: timing at 125 MHz gets hard")
    return not warn and not gone


def _cells(text):
    """(cell, count) pairs of `stat`, whichever way round this Yosys prints them."""
    found = []
    for line in text.splitlines():
        words = line.split()
        name = [w for w in words if re.fullmatch(r"(AL_|EG_)\w+", w)]
        count = [w for w in words if w.isdigit()]
        if len(name) == 1 and count:
            found.append((name[0], int(count[0])))
    return found


def pll_black_box():
    """The port list of sim/models/eg_phy_pll.v, without its body."""
    text = (GW / "sim/models/eg_phy_pll.v").read_text()
    head = text[text.index("module EG_PHY_PLL"):]
    return "(* blackbox *)\n" + head[:head.index(");") + 2] + "\nendmodule\n"


def td_run(work, host, folder):
    """Run build.tcl in work, here or on the build host (which gets a copy and gives it back). The finished process."""
    local = host in ("localhost", "127.0.0.1")
    tool = f"{folder.rstrip('/')}/bin/td.sh"
    if local:
        cmd = [tool, "-b", "build.tcl", "-log", "td.log"]
        r = subprocess.run(cmd, cwd=work, capture_output=True, text=True, timeout=TD_TIMEOUT)
    else:
        made = subprocess.run(["ssh", host, "mktemp -d"], capture_output=True, text=True, timeout=60)
        remote = made.stdout.strip()
        if made.returncode or not remote.startswith("/"):
            sys.exit(f"build host: {made.stderr.strip() or 'no temporary folder'}")
        q = shlex.quote(remote)
        try:
            subprocess.run(["rsync", "-a", f"{work}/", f"{host}:{remote}/"], check=True, timeout=300)
            r = subprocess.run(["ssh", host, f"cd {q} && timeout {TD_TIMEOUT} {shlex.quote(tool)} -b build.tcl -log td.log"],
                               capture_output=True, text=True, timeout=TD_TIMEOUT + 60)
            subprocess.run(["rsync", "-a", f"{host}:{remote}/", f"{work}/"], check=True, timeout=300)
        finally:
            subprocess.run(["ssh", host, f"rm -rf {q}"], timeout=60)
    return r


def td(work, host, folder):
    r = td_run(work, host, folder)
    log = r.stdout + r.stderr
    (OUT / "td.log").write_text(log)
    for name in ("rtl.area", "gate.area", "route.area", "route.timing", "check.timing", "exception.timing", "fh_top.bit", "fh_top.bin"):
        (OUT / name).unlink(missing_ok=True)
        if (work / name).exists():
            shutil.copy(work / name, OUT)
    if r.returncode or "FREEHDS: build finished" not in log or not (OUT / "route.timing").exists():
        print(f"TD failed, see {OUT / 'td.log'}")
        print("\n".join(line for line in log.splitlines() if "ERROR" in line.upper())[-2000:])
        return False
    return td_report(log)


def td_report(log):
    area, timing = (OUT / "route.area").read_text(), (OUT / "route.timing").read_text()

    def used(name):
        return int(re.search(rf"^\s*#{name}\s+(\d+)", area, re.M)[1])
    print(f"TD: {used('lut')} LUTs ({used('lut') / LUTS:.1%}), {used('reg')} registers ({used('reg') / REGS:.1%}), "
          f"{used('bram9k')} of {M9K} ERAM9K, {used('bram32k')} of {M32K} ERAM32K, {used('dsp')} multipliers")
    setup = float(re.search(r"SWNS:\s*(-?[\d.]+)ns", timing)[1])
    hold = float(re.search(r"HWNS:\s*(-?[\d.]+)ns", timing)[1])
    fmax = re.search(r"^Fmax\s*:\s*([\d.]+)MHz", timing, re.M)[1]
    met = setup >= 0 and hold >= 0
    print(f"TD: {fmax} MHz after routing, worst slack {setup} ns setup, {hold} ns hold: timing "
          + ("met at 125 MHz" if met else "NOT MET"))
    warn = sorted({w for w in re.findall(r"\b[A-Z]+-\d+ (?:CRITICAL-)?WARNING: .*", log)
                   if not TD_EXPECTED.search(w)})
    warn += td_checks(log, used)
    for w in warn:
        print("  " + w[:200])
    print("TD: bitstream " + (f"{OUT / 'fh_top.bin'}" if (OUT / "fh_top.bin").exists() else
                              "not written: no pin map (gateware/constraints/README.md)"))
    return met and not warn


def td_checks(log, used):
    """What TD gets wrong without an error: ignored constraints, registers left out of the pads, a lost cell."""
    bad = []
    if TD_VERSION not in log:
        bad.append(f"not TD {TD_VERSION}: the result may differ")
    rows = re.findall(r"^\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(set_\w+ .*)$", (OUT / "check.timing").read_text(), re.M)
    if not rows:
        bad.append("check.timing lists no max delay: its format or timing.sdc changed")
    bad += [f"{lost} of {total} paths ignored: {what.strip()}" for total, _, _, lost, what in rows if int(lost)]
    for what, n in re.findall(r"^4\. checking (invalid constraint)\((\d+)\)", (OUT / "check.timing").read_text(), re.M):
        if int(n):
            bad.append(f"{n} {what}s in timing.sdc")
    if used("ireg") < PAD_INPUTS or used("oreg") < PAD_OUTPUTS:
        bad.append(f"registers left the pads: {used('ireg')} in, {used('oreg')} out")
    if not re.search(r"^FREEHDS: rebootn reaches: .*config_inst", log, re.M):
        bad.append("the reload cell is gone after routing")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-td", action="store_true", help="Yosys only")
    ap.add_argument("--commit", help="the commit of a copy without .git")
    a = ap.parse_args()
    ident = build_id(a.commit)
    print(f"build {ident:08X}" + (" (uncommitted changes)" if ident & 1 else ""))
    work, files = stage(ident)
    host, folder = os.environ.get("FREEHDS_TD_HOST"), os.environ.get("FREEHDS_TD_DIR")
    use_td = bool(host and folder) and not a.no_td
    with concurrent.futures.ThreadPoolExecutor() as pool:   # neither reads what the other writes
        placed = pool.submit(td, work, host, folder) if use_td else None
        ok = yosys(work, files)
        if placed:
            ok = placed.result() and ok
    if not use_td and not a.no_td:
        print("TD: not run (FREEHDS_TD_HOST and FREEHDS_TD_DIR not set), so no timing")
    return not ok


if __name__ == "__main__":
    sys.exit(main())
