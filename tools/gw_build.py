#!/usr/bin/env python3
"""Build the FPGA gateware (gateware/): Yosys for resource figures, and Anlogic's TD for place, route and timing.

    python3 tools/gw_build.py            # Yosys, then TD if it is configured
    python3 tools/gw_build.py --no-td    # Yosys only
    python3 tools/gw_build.py --commit HASH   # in a git archive copy: the commit it was made from
    python3 tools/gw_build.py --top fh_bus_top   # stage 2's image: bus, clock and the ADC's balls, all but D inputs

TD runs where the environment says, and nowhere else:
    FREEHDS_TD_DIR    TD's folder on the build host (the one holding bin/td.sh)
    FREEHDS_TD_HOST   ssh name of the build host; "localhost" for this machine
Yosys comes from PATH, $OSS_CAD_SUITE/bin or SDKs/oss-cad-suite beside the Repos folder. Reports go to build/gateware/
(another top's to build/gateware/<top>/). No bitstream is written until gateware/constraints/pins.adc exists; until
then the traced balls (constraints/balls.csv) serve placement and timing (gateware/constraints/README.md). A smaller top
takes its ports' lines of pins.adc, checked the same way.
"""
import argparse
import concurrent.futures
import csv
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
GW = ROOT / "gateware"
BUILD = ROOT / "build" / "gateware"
OUT = BUILD
# EG4X20BG256 (DS303): what the figures are measured against
LUTS, REGS, M9K, M32K = 19600, 19600, 64, 16
FIT = 0.75          # stay below this share so place and route still meets 125 MHz (docs/gateware-capabilities.md)
TD_TIMEOUT = 1800
# Block RAMs whose start contents nothing needs (frame store, record, the MCU-loaded generator table), panel balls that
# can't float during loading (as stock's), SYN-5025 (no net named; the pin map build has it too); TMST-7700 in td_checks
TD_EXPECTED = re.compile(r'SYN-5025 |SYN-6562 WARNING: The init value of "core/(store|record|dds/bit_\[\d+\]\$mem)|'
                         r'TMST-7700 |'
                         r'SYN-6021 CRITICAL-WARNING: .*"lcd_(hsync|rgb\[(0|1|11|12|13|14|15)\])"')
TD_VERSION = "Release_2026.2_SP1"
# Each port's register that must sit in its pad (route.area's column), by name: the bus, the ADC, the panel, the DAC
PADS = {"bus_a": "IREG", "bus_ne": "IREG", "bus_noe": "IREG", "bus_nwe": "IREG", "bus_d": "IREG;OREG",
        "adc_a": "DDRX1", "adc_b": "DDRX1", "adc_clk_a": "DDRX1", "adc_clk_b": "DDRX1", "dac_clk": "DDRX1",
        "dac_d": "OREG", "lcd_clk": "OREG", "lcd_hsync": "OREG", "lcd_vsync": "OREG", "lcd_de": "OREG",
        "lcd_rgb": "OREG", "lcd_reset": "OREG", "lcd_cs": "OREG", "lcd_scl": "OREG", "lcd_sda": "OREG"}
PAD_COUNT = {"bus_a": 8, "bus_d": 16, "adc_a": 8, "adc_b": 8, "dac_d": 14, "lcd_rgb": 16}
MUST_STAY = ("EG_PHY_PLL", "EG_LOGIC_MBOOT")
# The tops: their timing constraints, and which ports may drive a ball (None: any that stock drives)
TOPS = {"fh_top": {"sdc": "constraints/timing.sdc", "drive": None},
        "fh_bus_top": {"sdc": "constraints/timing_bus.sdc", "drive": ("bus_d",)}}
TOP = "fh_top"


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
    real = work / "constraints/pins.adc"
    if not real.exists():
        pins, text = "pins-traced.adc", pin_file()
    elif TOP == "fh_top":
        pins, text = "constraints/pins.adc", real.read_text()
    else:
        pins, text = f"pins-{TOP}.adc", own_lines(real.read_text())
    bad = check_pins(text)
    if bad:
        sys.exit("pin file refused:\n  " + "\n  ".join(bad))
    if pins != "constraints/pins.adc":
        (work / pins).write_text(text)
    (work / "rtl/build_id.vh").write_text(f"`define FH_BUILD_ID 32'h{ident:08X}\n")
    files = [p.relative_to(work).as_posix() for p in sorted(work.glob("rtl/**/*.v")) ]
    # build.tcl takes these; whether it writes a bitstream it decides itself, by pins.adc
    (work / "sources.tcl").write_text(f"set top {TOP}\nset pin_file {pins}\nset sdc {TOPS[TOP]['sdc']}\n"
                                      "set sources {" + " ".join(files) + "}\n")
    return work, files


