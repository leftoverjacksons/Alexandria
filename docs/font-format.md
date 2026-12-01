# Alexandria Font Set Format — Version 1

Status: **normative**. `tools/fontgen.py` writes this format, and
`core/src/font.c` reads it.

A font set (`*.alf`) holds pre-rasterised glyph bitmaps for each typographic
role the reader uses. It is loaded whole into RAM (PSRAM on the device), so
glyph lookup requires no I/O. Rasterising once on a PC means the device needs
no TrueType engine and gives identical output on every platform.

All integers are little-endian.

## 1. Header (16 bytes)

| Offset | Type | Field |
|---|---|---|
| 0 | u8[8] | magic `"ALXFONT\0"` |
| 8 | u16 | version (1) |
| 10 | u16 | face_count |
| 12 | u32 | reserved (0) |

The face directory follows immediately: `face_count` entries of 36 bytes.

## 2. Face entry (36 bytes)

| Offset | Type | Field |
|---|---|---|
| 0 | u8 | role (§4) |
| 1 | u8 | pixel size (em size used for rasterising) |
| 2 | u8 | bits per pixel of the coverage bitmaps (version 1: 4) |
| 3 | u8 | flags (0) |
| 4 | i16 | ascent (pixels above the baseline, positive) |
| 6 | i16 | descent (pixels below the baseline, positive) |
| 8 | i16 | line_height (recommended baseline-to-baseline distance) |
| 10 | i16 | reserved |
| 12 | u32 | range_count |
| 16 | u32 | range_offset (from the start of the file) |
| 20 | u32 | glyph_count |
| 24 | u32 | glyph_offset |
| 28 | u32 | bitmap_offset |
| 32 | u32 | bitmap_length |

### 2.1 Ranges (12 bytes each, sorted by `first`, non-overlapping)

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | first code point |
| 4 | u16 | count |
| 6 | u16 | reserved |
| 8 | u32 | index of the glyph for `first` |

Code point `cp` in `[first, first + count)` maps to glyph
`index + (cp − first)`.

### 2.2 Glyphs (12 bytes each)

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | bitmap offset, relative to `bitmap_offset` |
| 4 | u8 | width (pixels) |
| 5 | u8 | height (pixels) |
| 6 | i8 | x offset from the pen position to the bitmap's left edge |
| 7 | i8 | y offset from the baseline to the bitmap's top edge (negative = above) |
| 8 | u8 | advance (pixels) |
| 9 | u8[3] | reserved |

### 2.3 Bitmaps

The bitmaps are 4-bit coverage values: 0 is transparent and 15 is full ink.
Rows are stored top to bottom, two pixels per byte with the high nibble first.
Each row is padded to a whole byte, so a row takes `ceil(width / 2)` bytes.

## 3. Rendering

For each pair of foreground and background palette colours, the renderer
precomputes the nearest palette colour for each of the 16 coverage levels.
The effect depends on the palette:

- **Two-colour palette:** glyphs are thresholded.
- **Palette with greys:** glyphs are anti-aliased.
- **Colour palette (e.g. Spectra 6):** blends fall back to the nearest of the
  available colours.

## 4. Roles

| Role | Name | Used for | Fallback if absent |
|---|---|---|---|
| 0 | body | Body text | (required) |
| 1 | bold | Bold text, table header cells | body |
| 2 | italic | Italic text, notes, captions | body |
| 3 | bold_italic | | bold |
| 4 | small | Superscript, subscript, status bar | body |
| 5 | small_bold | | small |
| 6 | h2 | Section headings | bold |
| 7 | h3 | Subsection headings | bold |
| 8 | title | Article title | h2 |
| 9 | ui | Menus and lists | body |
| 10 | ui_bold | Selected menu items | bold |

**Glyph fallback:** if a face lacks a code point, the renderer tries that
face's role fallback chain down to `body`. If no face has the code point, it
uses U+FFFD, then `?`.
