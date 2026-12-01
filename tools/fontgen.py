#!/usr/bin/env python3
"""Rasterise TrueType fonts into an Alexandria font set (.alf).

    python tools/fontgen.py --profile sans-m -o assets/fonts/sans-m.alf

The format is specified in docs/font-format.md. Glyphs are stored as 4-bit
coverage (alpha) bitmaps; the renderer maps coverage onto whatever palette the
display has, so one font set serves monochrome, greyscale and colour panels.

Requires Pillow and fontTools.
"""

from __future__ import annotations

import argparse
import struct
import sys

from fontTools.ttLib import TTFont
from PIL import ImageFont

DEJAVU = "/usr/share/fonts/truetype/dejavu/"
FAMILIES = {
    "sans": {
        "regular": DEJAVU + "DejaVuSans.ttf",
        "bold": DEJAVU + "DejaVuSans-Bold.ttf",
        "italic": DEJAVU + "DejaVuSans-Oblique.ttf",
        "bold_italic": DEJAVU + "DejaVuSans-BoldOblique.ttf",
    },
    "serif": {
        "regular": DEJAVU + "DejaVuSerif.ttf",
        "bold": DEJAVU + "DejaVuSerif-Bold.ttf",
        "italic": DEJAVU + "DejaVuSerif-Italic.ttf",
        "bold_italic": DEJAVU + "DejaVuSerif-BoldItalic.ttf",
    },
    "condensed": {
        "regular": DEJAVU + "DejaVuSansCondensed.ttf",
        "bold": DEJAVU + "DejaVuSansCondensed-Bold.ttf",
        "italic": DEJAVU + "DejaVuSansCondensed-Oblique.ttf",
        "bold_italic": DEJAVU + "DejaVuSansCondensed-BoldOblique.ttf",
    },
}

# Face roles (must match enum alx_font_role in core/include/alx/font.h).
ROLES = ["body", "bold", "italic", "bold_italic", "small", "small_bold",
         "h2", "h3", "title", "ui", "ui_bold"]
ROLE_STYLE = {"body": "regular", "bold": "bold", "italic": "italic",
              "bold_italic": "bold_italic", "small": "regular", "small_bold": "bold",
              "h2": "bold", "h3": "bold", "title": "bold", "ui": "regular",
              "ui_bold": "bold"}

# Pixel sizes per role. "m" targets ~120-130 ppi panels (e.g. 7.3" 800x480).
PROFILES = {
    "s": dict(body=16, bold=16, italic=16, bold_italic=16, small=12, small_bold=12,
              h2=21, h3=18, title=24, ui=16, ui_bold=16),
    "m": dict(body=20, bold=20, italic=20, bold_italic=20, small=15, small_bold=15,
              h2=26, h3=22, title=30, ui=20, ui_bold=20),
    "l": dict(body=28, bold=28, italic=28, bold_italic=28, small=21, small_bold=21,
              h2=36, h3=31, title=42, ui=28, ui_bold=28),
    "xl": dict(body=40, bold=40, italic=40, bold_italic=40, small=30, small_bold=30,
               h2=52, h3=45, title=60, ui=40, ui_bold=40),
}

# Code point ranges (only those present in the font are kept). Body faces get
# the full repertoire; heading faces a smaller one (the renderer falls back to
# the bold body face for anything missing).
SYMBOLS = [0x2605, 0x2606, 0x2610, 0x2611, 0x2612, 0x2620, 0x2622, 0x2623, 0x2640,
           0x2642, 0x26A0, 0x26A1, 0x2713, 0x2714, 0x2717, 0x2718, 0x2731, 0x2764]
RANGES_HEAD = [
    (0x0020, 0x007E),  # ASCII
    (0x00A0, 0x00FF),  # Latin-1 supplement
    (0x0100, 0x017F),  # Latin extended A
    (0x0370, 0x03FF),  # Greek
    (0x2010, 0x2027),  # dashes, quotes, bullets, ellipsis
    (0x2190, 0x2193),  # arrows ←↑→↓
    (0xFFFD, 0xFFFD),  # replacement character
]
RANGES_FULL = RANGES_HEAD + [
    (0x0180, 0x024F),  # Latin extended B
    (0x2000, 0x206F),  # general punctuation
    (0x2070, 0x209F),  # super/subscripts
    (0x20A0, 0x20BF),  # currency
    (0x2100, 0x214F),  # letterlike symbols (℃ № ™ Ω)
    (0x2150, 0x218F),  # number forms (fractions)
    (0x2190, 0x21FF),  # arrows
    (0x2200, 0x22FF),  # mathematical operators
    (0x2300, 0x232F),  # misc technical (⌀ ⌫ etc.)
    (0x25A0, 0x25FF),  # geometric shapes
] + [(cp, cp) for cp in SYMBOLS]
HEADING_ROLES = {"h2", "h3", "title"}
# Roles that reuse another face are not stored (see docs/font-format.md §4).
OMITTED_ROLES = {"ui", "ui_bold"}


