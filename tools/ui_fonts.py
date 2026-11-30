#!/usr/bin/env python3
"""Generate src/ui/fonts.c: two X11 misc-fixed fonts (public domain) and our own seven-segment digits.

Usage: tools/ui_fonts.py <dir with 6x10.bdf and 7x13B.bdf> [src/ui/fonts.c]
The BDF files come from https://gitlab.freedesktop.org/xorg/font/misc-misc (COPYING: "Public domain font.
Share and enjoy."). Only the generated C file is committed.
"""
import sys
from pathlib import Path

# Glyphs after 0x7E, coded from 0x80 (keep in step with UI_GLYPH_* in src/ui/fonts.h)
EXTRAS = [
    ("MICRO", 0x00B5), ("OHM", 0x03A9), ("DEGREE", 0x00B0), ("PLUSMINUS", 0x00B1),
    ("LEFT", 0x2190), ("UP", 0x2191), ("RIGHT", 0x2192), ("DOWN", 0x2193),
    ("TRI_UP", 0x25B2), ("TRI_DOWN", 0x25BC), ("TRI_RIGHT", 0x25B6),
    ("RISE", None), ("FALL", None),
    ("SPEAKER_L", None), ("SPEAKER_R", None), ("DIODE_L", None), ("DIODE_R", None),  # two cells each
    ("OHM_L", None), ("OHM_R", None),
    ("M_L", None), ("M_R", None),  # a two-cell m for the meter's big unit: one cell fits only two bold stems
]

SEG_CHARS = "0123456789-.: OLEr"


def read_bdf(path):
    w = h = xo = yo = asc = 0
    glyphs, cur, enc, rows = {}, None, None, None
    for line in Path(path).read_text(encoding="latin-1").splitlines():
        k, _, v = line.partition(" ")
        if k == "FONTBOUNDINGBOX":
            w, h, xo, yo = map(int, v.split())
        elif k == "FONT_ASCENT":
            asc = int(v)
        elif k == "ENCODING":
            enc = int(v)
        elif k == "BBX":
            cur = list(map(int, v.split()))
        elif k == "BITMAP":
            rows = []
        elif k == "ENDCHAR":
            glyphs[enc] = (cur, rows)
            rows = None
        elif rows is not None:
            rows.append(int(line, 16))
    return w, h, asc, glyphs


def raster(w, h, asc, entry):
    """Glyph as h rows of w booleans in the font's cell, baseline at row asc."""
    cell = [[False] * w for _ in range(h)]
    (bw, bh, bx, by), rows = entry
    nbytes = (bw + 7) // 8
    for i, bits in enumerate(rows):
        r = asc - (by + bh) + i
        for j in range(bw):
            if bits & (1 << (nbytes * 8 - 1 - j)) and 0 <= r < h and 0 <= bx + j < w:
                cell[r][bx + j] = True
    return cell


def edge(w, h, asc, rising):
    """Our edge symbol: low and high levels joined by a step with an arrowhead, cap height tall."""
    cell = [[False] * w for _ in range(h)]
    top, bot = asc - (asc * 3) // 4 - 1, asc - 1
    mid = (w - 2) // 2  # the last column stays free, as in the X fonts
    for r in range(top, bot + 1):
        cell[r][mid] = True
    hi, lo = (top, bot) if rising else (bot, top)
    for c in range(mid, w - 1):
        cell[hi][c] = True
    for c in range(0, mid + 1):
        cell[lo][c] = True
    tip = (top + bot) // 2 - (1 if rising else -1)
    step = 1 if rising else -1
    for k in (1, 2):
        r = tip + k * step
        for c in range(mid - k + 1, mid + k):
            cell[r][c] = True
    return cell


