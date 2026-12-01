# Alexandria

An offline reference library built for conditions where networks, grid power
and ordinary consumer electronics are not available.

Alexandria converts open content (starting with Wikipedia's medical articles
via Kiwix) into a compact, read-only **pack** format, and provides a portable
C99 library that searches and reads packs on very small hardware. The planned
targets are:

1. a desktop simulator (for development),
2. old Android phones in single-purpose "appliance" mode, and
3. a dedicated ESP32-S3 handheld with a colour e-paper display, a single
   sealed rotary control, USB-C charging and months of standby.

**Read [`DESIGN.md`](DESIGN.md) first.** It holds the goals, architecture,
roadmap, risks and decision log. The pack format is specified in
[`docs/pack-format.md`](docs/pack-format.md).

## Status

Phase 1 (backend) is in progress. What exists:

- `converter/`: Python converter from Kiwix ZIM files to packs, plus a
  reference reader.
- `core/`: C99 library to open packs, search titles (including redirects),
  load articles and iterate their tokens.
- `tools/alx`: command-line inspector and terminal reader.
- Tests that convert synthetic ZIM files and check that the Python and C
  readers agree byte for byte.

## Quick start

Requirements: Python ≥ 3.10, a C99 compiler, CMake ≥ 3.16, libzstd
(e.g. `apt install libzstd-dev`).

```sh
# Converter
python3 -m venv .venv
.venv/bin/pip install -e 'converter[test]'

# Core library and CLI
cmake -S . -B build
cmake --build build
ctest --test-dir build

# Cross-language tests (uses build/alx)
.venv/bin/python -m pytest converter/tests

# Build a pack from a Kiwix ZIM (e.g. WikiMed from download.kiwix.org/zim/wikipedia/)
.venv/bin/python -m alexandria_convert convert \
    wikipedia_en_medicine_nopic_2026-10.zim wikimed.alx

# Read it
./build/alx info   wikimed.alx
./build/alx search wikimed.alx "heart att"
./build/alx show   wikimed.alx "Myocardial infarction"
./build/alx verify wikimed.alx
./build/alx bench  wikimed.alx
```

## Licences

- Code: MIT ([`LICENSE`](LICENSE)).
- Content: packs built from Wikipedia are CC BY-SA 4.0, and packs inherit the
  licence of their source. Each pack records its source, date and licence in
  its metadata. Packs are not stored in this repository.

## Medical content notice

Wikipedia is not a clinical reference. Use it as background information, not as
a substitute for trained medical judgement or authoritative clinical
guidelines.