def own_lines(text):
    """The lines of a pin file for this top's ports: the bus's image takes them from the full one."""
    want = {p.split("[")[0] for p in ports()}
    keep = [line for line in text.splitlines(True) if "set_pin_assignment" not in line or
            (m := re.match(r"^\s*set_pin_assignment\s*\{\s*(\w+)", line)) and m[1] in want]
    return "".join(keep)


def ports():
    """{port bit: direction} of the top being built."""
    text = re.sub(r"//.*", "", (GW / f"rtl/{TOP}.v").read_text())
    found = {}
    ports = text.split(");")[0]
    for way, width, name in re.findall(r"^\s*(input|output|inout)\s+(?:\[(\d+):0\]\s+)?(\w+)", ports, re.M):
        found.update({f"{name}[{i}]" if width else name: way.replace("put", "") for i in range(int(width or 0) + 1)})
    return found


def traced():
    """Rows of balls.csv: what stock does with each ball."""
    return list(csv.DictReader((GW / "constraints/balls.csv").read_text().splitlines()))


def pin_file():
    """The traced balls for today's ports, electrically as stock sets them."""
    ball = {r["signal"]: r["ball"] for r in traced()}
    out = ""
    for port, way in ports().items():
        fast = port.startswith("adc_clk")
        slew = "FAST;" if fast else "SLOW;"
        how = " PULLTYPE = PULLUP;" if way != "out" else " PULLTYPE = NONE; DRIVESTRENGTH = 8; SLEWRATE = " + slew
        if port not in ball:
            sys.exit(f"{port}: no ball of that name in gateware/constraints/balls.csv")
        out += f"set_pin_assignment {{ {port} }} {{ LOCATION = {ball[port]}; IOSTANDARD = LVCMOS33;{how} }}\n"
    return out


def check_pins(text):
    """What is wrong with a pin file: each port bit on one ball, each ball used the way stock uses it, and for that
    signal."""
    stock = {r["ball"]: (r["direction"], r["signal"]) for r in traced()}
    given = re.findall(r"^\s*set_pin_assignment\s*\{\s*(\S+)\s*\}\s*\{[^}]*?LOCATION\s*=\s*(\w+)", text, re.M)
    want, bad = ports(), []
    for what, names in (("port", [p for p, _ in given]), ("ball", [b for _, b in given])):
        bad += [f"{what} {n} twice" for n in sorted({n for n in names if names.count(n) > 1})]
    bad += [f"{p}: no ball, so TD would choose one" for p in want if p not in dict(given)]
    for port, ball in given:
        if port not in want:
            bad.append(f"{port}: no such port")
        elif stock.get(ball) != (want[port], port):
            bad.append(f"{port} ({want[port]}) on {ball}, where stock has {' '.join(stock.get(ball, ('nothing',)))}")
    drive = TOPS[TOP]["drive"]
    if drive is not None:
        bad += [f"{p}: {TOP} drives only {', '.join(drive)}" for p, way in want.items()
                if way != "in" and p.split("[")[0] not in drive]
    if len(given) != text.count("set_pin_assignment"):
        bad.append("a line that isn't understood")
    return bad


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
              f"read_verilog -Irtl {' '.join(files)}; hierarchy -check -top {TOP}; "
              f"synth_anlogic -top {TOP} -run flatten:; check -assert; tee -o stat.txt stat")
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
            cmd = f"cd {q} && timeout {TD_TIMEOUT} {shlex.quote(tool)} -b build.tcl -log td.log"
            r = subprocess.run(["ssh", host, cmd],
                               capture_output=True, text=True, timeout=TD_TIMEOUT + 60)
            subprocess.run(["rsync", "-a", f"{host}:{remote}/", f"{work}/"], check=True, timeout=300)
        finally:
            subprocess.run(["ssh", host, f"rm -rf {q}"], timeout=60)
    return r