def triangle(w, h, asc, kind):
    cell = [[False] * w for _ in range(h)]
    n = min(w - 1, asc - 2) // 2 * 2 + 1  # odd base
    top = asc - n // 2 - (asc - n // 2) // 3 - 1
    for i in range(n // 2 + 1):
        for j in range(-i, i + 1):
            if kind == "up":
                cell[top + i][(w - 1) // 2 + j] = True
            elif kind == "down":
                cell[top + n // 2 - i][(w - 1) // 2 + j] = True
            else:
                cell[top + n // 2 + j][1 + n // 2 - i] = True
    return cell


def icon(w, h, asc, kind):
    """Our continuity (speaker) and diode icons, two cells wide, cap height tall; split into halves by the caller."""
    cell = [[False] * (2 * w) for _ in range(h)]
    top, bot = asc - (asc * 3) // 4 - 1, asc - 1
    mid, hh, right = (top + bot) // 2, (bot - top) // 2, 2 * w - 2  # the last column stays free

    def col(c, k):
        for r in range(mid - k, mid + k + 1):
            cell[r][c] = True

    if kind == "OHM":  # a wide omega for the meter's F3 key: a ring open at the bottom, legs, outward feet
        cx, cy = right / 2, top + (bot - top) * 0.42
        rx, ry, thick = right / 2 - 2.2, (bot - top) * 0.40 + 0.3, 0.36 if h > 10 else 0.42
        foot_y = bot
        for r in range(top, bot + 1):
            for c in range(0, right + 1):
                nx, ny = (c - cx) / rx, (r - cy) / ry
                d = (nx * nx + ny * ny) ** 0.5
                if 1 - thick < d <= 1.05 and not (ny > 0.55 and abs(nx) < 0.6):
                    cell[r][c] = True
        legs = [round(cx - rx * 0.62), round(cx + rx * 0.62)]
        for i, x in enumerate(legs):
            for r in range(round(cy + ry * 0.6), foot_y + 1):
                cell[r][x] = True
            for c in range(min(x, x + (-2 if i == 0 else 2)), max(x, x + (-2 if i == 0 else 2)) + 1):
                cell[foot_y][max(0, min(right, c))] = True
    elif kind == "DIODE":  # lead, triangle pointing right, cathode bar, lead
        xa = (right + 1 - (2 * hh + 1)) // 2
        for c in range(xa - 1, xa + 2 * hh + 2):
            cell[mid][c] = True
        for i in range(2 * hh):
            col(xa + i, (2 * hh - i) // 2)
        col(xa + 2 * hh, hh)
    else:  # speaker: box, cone, one sound arc (a second one read as a bracket, owner 2026-11-30)
        b = max(1, hh // 2)
        for c in range(0, 2):
            col(c, b)
        cone = hh + 1
        for i in range(cone):
            col(2 + i, b + (hh - b) * (i + 1) // cone)
        cx = 1 + cone
        for r_arc in ((right - cx) / 2 + 1.0,):
            for r in range(top, bot + 1):
                for c in range(cx + 1, right + 1):
                    d = ((c - cx) ** 2 + (r - mid) ** 2) ** 0.5
                    if abs(d - r_arc) < 0.55 and abs(r - mid) <= hh - 1:
                        cell[r][c] = True
    used = [c for c in range(2 * w) if any(row[c] for row in cell)]
    shift = (2 * w - (used[-1] - used[0] + 1)) // 2 - used[0]  # centred, so neighbours keep a gap
    return [[row[c - shift] if 0 <= c - shift < 2 * w else False for c in range(2 * w)] for row in cell]


def wide_m(w, h, asc, glyphs):
    """The font's own n with a second arch on its right stem, centred in two cells."""
    n = raster(w, h, asc, glyphs[0x6E])
    base = next(row for row in reversed(n) if any(row))  # a row through both stems
    starts = [c for c in range(w) if base[c] and (c == 0 or not base[c - 1])]
    k = starts[-1] - starts[0]
    cell = [[(c < w and row[c]) or (k <= c < k + w and row[c - k]) for c in range(2 * w)] for row in n]
    used = [c for c in range(2 * w) if any(row[c] for row in cell)]
    shift = (2 * w - (used[-1] - used[0] + 1)) // 2 - used[0]
    return [[row[c - shift] if 0 <= c - shift < 2 * w else False for c in range(2 * w)] for row in cell]


def bdf_font(path):
    w, h, asc, glyphs = read_bdf(path)
    out, missing = [], []
    for code in range(0x20, 0x7F):
        out.append(raster(w, h, asc, glyphs[code]))
    for name, cp in EXTRAS:
        if cp is not None and cp in glyphs:
            out.append(raster(w, h, asc, glyphs[cp]))
        elif name[:-2] in ("SPEAKER", "DIODE", "OHM"):
            half = 0 if name.endswith("_L") else w
            out.append([row[half:half + w] for row in icon(w, h, asc, name[:-2])])
        elif name in ("M_L", "M_R"):
            half = 0 if name.endswith("_L") else w
            out.append([row[half:half + w] for row in wide_m(w, h, asc, glyphs)])
        elif name in ("RISE", "FALL"):
            out.append(edge(w, h, asc, name == "RISE"))
        elif name.startswith("TRI_"):
            missing.append(name)
            out.append(triangle(w, h, asc, name[4:].lower()))
        else:
            sys.exit(f"{path}: no U+{cp:04X} for {name}")
    return w, h, asc, out, missing


# Seven-segment digits: cell SW x SH, segment thickness T (bevelled ends), 1-px gaps between segments
SW, SH, T = 36, 64, 7
MINUS_W = 30  # narrower than a digit, so "-199.99" and a 3x unit fit the 320-px screen
SEGS = {  # a b c d e f g
    "0": "abcdef", "1": "bc", "2": "abged", "3": "abgcd", "4": "fgbc", "5": "afgcd", "6": "afgedc",
    "7": "abc", "8": "abcdefg", "9": "abcdfg", "-": "g", "O": "abcdef", "L": "fed", "E": "afged", "r": "eg",
}


def inside(px, py, poly):
    hit = False
    for i in range(len(poly)):
        (x1, y1), (x2, y2) = poly[i], poly[i - 1]
        if (y1 > py) != (y2 > py) and px < (x2 - x1) * (py - y1) / (y2 - y1) + x1:
            hit = not hit
    return hit


def hseg(x0, x1, yc):
    h = T / 2
    return [(x0, yc), (x0 + h, yc - h), (x1 - h, yc - h), (x1, yc), (x1 - h, yc + h), (x0 + h, yc + h)]


def vseg(xc, y0, y1):
    h = T / 2
    return [(xc, y0), (xc + h, y0 + h), (xc + h, y1 - h), (xc, y1), (xc - h, y1 - h), (xc - h, y0 + h)]


def seg_glyph(ch):
    w = MINUS_W if ch == "-" else SW
    l, r, t, b, m = T / 2, w - T / 2, T / 2, SH - T / 2, SH / 2
    g = 1.5
    polys = {
        "a": hseg(l + g, r - g, t), "g": hseg(l + g, r - g, m), "d": hseg(l + g, r - g, b),
        "f": vseg(l, t + g, m - g), "b": vseg(r, t + g, m - g),
        "e": vseg(l, m + g, b - g), "c": vseg(r, m + g, b - g),
    }
    cell = [[False] * SW for _ in range(SH)]
    if ch == ".":
        for y in range(SH - T, SH):
            for x in range(0, T):
                cell[y][x] = True
        return cell, T + 1
    if ch == ":":
        for yc in (SH // 3, 2 * SH // 3):
            for y in range(yc - T // 2, yc - T // 2 + T):
                for x in range(0, T):
                    cell[y][x] = True
        return cell, T + 1
    for s in SEGS.get(ch, ""):
        for y in range(SH):
            for x in range(SW):
                if inside(x + 0.5, y + 0.5, polys[s]):
                    cell[y][x] = True
    return cell, w


def pack(cell, width):
    nbytes = (width + 7) // 8
    out = []
    for row in cell:
        v = 0
        for j in range(nbytes * 8):
            v = (v << 1) | (1 if j < len(row) and row[j] else 0)
        out += [(v >> (8 * (nbytes - 1 - k))) & 0xFF for k in range(nbytes)]
    return out


def c_bytes(data):
    lines = []
    for i in range(0, len(data), 16):
        lines.append("    " + " ".join(f"0x{b:02X}," for b in data[i:i + 16]))
    return "\n".join(lines)


def main():
    src = Path(sys.argv[1])
    dest = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parent.parent / "src/ui/fonts.c"
    parts = ["// Generated by tools/ui_fonts.py: do not edit. Small and medium are X11 misc-fixed 6x10 and 7x13B",
             "// (public domain, xorg/font/misc-misc); large is our own seven-segment design.",
             '#include "fonts.h"', ""]
    for name, file, desc in (("small", "6x10.bdf", "6x10"), ("medium", "7x13B.bdf", "7x13 bold")):
        w, h, asc, glyphs, missing = bdf_font(src / file)
        for m in missing:
            print(f"{file}: own glyph for {m}")
        data = [b for g in glyphs for b in pack(g, w)]
        parts += [f"static const uint8_t {name}_bits[] = {{", c_bytes(data), "};",
                  f"const gfx_font_t font_{name} = {{  // {desc}",
                  f"    .height = {h}, .width = {w}, .row_bytes = {(w + 7) // 8}, .spacing = 0, .ascent = {asc},",
                  f"    .extra = {len(EXTRAS)}, .bits = {name}_bits,", "};", ""]
    cells = [seg_glyph(c) for c in SEG_CHARS]
    data = [b for cell, _ in cells for b in pack(cell, SW)]
    widths = ", ".join(str(w) for _, w in cells)
    chars = SEG_CHARS.replace("\\", "\\\\")
    parts += ["static const uint8_t large_bits[] = {", c_bytes(data), "};",
              f"static const uint8_t large_widths[] = {{{widths}}};",
              f"const gfx_font_t font_large = {{  // seven segments, {SW}x{SH}",
              f"    .height = {SH}, .width = {SW}, .row_bytes = {(SW + 7) // 8}, .spacing = 5, .ascent = {SH},",
              f'    .chars = "{chars}", .widths = large_widths, .bits = large_bits,', "};", ""]
    dest.write_text("\n".join(parts))
    print(f"wrote {dest}")


if __name__ == "__main__":
    main()