MAGIC = b"ALXFONT\0"
VERSION = 1
HEADER = struct.Struct("<8sHHI")          # 16 bytes
FACE = struct.Struct("<BBBBhhhhIIIIII")   # 36 bytes
RANGE = struct.Struct("<IHHI")            # 12 bytes
GLYPH = struct.Struct("<IBBbbBBBB")       # 12 bytes
assert (HEADER.size, FACE.size, RANGE.size, GLYPH.size) == (16, 36, 12, 12)


def rasterise_face(path: str, size: int, ranges):
    ttf = TTFont(path, lazy=True)
    cmap = ttf.getBestCmap()
    font = ImageFont.truetype(path, size, layout_engine=ImageFont.Layout.BASIC)
    ascent, descent = font.getmetrics()
    cps = sorted({cp for lo, hi in ranges for cp in range(lo, hi + 1) if cp in cmap})
    glyphs = []
    bitmap = bytearray()
    for cp in cps:
        ch = chr(cp)
        advance = int(round(font.getlength(ch)))
        mask, (ox, oy) = font.getmask2(ch, mode="L", anchor="ls")
        w, h = mask.size
        if w == 0 or h == 0 or cp == 0x20:
            w = h = 0
            ox = oy = 0
        if w > 255 or h > 255 or not -128 <= ox <= 127 or not -128 <= oy <= 127 or advance > 255:
            raise SystemExit(f"glyph U+{cp:04X} too large at {size}px")
        off = len(bitmap)
        if w and h:
            data = [mask.getpixel((x, y)) for y in range(h) for x in range(w)]
            for y in range(h):
                row = data[y * w:(y + 1) * w]
                for x in range(0, w, 2):
                    hi = (row[x] * 15 + 127) // 255
                    lo = (row[x + 1] * 15 + 127) // 255 if x + 1 < w else 0
                    bitmap.append((hi << 4) | lo)
        glyphs.append((cp, off, w, h, ox, oy, advance))
    return ascent, descent, glyphs, bytes(bitmap)


def make_ranges(glyphs):
    ranges = []
    for i, g in enumerate(glyphs):
        cp = g[0]
        if ranges and ranges[-1][0] + ranges[-1][1] == cp and ranges[-1][1] < 0xFFFF:
            ranges[-1][1] += 1
        else:
            ranges.append([cp, 1, i])
    return ranges


def build(profile: str, family: str) -> bytes:
    sizes = PROFILES[profile]
    fam = FAMILIES[family]
    faces = []
    for role_id, role in enumerate(ROLES):
        if role in OMITTED_ROLES:
            continue
        size = sizes[role]
        ranges = RANGES_HEAD if role in HEADING_ROLES else RANGES_FULL
        asc, desc, glyphs, bitmap = rasterise_face(fam[ROLE_STYLE[role]], size, ranges)
        line_height = int(round((asc + desc) * 1.15))
        faces.append((role_id, size, asc, desc, line_height, glyphs, bitmap))
        print(f"  {role:<12} {size:>3}px  {len(glyphs)} glyphs  {len(bitmap) / 1024:.0f} KB",
              file=sys.stderr)

    out = bytearray(HEADER.pack(MAGIC, VERSION, len(faces), 0))
    dir_off = len(out)
    out += b"\0" * (FACE.size * len(faces))
    entries = []
    for role_id, size, asc, desc, lh, glyphs, bitmap in faces:
        ranges = make_ranges(glyphs)
        range_off = len(out)
        for first, count, gi in ranges:
            out += RANGE.pack(first, count, 0, gi)
        glyph_off = len(out)
        for cp, off, w, h, ox, oy, adv in glyphs:
            out += GLYPH.pack(off, w, h, ox, oy, adv, 0, 0, 0)
        while len(out) % 4:
            out.append(0)
        bitmap_off = len(out)
        out += bitmap
        while len(out) % 4:
            out.append(0)
        entries.append(FACE.pack(role_id, size, 4, 0, asc, desc, lh, 0,
                                 len(ranges), range_off, len(glyphs), glyph_off,
                                 bitmap_off, len(bitmap)))
    out[dir_off:dir_off + FACE.size * len(faces)] = b"".join(entries)
    return bytes(out)


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--profile", default="m", choices=sorted(PROFILES))
    p.add_argument("--family", default="sans", choices=sorted(FAMILIES))
    p.add_argument("-o", "--output", required=True)
    a = p.parse_args()
    data = build(a.profile, a.family)
    with open(a.output, "wb") as f:
        f.write(data)
    print(f"wrote {a.output}: {len(data) / 1024:.0f} KB", file=sys.stderr)


if __name__ == "__main__":
    main()
