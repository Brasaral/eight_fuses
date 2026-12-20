#!/usr/bin/env python3
"""Decode the original game's graphics into PNGs.

The original assets are NOT part of this project; each player supplies their own
copy of the game. Usage:

    python3 tools/decode_assets.py <path-to-dyna-folder> <output-folder>

Formats handled:
  * GFX/*.IMG  - Deluxe Paint IFF ILBM (8 bitplanes, ByteRun1). Most files have
                 the first 16 bytes ("FORM"<size>"ILBM""BMHD") overwritten with
                 'X' as light obfuscation, so chunks are parsed from offset 12
                 and the BMHD tag is not checked.
  * PIC + PAL  - raw 320x200 8-bit chunky image; PAL is a text palette
                 ("index r g b", VGA 6-bit components).
"""
import struct
import sys
from pathlib import Path

from PIL import Image


def byterun1(data: bytes, expected: int) -> bytes:
    out = bytearray()
    i = 0
    n = len(data)
    while len(out) < expected and i < n:
        c = data[i]
        i += 1
        if c < 128:
            out += data[i:i + c + 1]
            i += c + 1
        elif c > 128:
            out += bytes([data[i]]) * (257 - c)
            i += 1
        # c == 128: no-op
    return bytes(out[:expected])


def read_chunks(buf: bytes):
    """Yield (name, payload) for chunks after the FORM/ILBM header."""
    pos = 12
    first = True
    while pos + 8 <= len(buf):
        name = buf[pos:pos + 4]
        size = struct.unpack(">I", buf[pos + 4:pos + 8])[0]
        if first:
            name = b"BMHD"  # tag may be masked with 'XXXX'
            first = False
        payload = buf[pos + 8:pos + 8 + size]
        yield name.decode("latin-1"), payload
        pos += 8 + size + (size & 1)


def decode_ilbm(path: Path) -> Image.Image:
    buf = path.read_bytes()
    w = h = planes = comp = 0
    palette = None
    body = None
    for name, data in read_chunks(buf):
        if name == "BMHD":
            w, h, _x, _y, planes, _mask, comp = struct.unpack(">HHhhBBB", data[:11])
        elif name == "CMAP":
            palette = data
        elif name == "BODY":
            body = data
    if body is None:
        raise ValueError(f"{path}: no BODY chunk")

    row_bytes = ((w + 15) // 16) * 2
    total = row_bytes * planes * h
    raw = byterun1(body, total) if comp == 1 else body[:total]

    pixels = bytearray(w * h)
    for y in range(h):
        base = y * row_bytes * planes
        for p in range(planes):
            plane = raw[base + p * row_bytes: base + (p + 1) * row_bytes]
            bit = 1 << p
            for x in range(w):
                if plane[x >> 3] & (0x80 >> (x & 7)):
                    pixels[y * w + x] |= bit

    img = Image.frombytes("P", (w, h), bytes(pixels))
    if palette:
        img.putpalette(palette[:768].ljust(768, b"\0"))
    return img


def decode_pic(pic: Path, pal: Path) -> Image.Image:
    img = Image.frombytes("P", (320, 200), pic.read_bytes()[:64000])
    pal_bytes = bytearray(768)
    for line in pal.read_text().splitlines():
        parts = line.split()
        if len(parts) == 4:
            i, r, g, b = map(int, parts)
            pal_bytes[i * 3:i * 3 + 3] = bytes(min(255, v * 255 // 63) for v in (r, g, b))
    img.putpalette(bytes(pal_bytes))
    return img


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    dst.mkdir(parents=True, exist_ok=True)
    for f in sorted((src / "GFX").glob("*.IMG")):
        img = decode_ilbm(f)
        img.save(dst / f"{f.stem}.png")
        print(f"{f.name}: {img.size[0]}x{img.size[1]}")
    if (src / "PIC").exists() and (src / "PAL").exists():
        decode_pic(src / "PIC", src / "PAL").save(dst / "PIC.png")
        print("PIC: 320x200")


if __name__ == "__main__":
    main()
