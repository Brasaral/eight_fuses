#!/usr/bin/env python3
"""Cut decoded sheets into individual sprite PNGs using data/sprites.json.

    python3 tools/extract_sprites.py <decoded-dir> <out-dir> [--preview preview.png]

Produces <out-dir>/<group>/<name>_<frame>.png (RGBA, transparent indices keyed
out) and optionally a labeled preview atlas for checking the map by eye.
"""
import argparse
import json
from pathlib import Path

from PIL import Image, ImageDraw

MAP = Path(__file__).resolve().parent.parent / "data" / "sprites.json"


def frames(g):
    names = g.get("names")
    for i in range(g["count"]):
        c = g["frames"][i] if "frames" in g else g.get("start", 0) + i
        x = g["x"] + (c % g["cols"]) * g["px"]
        y = g["y"] + (c // g["cols"]) * g["py"]
        label = names[i] if names else f"{i:02d}"
        yield label, (x, y, x + g["w"], y + g["h"])


def cut(sheet: Image.Image, box, transparent):
    tile = sheet.crop(box)
    rgba = tile.convert("RGBA")
    if transparent:
        idx = tile.load()
        px = rgba.load()
        for yy in range(tile.height):
            for xx in range(tile.width):
                if idx[xx, yy] in transparent:
                    px[xx, yy] = (0, 0, 0, 0)
    return rgba


def all_grids(spec):
    layout = spec["tileset_layout"]
    for world, sheet in layout["sheets"].items():
        for name, g in layout["grids"].items():
            if not name.startswith("_"):  # "_x": a comment
                yield world, sheet, name, g
    for sheet, s in spec["sheets"].items():
        for name, g in s["grids"].items():
            yield f"sheet{sheet}", sheet, name, g


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("decoded")
    ap.add_argument("out")
    ap.add_argument("--preview")
    a = ap.parse_args()
    spec = json.loads(MAP.read_text())
    src, out = Path(a.decoded), Path(a.out)
    cache = {}
    rows = []
    for group, sheet, name, g in all_grids(spec):
        im = cache.setdefault(sheet, Image.open(src / f"{sheet}.png"))
        tr = set(g.get("transparent", []))
        d = out / group
        d.mkdir(parents=True, exist_ok=True)
        cells = []
        for label, box in frames(g):
            spr = cut(im, box, tr)
            spr.save(d / f"{name}_{label}.png")
            cells.append(spr)
        rows.append((f"{group}/{name}", cells))
    print(f"wrote {sum(len(c) for _, c in rows)} sprites to {out}")

    if a.preview:
        Z, pad, lw = 3, 4, 170
        width = lw + max(sum(c.width * Z + pad for c in cells) for _, cells in rows)
        height = sum(max(c.height for c in cells) * Z + pad for _, cells in rows)
        sheet = Image.new("RGB", (width, height), (40, 40, 48))
        d = ImageDraw.Draw(sheet)
        y = 0
        for label, cells in rows:
            d.text((2, y + 2), label, fill=(230, 230, 230))
            x = lw
            for c in cells:
                bgc = Image.new("RGBA", c.size, (255, 0, 255, 255))
                bgc.alpha_composite(c)
                sheet.paste(bgc.convert("RGB").resize((c.width * Z, c.height * Z), Image.NEAREST), (x, y))
                x += c.width * Z + pad
            y += max(c.height for c in cells) * Z + pad
        sheet.save(a.preview)


if __name__ == "__main__":
    main()
