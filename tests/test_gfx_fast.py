#!/usr/bin/env python3
"""Runs gfx_scene built with the reference gfx.c and with GFX_FAST (the main image's) and compares what they draw:
frame, dirty rows and returned positions of 3000 random text calls (usage: test_gfx_fast.py REF FAST)."""
import pathlib
import subprocess
import sys
import tempfile

ref, fast = sys.argv[1:3]
with tempfile.TemporaryDirectory() as d:
    a, b = pathlib.Path(d, "ref.bin"), pathlib.Path(d, "fast.bin")
    for exe, out in ((ref, a), (fast, b)):
        subprocess.run([exe, str(out)], check=True)
    x, y = a.read_bytes(), b.read_bytes()
    if x != y:
        i = next((k for k in range(min(len(x), len(y))) if x[k] != y[k]), min(len(x), len(y)))
        print(f"FAIL: reference and GFX_FAST differ at byte {i} of {len(x)} / {len(y)}")
        sys.exit(1)
    print(f"gfx fast == reference: {len(x)} bytes identical")
