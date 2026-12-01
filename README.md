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

Phase 1 (backend) is done. Phase 2 (simulator) is implemented and ready for
hands-on evaluation; see the roadmap in `DESIGN.md` §3.

| Path | Contents |
|---|---|
| `converter/` | Python ZIM → pack converter and reference reader |
| `core/` | C99 library: packs, title and word search, fonts, layout, display profiles, the reader UI |
| `sim/` | `alx-sim`: SDL2 simulator with e-paper refresh emulation, plus a headless scripted mode |
| `tools/` | `alx` (inspect/read packs), `alx-shot` (render a page to PNG), `fontgen.py` |
| `scripts/build-pack.sh` | Download, verify, convert and check a pack in one command |

## Quick start

Requirements: Python ≥ 3.10, a C99 compiler, CMake ≥ 3.16, libzstd, and SDL2
for the interactive simulator. On Debian/Ubuntu:
`apt install build-essential cmake libzstd-dev libsdl2-dev python3-venv`.
On macOS: `brew install cmake pkg-config zstd sdl2`.

```sh
# Converter
python3 -m venv .venv
.venv/bin/pip install -e 'converter[test]'

# Core library, CLI tools and simulator
cmake -S . -B build
cmake --build build
ctest --test-dir build
.venv/bin/python -m pytest converter/tests    # uses build/alx and build/alx-sim

# Build the WikiMed pack (downloads ~1 GB; takes ~3 min on 4 cores)
scripts/build-pack.sh                          # -> packs/wikipedia_en_medicine_nopic_2026-10.alx

# Read it
./build/alx search packs/wikipedia_en_medicine_nopic_2026-10.alx "heart att"
./build/alx words  packs/wikipedia_en_medicine_nopic_2026-10.alx "infarction"
./build/alx show   packs/wikipedia_en_medicine_nopic_2026-10.alx "Myocardial infarction"

# Simulator (profiles: spectra6, kaleido3, mono4, lcd)
./build/alx-sim packs/wikipedia_en_medicine_nopic_2026-10.alx --profile spectra6
./build/alx-sim packs/wikipedia_en_medicine_nopic_2026-10.alx --profile kaleido3 --refresh-scale 0.5
```

Simulator controls (a stand-in for the single rotary knob):

| Knob action | Mouse | Keyboard |
|---|---|---|
| Rotate | Wheel | ↑ ↓ / j k |
| Press | Left click | Enter / Space |
| Hold (back) | Hold left 0.6–2.5 s, or right click | Backspace / Esc |
| Long hold (menu) | Hold left > 2.5 s, or middle click | Tab / m |
| — | — | F5: e-paper emulation on/off · F12: screenshot · q: quit |

## Licences

- Code: MIT ([`LICENSE`](LICENSE)).
- Fonts: `assets/fonts/*.alf` are rasterised from DejaVu Sans; see
  [`assets/fonts/LICENSE-DejaVu.txt`](assets/fonts/LICENSE-DejaVu.txt).
- Content: packs built from Wikipedia are CC BY-SA 4.0, and packs inherit the
  licence of their source. Each pack records its source, date and licence in
  its metadata. Packs are not stored in this repository.

## Medical content notice

Wikipedia is not a clinical reference. Use it as background information, not as
a substitute for trained medical judgement or authoritative clinical
guidelines.
