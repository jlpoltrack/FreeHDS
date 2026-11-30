#!/usr/bin/env python3
"""Before/after sheet of the ui_preview PNGs that differ between two preview folders (needs Pillow).

    python tools/preview_diff.py <before_dir> <after_dir> <out.png>    # one row per changed screen
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw


def main():
    before, after, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    names = sorted(p.name for p in after.glob("*.png")
                   if (before / p.name).exists() and (before / p.name).read_bytes() != p.read_bytes())
    if not names:
        print("no preview changed")
        return 0
    w, h, label, gap = 320, 240, 18, 8
    sheet = Image.new("RGB", (2 * w + 3 * gap, len(names) * (h + label + gap) + gap), "white")
    draw = ImageDraw.Draw(sheet)
    for i, name in enumerate(names):
        y = gap + i * (h + label + gap)
        for j, (tag, d) in enumerate((("before", before), ("after", after))):
            x = gap + j * (w + gap)
            draw.text((x, y), f"{name}: {tag}", fill="black")
            sheet.paste(Image.open(d / name).convert("RGB").resize((w, h)), (x, y + label))
    sheet.save(out)
    print(f"{len(names)} changed: {', '.join(names)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
