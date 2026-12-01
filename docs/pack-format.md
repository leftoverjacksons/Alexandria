# Alexandria Pack Format — Version 1.1

Status: **normative**. The converter (`converter/`) and the core library
(`core/`) implement this document. If they disagree with it, they are wrong.
Changes require a version bump (§9) and an entry in `DESIGN.md` §14.

## 1. Conventions

- All integers are **little-endian**, unsigned unless stated otherwise.
- `u8/u16/u32/u64` denote fixed-width unsigned integers.
- `uleb128` is unsigned LEB128: 7 data bits per byte, least significant group
  first, high bit set on all bytes except the last. A reader must reject
  values longer than 5 bytes when decoding into 32 bits.
- Offsets are byte offsets from the start of the volume file named.
- Text is UTF-8 without a byte-order mark and without NUL bytes.
- FourCC section types are four ASCII bytes stored in file order. For example,
  `"META"` is the bytes `4D 45 54 41`, which reads as the `u32` `0x4154454D`.

## 2. Files and volumes

A pack is one or more **volume files**:

| Volume | File name |
|---|---|
| 0 | `NAME.alx` |
| n ≥ 1 | `NAME.alx.n` (decimal, e.g. `wikimed.alx.1`) |

- Every volume file must be smaller than 2^31 bytes (2 GiB), so 32-bit signed
  `fseek` is sufficient on every target.
- Volume 0 holds the header, the section directory and all sections except
  possibly `BLOB` sections.
- Each volume n ≥ 1 starts with a volume header (§3.2) and contains one `BLOB`
  section.

## 3. Headers

### 3.1 Pack header (volume 0, offset 0, 64 bytes)

| Offset | Type | Field | Value / meaning |
|---|---|---|---|
| 0 | u8[8] | magic | `"ALXPACK\0"` |
| 8 | u16 | version_major | 1 |
| 10 | u16 | version_minor | 1 (1.0 packs: 0) |
| 12 | u32 | flags | 0 (reserved) |
| 16 | u32 | header_size | 64 |
| 20 | u32 | section_count | Number of section directory entries |
| 24 | u64 | section_dir_offset | Offset of the section directory in volume 0 |
| 32 | u32 | article_count | Number of entries in `ARTI` |
| 36 | u32 | title_count | Number of entries in `TIDX` |
| 40 | u32 | max_article_size | Largest uncompressed article body, in bytes |
| 44 | u16 | volume_count | ≥ 1 |
| 46 | u16 | reserved | 0 |
| 48 | u32 | main_article_id | Article to show as "Home", or `0xFFFFFFFF` |
| 52 | u32 | dir_crc32 | CRC-32 (IEEE 802.3, as zlib) of the section directory bytes |
| 56 | u8[8] | pack_uid | Random identifier; must match in every volume header |

### 3.2 Volume header (volumes n ≥ 1, offset 0, 32 bytes)

| Offset | Type | Field | Value |
|---|---|---|---|
| 0 | u8[8] | magic | `"ALXVOL\0\0"` |
| 8 | u16 | version_major | 1 |
| 10 | u16 | version_minor | 0 |
| 12 | u16 | volume_index | n |
| 14 | u16 | volume_count | Same as the pack header |
| 16 | u8[8] | pack_uid | Same as the pack header |
| 24 | u64 | reserved | 0 |

## 4. Section directory

The directory is an array of `section_count` entries of 32 bytes each, stored
in volume 0 at `section_dir_offset`:

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | type (FourCC) |
| 4 | u16 | volume |
| 6 | u16 | reserved (0) |
| 8 | u64 | offset (within that volume) |
| 16 | u64 | length (bytes) |
| 24 | u32 | crc32 of the section bytes (0 = not computed) |
| 28 | u32 | reserved (0) |

Readers must ignore section types they do not know. Required sections:
`META`, `STRS`, `ARTI`, `TIDX`, and at least one `BLOB`. `DICT` is required if
any article uses codec 2.

### 4.1 `META`: metadata

```
u32 count
repeat count:
    u16 key_len,   u8 key[key_len]
    u32 value_len, u8 value[value_len]
```

Defined keys (all optional, UTF-8):