def td(work, host, folder):
    r = td_run(work, host, folder)
    log = r.stdout + r.stderr
    (OUT / "td.log").write_text(log)
    for name in ("rtl.area", "gate.area", "route.area", "route.timing", "check.timing", "exception.timing",
                 f"{TOP}.bit", f"{TOP}.bin"):
        (OUT / name).unlink(missing_ok=True)
        if (work / name).exists():
            shutil.copy(work / name, OUT)
    if r.returncode or "FREEHDS: build finished" not in log or not (OUT / "route.timing").exists():
        print(f"TD failed, see {OUT / 'td.log'}")
        print("\n".join(line for line in log.splitlines() if "ERROR" in line.upper())[-2000:])
        drop_bitstream()
        return False
    ok = td_report(log)
    if not ok:
        drop_bitstream()
    return ok


def drop_bitstream():
    """A build that failed its timing or checks leaves no bitstream that could be taken for a good one."""
    for name in (f"{TOP}.bit", f"{TOP}.bin"):
        if (OUT / name).exists():
            (OUT / name).unlink()
            print(f"TD: {name} removed: the build failed")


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
    print("TD: bitstream " + (f"{OUT / (TOP + '.bin')}" if (OUT / f"{TOP}.bin").exists() else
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
    area = (OUT / "route.area").read_text()
    rows = re.findall(r"^\s+([a-z_0-9]+)(\[\d+\])?\s+(?:INPUT|OUTPUT|INOUT)\s.*?\s(\S+)\s+\S+\s*$", area, re.M)
    mine = {p.split("[")[0] for p in ports()}
    drive = TOPS[TOP]["drive"]
    if drive is not None:   # what the pads really are after routing, not only what the top declares
        bad += [f"{p}{i} is an {way} pad: {TOP} drives only {', '.join(drive)}" for p, i, way in
                re.findall(r"^\s+([a-z_0-9]+)(\[\d+\])?\s+(OUTPUT|INOUT)\s", area, re.M) if p not in drive]
    for port, want in PADS.items():
        if port not in mine:
            continue
        got = [(f"{p}{i}", r) for p, i, r in rows if p == port]
        if len(got) != PAD_COUNT.get(port, 1):
            bad.append(f"{port}: {len(got)} pads in route.area, not {PAD_COUNT.get(port, 1)}")
        bad += [f"{p} has {r}, not {want}: its register left the pad" for p, r in got if r != want]
    # The PLL's step clock is its own output 0, which only local routing reaches: adc_phase.v holds its inputs still
    check = (OUT / "check.timing").read_text()
    local = re.search(r"^2\.4 There (?:is|are) (\d+) local clocks?\..*?\n\n(.*?)\n\n", check, re.M | re.S)
    if local and int(local[1]) and local[2].split() != ["pll/pll.clkc[0]"]:
        bad.append("local clocks: " + " ".join(local[2].split()))
    severe = re.findall(r"TMST-7700 CRITICAL-WARNING: (\d+) SEVERE", log)
    if len(severe) != log.count("TMST-7700"):
        bad.append("a TMST-7700 line in a form not known here")
    if not re.search(r"^2\.4 There (?:is|are) \d+ local clocks?\.", check, re.M):
        bad.append("check.timing has no section 2.4 (local clocks): its format changed")
    if severe and (severe != ["1"] or not local or local[2].split() != ["pll/pll.clkc[0]"]):
        bad.append(f"{severe[0]} severe timing constraint issues besides the step clock (check.timing)")
    if not re.search(r"^FREEHDS: rebootn reaches: .*config_inst", log, re.M):
        bad.append("the reload cell is gone after routing")
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-td", action="store_true", help="Yosys only")
    ap.add_argument("--commit", help="the commit of a copy without .git")
    ap.add_argument("--top", choices=sorted(TOPS), default="fh_top",
                    help="fh_bus_top: stage 2's image (docs/gateware-bench.md); reports in build/gateware/<top>/")
    a = ap.parse_args()
    global TOP, OUT
    TOP = a.top
    OUT = BUILD if TOP == "fh_top" else BUILD / TOP
    OUT.mkdir(parents=True, exist_ok=True)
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
