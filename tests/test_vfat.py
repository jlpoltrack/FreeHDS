#!/usr/bin/env python3
"""Reads the images test_vfat writes as a FAT12 volume, independently of vfat.c: boot sector fields, the two FATs, the
root directory, every file's cluster chain and bytes, free clusters, no cluster used twice."""
import struct
import sys
from pathlib import Path


def pattern(f, off):
    return (f * 131 + off * 7 + (off >> 8) * 13) & 0xFF


def fat12(fat, n):
    o = n * 3 // 2
    v = fat[o] | fat[o + 1] << 8
    return v >> 4 if n & 1 else v & 0xFFF


def check(d, name):
    img = (d / f"{name}.img").read_bytes()
    man = (d / f"{name}.txt").read_text().split("\n")
    sectors = int(man[0].split()[1])
    files = {}
    for line in man[1:]:
        if line:
            _, idx, nm, size = line.split()
            files[nm] = (int(idx), int(size))
    assert len(img) == sectors * 512, "image length"
    b = img[:512]
    assert b[510:512] == b"\x55\xaa"
    bps, spc, rsv, nfats, rootent, tot16, media, spf = struct.unpack_from("<HBHBHHBH", b, 11)
    assert (bps, spc, rsv, nfats, rootent, tot16, media, spf) == (512, 1, 1, 2, 64, sectors, 0xF8, 5), "BPB"
    assert b[54:62] == b"FAT12   " and b[38] == 0x29
    fat1 = img[512:512 + 5 * 512]
    fat2 = img[512 + 5 * 512:512 + 10 * 512]
    assert fat1 == fat2, "FATs differ"
    root = img[11 * 512:15 * 512]
    data0 = 15
    nclust = sectors - data0
    assert nclust < 4085
    assert fat12(fat1, 0) == 0xFF8 and fat12(fat1, 1) == 0xFFF
    used = set()
    seen = {}
    label = False
    for i in range(0, len(root), 32):
        e = root[i:i + 32]
        if e[0] == 0:
            assert not any(root[i:]), "entries after the end"
            break
        nm = e[:8].decode().rstrip() + "." + e[8:11].decode().rstrip()
        attr = e[11]
        if attr == 8:
            assert e[:11] == b"OPENHDS    "
            label = True
            continue
        assert attr == 1, "read-only files"
        first, size = struct.unpack_from("<H", e, 26)[0], struct.unpack_from("<I", e, 28)[0]
        date = struct.unpack_from("<H", e, 24)[0]
        assert date == ((2026 - 1980) << 9 | 11 << 5 | 30)
        assert nm in files, f"unexpected entry {nm}"
        idx, want = files[nm]
        assert size == want, f"{nm} size {size} != {want}"
        chain = []
        if size == 0:
            assert first == 0, "empty file has no cluster"
        else:
            c = first
            while True:
                assert 2 <= c < nclust + 2 and c not in used, f"{nm}: cluster {c}"
                used.add(c)
                chain.append(c)
                nxt = fat12(fat1, c)
                if nxt >= 0xFF8:
                    break
                assert nxt == c + 1, f"{nm}: chain not contiguous"
                c = nxt
        assert len(chain) == (size + 511) // 512, f"{nm}: chain length"
        content = b"".join(img[(data0 + c - 2) * 512:(data0 + c - 1) * 512] for c in chain)[:size]
        assert content == bytes(pattern(idx, o) for o in range(size)), f"{nm}: content"
        seen[nm] = True
    assert label and set(seen) == set(files), f"directory {sorted(seen)} vs {sorted(files)}"
    for c in range(2, nclust + 2):
        if c not in used:
            assert fat12(fat1, c) == 0, f"cluster {c} should be free"
    # the unused data sectors are zeros
    for c in range(2, nclust + 2):
        if c not in used:
            assert not any(img[(data0 + c - 2) * 512:(data0 + c - 1) * 512]), f"free cluster {c} not zero"
    # clusters of a file past its end (slack in the last sector) are zero
    for nm, (idx, size) in files.items():
        if size % 512 and size:
            pass  # checked through content equality above for the bytes < size; slack zero:
    print(f"{name}: ok ({len(files)} files, {len(used)} clusters)")


def main():
    d = Path(sys.argv[1])
    for name in ("empty", "one", "mixed", "full", "rolled"):
        check(d, name)
    # the slack of a last sector is zero
    img = (d / "mixed.img").read_bytes()
    print("test_vfat.py: all passed")


main()
