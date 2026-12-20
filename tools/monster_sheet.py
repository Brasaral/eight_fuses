#!/usr/bin/env python3
"""Draw a reference sheet of the co-op monsters, world by world.

Uses the player's own copy of the original game (never shipped with the
project) and the project's own tables, so the sheet always matches the code:

  * src/core/monsters.hpp  - kMonsterKinds (speed, hit points, behaviour, points)
  * src/core/monsters.cpp  - the stage table (who appears on which stage)
  * data/sprites.json      - which cells of GFX/04.IMG are each monster's frames

Usage:
    python3 tools/monster_sheet.py <path-to-dyna-folder> <output.png>
"""
import json
import re
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
from decode_assets import decode_ilbm  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SCALE = 2
STAGES_PER_WORLD = 4


def monster_kinds():
    src = (ROOT / "src/core/monsters.hpp").read_text()
    rows = re.findall(r'\{"(\w+)",\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(true|false),'
                      r'\s*(\d+)\},\s*//\s*([^:\n]*)', src)
    return [dict(name=n, speed=int(s), hp=int(h), turn=int(t), chase=int(c), back=int(r), bricks=b == "true",
                 points=int(p), orig=o.strip())
            for n, s, h, t, c, r, b, p, o in rows]


def world_lists():
    """Per world: [(kind index, first stage)] in order of first appearance."""
    hpp = (ROOT / "src/core/monsters.hpp").read_text()
    ids = re.sub(r"//[^\n]*", "", re.search(r"enum MonsterId[^{]*\{([^}]*)\}", hpp).group(1))
    index = {name.strip(): i for i, name in enumerate(n for n in ids.split(",") if n.strip())}
    src = (ROOT / "src/core/monsters.cpp").read_text()
    stages = re.findall(r"\{I::\w+,\s*\{\{(.*?)\}\}\}", src)
    worlds = []
    for w in range(len(stages) // STAGES_PER_WORLD):
        seen = []
        for st in range(STAGES_PER_WORLD):
            for name in re.findall(r"\{(\w+),\s*\d+\}", stages[w * STAGES_PER_WORLD + st]):
                if index[name] not in [k for k, _ in seen]:
                    seen.append((index[name], st + 1))
        worlds.append(seen)
    return worlds


def frames(sheet, grid):
    out = []
    for i in range(grid["count"]):
        c = grid.get("start", 0) + i
        x = grid["x"] + (c % grid["cols"]) * grid["px"]
        y = grid["y"] + (c // grid["cols"]) * grid["py"]
        img = sheet.crop((x, y, x + grid["w"], y + grid["h"]))
        mask = img.point(lambda v: 0 if v in grid.get("transparent", []) else 255).convert("L")
        rgba = img.convert("RGBA")
        rgba.putalpha(mask)
        out.append(rgba.resize((grid["w"] * SCALE, grid["h"] * SCALE), Image.NEAREST))
    return out


def font(size):
    for name in ("DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "arial.ttf"):
        try:  # a font with Czech letters for the original names
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    try:
        return ImageFont.load_default(size=size)
    except TypeError:  # Pillow < 10.1
        return ImageFont.load_default()


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    dyna, out = Path(sys.argv[1]), Path(sys.argv[2])
    gfx = next(p for p in dyna.iterdir() if p.name.upper() == "GFX")

    def sheet(n):
        return decode_ilbm(next(p for p in gfx.iterdir() if p.name.upper() == f"{n}.IMG"))

    spec = json.loads((ROOT / "data/sprites.json").read_text())
    grids = spec["sheets"]["04"]["grids"]
    monsters = sheet("04")
    kinds = monster_kinds()
    worlds = world_lists()
    world_sheets = spec["tileset_layout"]["sheets"]

    fw = 16 * SCALE + 4  # frame pitch
    card_w = 11 * fw + 16
    card_h = 18 * SCALE + 64
    margin, label_w = 16, 110
    per_row = 3
    width = label_w + per_row * (card_w + 10) + margin
    rows = [(len(k) + per_row - 1) // per_row for k in worlds]
    height = 70 + sum(r * card_h + 12 for r in rows) + 50

    img = Image.new("RGB", (width, height), (24, 26, 48))
    d = ImageDraw.Draw(img)
    big, mid, small = font(26), font(15), font(12)
    d.text((margin, 18), "EIGHT FUSES CO-OP MONSTERS BY WORLD", font=big, fill=(255, 220, 80))
    d.text((margin, 50), "walk frames (facing down for those that face 4 ways) | death frames, then the shared puff.  speed in px/s (players start at 60).  "
                         "'from stage N': first stage of the world where it can appear.",
           font=small, fill=(150, 160, 190))

    y = 72
    for w, kind_ids in enumerate(worlds, start=1):
        n_rows = rows[w - 1]
        # the world's floor tile behind the row
        floor = sheet(world_sheets[f"world{w}"]).crop((0, 0, 16, 16)).convert("RGB").resize((16 * SCALE, 16 * SCALE),
                                                                                           Image.NEAREST)
        row = Image.new("RGB", (width - 2 * margin, card_h * n_rows))
        for tx in range(0, row.width, floor.width):
            for ty in range(0, row.height, floor.height):
                row.paste(floor, (tx, ty))
        img.paste(row, (margin, y))
        d.rectangle((margin, y, margin + label_w - 14, y + card_h * n_rows), fill=(16, 22, 48))
        d.text((margin + 10, y + 12), f"WORLD {w}", font=mid, fill=(255, 220, 80))
        d.text((margin + 10, y + 34), f"stages {w}-1..{w}-{STAGES_PER_WORLD}", font=small, fill=(150, 160, 190))

        y0 = y
        for pos, (k, first) in enumerate(kind_ids):
            x = margin + label_w + (pos % per_row) * (card_w + 10)
            y = y0 + (pos // per_row) * card_h
            kd = kinds[k]
            if f"monster_{kd['name']}" not in grids and f"monster_{kd['name']}_down" not in grids:
                continue  # a boss stage's kind, drawn from the world's own sheet
            d.rectangle((x, y + 4, x + card_w, y + card_h - 4), fill=(16, 22, 48))
            faces = f"monster_{kd['name']}_down" in grids
            walk = frames(monsters, grids[f"monster_{kd['name']}" + ("_down" if faces else "")])
            die = frames(monsters, grids[f"monster_{kd['name']}_die"]) + frames(monsters, grids["monster_die_tail"])
            fx = x + 8
            for f in walk:
                img.paste(f, (fx, y + 8), f)
                fx += fw
            d.line((fx + 1, y + 10, fx + 1, y + 8 + 18 * SCALE), fill=(90, 100, 140))
            fx += 6
            for f in die:
                img.paste(f, (fx, y + 8), f)
                fx += fw
            ty = y + 12 + 18 * SCALE
            d.text((x + 8, ty), kd["name"].upper(), font=mid, fill=(255, 255, 255))
            d.text((x + 110, ty + 2), f"({kd['orig']})  from stage {w}-{first}", font=small, fill=(140, 230, 140))
            traits = [f"speed {kd['speed'] * 60 // 16}", f"{kd['hp']} hit" + ("s" if kd["hp"] > 1 else ""),
                      f"turns {kd['turn'] // 10}%"]
            if kd["back"]:
                traits.append(f"back {kd['back'] // 10}%")
            if kd["chase"]:
                traits.append(f"chases {kd['chase'] // 10}%")
            if kd["bricks"]:
                traits.append("through bricks")
            if faces:
                traits.append("4 ways")
            traits.append(f"{kd['points']} pts")
            d.text((x + 8, ty + 20), "  ".join(traits), font=small, fill=(200, 200, 220))
        y = y0 + n_rows * card_h + 12

    d.text((margin, y + 8), "Sprites from your own copy of the game (GFX/04.IMG). Do not share this image.",
           font=small, fill=(150, 160, 190))
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)
    print(f"wrote {out} ({width}x{height})")


if __name__ == "__main__":
    main()