| Key | Meaning |
|---|---|
| `title` | Human-readable pack title |
| `description` | One-line description |
| `language` | ISO 639-3 code, e.g. `eng` |
| `date` | Content snapshot date, `YYYY-MM-DD` |
| `source` | Origin, e.g. `en.wikipedia.org` |
| `license` | Licence of the content, e.g. `CC BY-SA 4.0` |
| `attribution` | Text the reader must be able to display |
| `source_file` | Source file name (e.g. the ZIM file) |
| `generator` | Converter name and version |
| `normalization` | Title-key normalisation version, currently `1` |

### 4.2 `STRS`: string pool

A concatenation of string records. A string is referenced by the offset of its
record from the start of the `STRS` section.

```
u16 len, u8 bytes[len]     (UTF-8, no terminator)
```

### 4.3 `ARTI`: article table

An array of `article_count` entries of 20 bytes each. The entry index is the
**article ID**, starting at 0.

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | blob_offset: offset of the compressed body within volume `volume` |
| 4 | u16 | volume |
| 6 | u8 | codec: 0 = stored, 1 = zstd frame, 2 = zstd frame using the `DICT` dictionary |
| 7 | u8 | flags (reserved, 0) |
| 8 | u32 | stored_size: bytes in the pack |
| 12 | u32 | body_size: bytes after decompression |
| 16 | u32 | title: `STRS` offset of the display title |

### 4.4 `TIDX`: title index

An array of `title_count` entries of 12 bytes each, **sorted** by:

1. key bytes, compared as unsigned bytes (`memcmp` order, where a shorter
   string that is a prefix of a longer one sorts first);
2. then canonical titles before aliases;
3. then article ID, ascending.

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | key: `STRS` offset of the normalised key (§5.1) |
| 4 | u32 | display: `STRS` offset of the title as written in the source |
| 8 | u32 | target: bits 0–30 = article ID; bit 31 = 1 if this entry is an alias (redirect) |

Every article has exactly one canonical entry. Aliases with the same key and
target as another entry are removed.

### 4.5 `WIDX`: word-start index (optional, since 1.1)

Same entry layout and sort order as `TIDX` (§4.4). There is one entry per
**canonical** title and per qualifying word position: the key is the suffix of
the title's key starting at word *i* ≥ 2 (the first word is already covered by
`TIDX`). A suffix is skipped if its first word is a single character or is in
this stop list:

`a an and as at by de del der des di du for from in into la le les of on or
the to with von van y`

`display` is the canonical display title. The alias bit is always 0. Entries
with equal key and target are stored once. The number of entries is the
section length divided by 12.

Example: *Acute myocardial infarction* yields the keys
`myocardial infarction` and `infarction`.

### 4.6 `DICT`: zstd dictionary

The raw bytes of a zstd dictionary, as produced by `zstd --train`.

### 4.7 `BLOB`: article bodies

Concatenated stored article bodies. Bodies are addressed only through `ARTI`.
A codec 1 or 2 body is exactly one zstd frame, and its content size field is
present.

## 5. Titles

### 5.1 Key normalisation (version 1)

Keys make search independent of case, diacritics and punctuation. The
converter applies these steps in order:

1. Unicode NFKD decomposition.
2. Remove all characters in general category `Mn` (combining marks).
3. Apply the Unicode `casefold` operation.
4. Transliterate: `æ→ae`, `œ→oe`, `ø→o`, `đ→d`, `ð→d`, `ł→l`, `þ→th`, `ı→i`.
5. Delete apostrophes: `'` (U+0027), `` ` `` (U+0060), `‘` (U+2018),
   `’` (U+2019) and `ʼ` (U+02BC).
6. Map each remaining character:
   - ASCII `a–z` and `0–9`: keep;
   - any other ASCII character: replace with a space;
   - non-ASCII letters and digits (Unicode categories L* and N*): keep;
   - any other non-ASCII character: replace with a space.
7. Collapse runs of spaces to one space and trim both ends.
8. If the result is empty, use the casefolded title with whitespace trimmed.

Examples:

| Title | Key |
|---|---|
| `Ménière's disease` | `menieres disease` |
| `Myocardial infarction` | `myocardial infarction` |
| `COVID-19` | `covid 19` |
| `α-Synuclein` | `α synuclein` |

