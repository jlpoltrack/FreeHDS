#!/usr/bin/env python3
"""Lint and simulate the gateware: one command, non-zero exit on any failure. Standard library only.

    python3 gateware/sim/run.py [--no-lint] [bus|top|frame ...]

Needs iverilog, vvp and verilator: on PATH, or in $OSS_CAD_SUITE/bin, or in SDKs/oss-cad-suite beside the Repos folder.
Outputs go to build/gateware-sim/ (frame.png is the picture that came out of the pixel stream).
"""
import argparse
import concurrent.futures
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import zlib

GW = pathlib.Path(__file__).resolve().parent.parent
ROOT = GW.parent
OUT = ROOT / "build" / "gateware-sim"
BUILD_ID = 0x1234567E
TIMEOUT = 600


def tool(name):
    """Full path of a tool from OSS CAD Suite, or exit."""
    for place in (os.environ.get("OSS_CAD_SUITE"), ROOT.parent.parent / "SDKs" / "oss-cad-suite"):
        if place and (pathlib.Path(place) / "bin" / name).exists():
            return str(pathlib.Path(place) / "bin" / name)
    found = shutil.which(name)
    if not found:
        sys.exit(f"{name} not found: put it on PATH or set OSS_CAD_SUITE")
    return found


def sources():
    return sorted(str(p) for p in (GW / "rtl").glob("*.v")), sorted(str(p) for p in (GW / "rtl/vendor").glob("*.v"))


def run(cmd, **kw):
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=TIMEOUT, **kw)


def lint():
    """Verilator on the design with the primitives' models; every warning is an error."""
    rtl, vendor = sources()
    models = sorted(str(p) for p in (GW / "sim/models").glob("*.v"))
    waiver = OUT / "models.vlt"                 # the models are simulation code, not design: only they are waived
    waiver.write_text("`verilator_config\n" + "".join(f'lint_off -file "{m}"\n' for m in models))
    r = run([tool("verilator"), "--lint-only", "--timing", "--timescale", "1ns/1ps", "-Wall", "-I" + str(GW / "rtl"), "-I" + str(OUT),
             "--top-module", "fh_top", str(waiver), *rtl, *vendor, *models])
    ok = r.returncode == 0 and "%Warning" not in r.stdout
    print("lint: clean" if ok else r.stdout + "lint: FAILED")
    return ok


def test_picture():
    """A frame as the firmware sends it and the RGB565 pixels it must become: all 16 values, nothing symmetric."""
    pal = [0x3A0C, 0x10A3, 0xFF20, 0x6E3E, 0x07E0, 0xCE9B, 0xF8E0, 0x4A69, 0x2187, 0x7431, 0xFBE4, 0x17DE, 0xB9F7]
    px = [[0] * 320 for _ in range(240)]
    for y in range(240):
        for x in range(320):
            if y < 40:
                v = x // 20                                     # the 16 values side by side
            elif x < 4 or y >= 236:
                v = 1 if (x + y) % 2 else 2                     # one-pixel checks at two borders
            elif (x - 90) ** 2 + (y - 130) ** 2 < 60 ** 2:
                v = 5 if x > 90 else 7
            elif 180 < x < 300 and y - 60 > (x - 180):
                v = 3 + (x + 3 * y) // 16 % 13
            else:
                v = 0
            px[y][x] = v
    words = [px[y][x] << 4 | px[y][x + 1] | px[y][x + 2] << 12 | px[y][x + 3] << 8
             for y in range(240) for x in range(0, 320, 4)]
    rgb = [0xFFFF if v == 1 else 0 if v < 3 else pal[v - 3] for row in px for v in row]
    return pal, words, rgb


def write_png(path, rgb565, w=320, h=240):
    rows = b""
    for y in range(h):
        rows += b"\0"
        for p in rgb565[y * w:(y + 1) * w]:
            r, g, b = p >> 11, p >> 5 & 63, p & 31
            rows += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def simulate(name):
    """(passed, text to print)"""
    rtl, vendor = sources()
    models = [str(p) for p in (GW / "sim/models").glob("*.v")]
    vvp = OUT / f"{name}.vvp"
    r = run([tool("iverilog"), "-g2012", "-Wall", "-Wno-timescale", "-o", str(vvp), "-s", f"tb_{name}",
             "-I" + str(GW / "rtl"), "-I" + str(OUT), str(GW / f"sim/tb/tb_{name}.v"), str(GW / "sim/tb/mcu_bus.v"),
             *rtl, *vendor, *models])
    if r.returncode or r.stdout.strip():           # a warning fails too
        return False, r.stdout
    args = []
    if name == "frame":
        pal, words, rgb = test_picture()
        (OUT / "frame.hex").write_text("".join(f"{w:04x}\n" for w in words))
        (OUT / "palette.hex").write_text("".join(f"{c:04x}\n" for c in pal))
        (OUT / "pixels.hex").unlink(missing_ok=True)
        args = [f"+frame={OUT}/frame.hex", f"+palette={OUT}/palette.hex", f"+out={OUT}/pixels.hex"]
    try:
        r = run([tool("vvp"), "-n", str(vvp), *args])
    except subprocess.TimeoutExpired:
        return False, f"{name}: no end after {TIMEOUT} s\n"
    text = r.stdout
    ok = r.returncode == 0 and f"PASS {name}" in r.stdout and "FAIL" not in r.stdout
    if name == "frame" and ok:
        got = [int(line, 16) for line in (OUT / "pixels.hex").read_text().split()]
        write_png(OUT / "frame.png", got)
        ok = got == rgb
        text += f"picture: {'as drawn' if ok else 'DIFFERS from the one drawn'}, {OUT / 'frame.png'}\n"
    return ok, text


def main():
    tests = sorted(p.stem[3:] for p in (GW / "sim/tb").glob("tb_*.v"))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("tests", nargs="*", help=f"any of {', '.join(tests)} (default: all)")
    ap.add_argument("--no-lint", action="store_true")
    a = ap.parse_args()
    if set(a.tests) - set(tests):
        ap.error(f"unknown test; there are {', '.join(tests)}")
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "build_id.vh").write_text(f"`define FH_BUILD_ID 32'h{BUILD_ID:08X}\n")
    failed = [] if a.no_lint or lint() else ["lint"]
    names = a.tests or tests
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for name, (ok, text) in zip(names, pool.map(simulate, names)):
            print(text, end="")
            if not ok:
                failed.append(name)
    print("gateware: " + ("FAILED: " + ", ".join(failed) if failed else "all passed"))
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