**Query normalisation on devices.** A reader must apply the same rules to
queries. Version 1 readers are required to implement them only for ASCII
input, as in step 5's ASCII apostrophes plus step 6 and step 7. Non-ASCII
query bytes are passed through unchanged, so that queries already in key form
still match.

### 5.2 Prefix search

To search for a normalised query `q`, binary-search `TIDX` for the first entry
whose key ≥ `q`. Then read forward while each key starts with `q`. Because of
the sort order, an exact match comes first.

### 5.3 Word search

The same procedure applied to `WIDX` finds titles that contain a word
starting with `q`. A reader typically shows `TIDX` matches first and then
`WIDX` matches whose article is not already listed.

## 6. Article body encoding

A decompressed body is a UTF-8 text stream with embedded opcodes in the byte
range `0x01–0x1F`. The converter guarantees:

- the stream contains no other bytes in `0x00–0x1F`;
- text is whitespace-normalised: there are no tabs, leading or trailing spaces
  in a block, or double spaces (except inside PREFORMATTED blocks);
- a non-empty stream begins with a `BLOCK` opcode.

An article whose source had no usable content has an empty body
(`body_size` 0). Readers show it as an empty article.

| Byte | Name | Operands | Meaning |
|---|---|---|---|
| `0x01` | BLOCK | u8 type, u8 param | Ends the previous block and starts a new one |
| `0x02` | BOLD_ON | | |
| `0x03` | BOLD_OFF | | |
| `0x04` | ITALIC_ON | | |
| `0x05` | ITALIC_OFF | | |
| `0x06` | LINK_START | uleb128 article_id | Following text links to the article |
| `0x07` | LINK_END | | |
| `0x08` | CELL | | Separates table cells within a TABLE_ROW block |
| `0x0A` | LINE_BREAK | | Hard line break within a block |
| `0x10` | SUP_ON | | Superscript |
| `0x11` | SUP_OFF | | |
| `0x12` | SUB_ON | | Subscript |
| `0x13` | SUB_OFF | | |
| `0x1E` | EXT | u8 ext_type, uleb128 len, u8 data[len] | Extension. Readers skip unknown `ext_type` values. |

All other bytes in `0x01–0x1F` are reserved. A version 1.x reader that meets a
reserved byte must stop decoding that article and report it as corrupt. The
other articles are unaffected.

Formatting opcodes are balanced within a block. A reader must still tolerate
unbalanced ones by resetting styles at every BLOCK.

### 6.1 Block types

| Type | Name | Param |
|---|---|---|
| 1 | PARAGRAPH | 0 |
| 2 | HEADING | Level 2–6 (the article title is level 1 and is not in the body) |
| 3 | LIST_ITEM | Bits 0–6 = depth (1 = top level); bit 7 = ordered list |
| 4 | TABLE_ROW | Bit 0 = header row |
| 5 | QUOTE | 0 |
| 6 | PREFORMATTED | 0 (`LINE_BREAK` marks original newlines) |
| 7 | CAPTION | 0 (table caption) |
| 8 | NOTE | 0 (hatnote, e.g. "Not to be confused with…") |
| 9 | DEF_TERM | 0 |
| 10 | DEF_DESC | 0 |

Readers render unknown block types as PARAGRAPH.

### 6.2 Extension types (`EXT`)

Reserved for future versions, for example images (Phase 3). There are no
extension types in 1.0.

## 7. Content simplification (informative)

The converter drops the following:

- citation markers and reference lists;
- navigation boxes, maintenance banners and edit links;
- scripts and styles;
- hidden elements and media;
- the sections *References*, *Notes*, *Citations*, *Sources*,
  *Bibliography*, *Further reading* and *External links*.

Links whose targets are not articles in the same pack are replaced by their
plain text. The list of removals is configured in
`converter/alexandria_convert/html2tok.py`.

## 8. Integrity

- `dir_crc32` protects the section directory.
- Section CRCs are optional (0 = not computed). The `alx verify` command
  checks them.
- A reader must check bounds before trusting any offset. Every offset and
  length must fall inside its section or volume, and `body_size` must not
  exceed `max_article_size`.

## 9. Versioning

- **Minor version:** compatible additions, such as a new section type, an
  extension type or a metadata key. Older readers still work.
- **Major version:** incompatible change. Readers reject a major version they do
  not know.
