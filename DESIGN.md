# Alexandria — Design Document

> Living document. This is the single source of truth for the project's goals,
> architecture, decisions and plan. Update it in the same commit as any change
> that alters a decision recorded here. Detailed specifications live in `docs/`
> and are linked from the relevant section.

**Status:** Phase 1 done; Phase 2 (simulator) implemented, awaiting hands-on evaluation on a local machine
**Last updated:** 2026-12-01 · Session handoff notes: `docs/HANDOFF.md`

---

## 1. Purpose

Alexandria is an offline reference library designed to remain usable when
networks, grid power and ordinary consumer electronics are unavailable.

It has three deliverables, built in this order:

1. **A backend**: a compact, read-only content format plus a portable C library
   that searches and renders it. A desktop simulator lets the interface be
   developed and evaluated without hardware.
2. **An Android "appliance"**: an app that turns an old or spare Android phone
   into a dedicated offline reader using the same core and content packs.
3. **A dedicated handheld**: an ESP32-S3 device with a color e-paper display,
   a single sealed rotary control, USB-C charging, months of standby and an
   IP67 target enclosure.

### 1.1 Goals

| ID | Goal |
|---|---|
| G1 | Fully offline. No network access is required or used at runtime. |
| G2 | One content format and one core library across all platforms. |
| G3 | Runs within ESP32-S3 limits (≈512 KB SRAM + 8 MB PSRAM, SD card, no OS). |
| G4 | Usable with a single rotary control (rotate, press, long-press). |
| G5 | Practical and medical content first; general encyclopedia second. |
| G6 | Months of standby and fast wake on the dedicated device. |
| G7 | Graceful durability: read-only content, no corruption on power loss. |
| G8 | Open source (MIT code); content licences respected and attributed. |

### 1.2 Non-goals (for now)

- Editing or synchronising content on the device.
- Full HTML/CSS fidelity. Content is simplified to structured text.
- Full-text search on the MCU (title + redirect search only in v1).
- Maps, audio, video.
- Networking of any kind on the dedicated device (radios disabled).

---

## 2. Design principles

1. **The most constrained target defines the requirements.** Every feature is
   designed for the ESP32-S3 first. Android and the simulator may add
   conveniences, but nothing in the core may assume more than the MCU provides.
2. **Do the expensive work once, on a PC.** HTML parsing, link resolution,
   image scaling and dithering, and index sorting all happen in the converter.
   The device only seeks, decompresses and draws.
3. **Content is immutable.** Packs are written once and only read afterwards.
   User state (bookmarks, history) is tiny and stored separately.
4. **Simple, documented binary formats.** Any field must be explainable from
   `docs/pack-format.md` alone, without reading the converter.
5. **Fail soft.** A corrupt article must not prevent reading other articles.
   Unknown tokens and sections are skipped, not fatal.
6. **Measure, then decide.** Hardware choices (display, battery) are made from
   measurements in the simulator and on prototypes, and recorded in §14.

---

## 3. Roadmap

Status key: ☐ not started · ◐ in progress · ☑ done

### Phase 1 — Backend (done)
- ☑ Repository scaffold, licence, design document
- ☑ Pack format v1 specification (`docs/pack-format.md`)
- ☑ Converter: ZIM → pack (Python, `converter/`)
- ☑ Core C99 library: open pack, title/redirect prefix search, load and
     tokenise articles (`core/`)
- ☑ CLI tool `alx` for inspection and terminal reading
- ☑ Tests: synthetic ZIM → pack → C reader round trip, incl. fuzzing
- ☑ Build WikiMed (nopic) pack and record size/performance figures in §8.4
- ☑ Dictionary training 381 s → 6 s (`--dict-steps`, −0.5% ratio)
- ☑ Word-start search: optional `WIDX` section, format 1.1 ("infarction" →
     "Myocardial infarction")
- ☑ One-command reproducible build: `scripts/build-pack.sh`
- ☑ CI workflow (`.github/workflows/ci.yml`): build with sanitizers, C unit
     tests, converter, cross-language and UI tests

### Phase 2 — Simulator (current)
- ☑ Font pipeline: TTF → pre-rasterised 4-bit font sets loaded at runtime
     (`tools/fontgen.py`, `docs/font-format.md`, `assets/fonts/*.alf`)
- ☑ Palette framebuffer with coverage→palette blending that never introduces
     stray hues on colour panels (`core/src/gfx.c`)
- ☑ Layout engine: word wrap, glued-word handling, headings, lists with
     markers/numbering, two-column key/value table rows, multi-column rows,
     notes, captions, sup/sub, links (`core/src/layout.c`)
- ☑ Display profiles: spectra6, kaleido3, mono4, lcd (`core/src/profile.c`)
- ☑ UI state machine shared by all platforms (`core/src/ui.c`): home, search
     (letter wheel + live prefix/word results), article (pages, link mode),
     menu, contents, history, about/attribution page, back stack
- ☑ SDL2 simulator with e-paper refresh emulation, plus headless scripted mode
     with PNG snapshots (`sim/alx_sim.c`)
- ☑ Headless UI tests (pytest) and ASan stress run over 400 random articles
- ☐ **Hands-on evaluation in the interactive simulator (local machine):**
     knob ergonomics, page vs. line scrolling, refresh latency per profile,
     font size, Spectra 6 vs. Kaleido 3. Record findings in §11 and §14.
- ☐ Bookmarks and persistent history (platform storage hook)
- ☐ Incremental (lazy) layout for very long articles on the MCU (see §8.4)
- ☐ Contents entries for long articles: show page numbers

### Phase 3 — Images
- ☐ Converter: image extraction, scaling, palette-aware dithering
- ☐ Pack format v1.x image section; core image blit
- ☐ Evaluate medical diagrams and photographs on candidate palettes

### Phase 4 — Android appliance
- ☐ NDK build of core; thin Kotlin shell; full-screen rendering
- ☐ Input mapping: swipe/volume keys/tap to rotate/press/back
- ☐ Appliance mode: set as launcher, lock-task, battery charge limiting advice
- ☐ Pack management from SD card / USB

### Phase 5 — Dedicated hardware
- ☐ Display selection (see §11) and sourcing
- ☐ ESP32-S3 dev-board prototype: SD, display, magnetic knob, sleep current
- ☐ Custom PCB: power path, charger, fuel gauge, USB-C protection
- ☐ Enclosure: O-ring seal, bonded window, ePTFE vent, sealed USB-C
- ☐ Environmental testing: immersion, drop, thermal cycling, battery life

---

## 4. Architecture

```
            ┌───────────────────────── PC (once per content release) ──────────────────────────┐
            │  Kiwix ZIM files ──► converter/ (Python, python-libzim)                           │
            │     HTML → token stream · link resolution · title/redirect index · zstd + dict    │
            └─────────────────────────────────────┬─────────────────────────────────────────────┘
                                                  │  *.alx pack files (copied to SD / storage)
            ┌─────────────────────────────────────▼─────────────────────────────────────────────┐
            │  core/ (portable C99, no OS assumptions)                                           │
            │    io · pack reader · title/word search · tokeniser · fonts · layout · UI          │
            └──────────┬───────────────────────────┬───────────────────────────────┬────────────┘
                       │                           │                               │
        tools/alx, alx-shot (CLI)        sim/alx-sim (SDL2)             android/ (NDK, Phase 4)
                                                                         firmware/ (ESP-IDF, Phase 5)
```

### 4.1 Repository layout

| Path | Contents |
|---|---|
| `DESIGN.md` | This document |
| `docs/pack-format.md` | Normative pack format specification |
| `docs/font-format.md` | Normative font set format specification |
| `assets/fonts/` | Pre-rasterised font sets (`sans-m.alf`, `sans-s.alf`) and the DejaVu licence |
| `scripts/` | `build-pack.sh`: download, checksum, convert, verify |
| `converter/` | Python ZIM → pack converter and reference reader |
| `core/` | Portable C99 library (`include/alx/*.h`, `src/*.c`) |
| `tools/` | `alx` (inspect/read packs), `alx-shot` (render a page to PNG), `fontgen.py`, PNG writer |
| `tests/` | C unit tests (Python/cross-language/UI tests live in `converter/tests/`) |
| `sim/` | Desktop simulator `alx-sim` (SDL2 + headless mode) |
| `android/` | Android shell (Phase 4) |
| `firmware/` | ESP32-S3 firmware (Phase 5) |
| `hardware/` | Schematics, PCB, enclosure (Phase 5) |

---

## 5. Content strategy

### 5.1 Priorities

Wikipedia is mostly descriptive; emergencies need procedural knowledge. The
content plan is therefore tiered:

| Tier | Content | Indicative size |
|---|---|---|
| Core | WikiMed (Wikipedia medicine subset) + practical manuals | 1–3 GB |
| Practical | Wikivoyage, Appropedia, iFixit, Wiktionary, Gutenberg selections | 5–30 GB |
| Reference | Full English Wikipedia (nopic, then selective images) | 50–120 GB |

Development starts with **WikiMed** (`wikipedia_en_medicine_*` from
download.kiwix.org): `mini` (≈174 MB) for fast iteration, `nopic` (≈1.0 GB)
as the first real target, `maxi` (≈1.9 GB) for Phase 3 image work.

Candidate public-domain/open procedural sources for the Core tier, to be
licence-checked before inclusion: Hesperian health guides (*Where There Is No
Doctor* etc.; check terms), WHO emergency guidelines, US Army field manuals
(public domain), agricultural extension publications.

### 5.2 Licensing

- Code: MIT (`LICENSE`).
- Wikipedia text: CC BY-SA 4.0. Packs carry source, date and licence in their
  `META` section, and the reader must display attribution (an "About this
  pack" screen). Packs derived from Wikipedia must be distributed under
  CC BY-SA.
- Each additional source is recorded here with its licence before inclusion.

### 5.3 Safety notice for medical content

Wikipedia is not a clinical reference, and colour e-paper misrepresents
photographs (rash colour, cyanosis, jaundice). The reader shows a one-time
notice to this effect, and text descriptions take precedence over images.

---

## 6. Data pipeline (converter)

Location: `converter/`. Python 3.10+, depends on `libzim`, `beautifulsoup4`,
`lxml`, `zstandard`.

1. **Enumerate** all entries in the ZIM. HTML entries in the content namespace
   that are not redirects become *articles*; redirects become *title aliases*.
2. **Resolve links.** Each `<a href>` is resolved relative to the article path,
   percent-decoded, stripped of its fragment and mapped through redirects to an
   article ID. Links to non-articles (external sites, media) are dropped, but
   their text is kept.
3. **Simplify HTML** to the token stream defined in `docs/pack-format.md` §6:
   headings, paragraphs, list items, table rows, bold, italic, links, line
   breaks. Removed: references and citation markers, reference lists,
   navboxes, edit links, scripts and styles, hidden elements, empty sections.
4. **Compress.** A zstd dictionary is trained on a sample of article bodies.
   Each article is compressed independently with that dictionary, so any
   article can be read with one seek and one decompression.
5. **Index titles.** Every article title and redirect title is normalised
   (`docs/pack-format.md` §5.1), deduplicated on (key, target) and sorted
   bytewise, giving prefix search by binary search.
6. **Write** the pack. Volumes are kept below 2 GiB so that 32-bit `fseek`
   (ESP-IDF/newlib) is sufficient.

---

## 7. Pack format (summary)

The full normative specification is `docs/pack-format.md`. In outline:

- A pack is one or more volume files: `name.alx`, `name.alx.1`, … Each volume
  is smaller than 2 GiB.
- Volume 0 starts with a fixed header and a section directory. Sections:
  `META` (key/value text), `ARTI` (article table), `TIDX` (sorted title index),
  `STRS` (string pool), `DICT` (zstd dictionary) and `BLOB` (compressed
  article bodies).
- Article bodies are UTF-8 text with inline control-byte opcodes for structure
  (block type, bold/italic, link start/end, table cell, line break). They are
  trivially parseable in C with no allocation beyond the decompressed buffer.
- Integer article IDs are stable within a pack. Links refer to IDs, never to
  strings.

---

## 8. Core library

Location: `core/`. C99 with no dependencies beyond libzstd (decompression only;
vendored for firmware builds).

### 8.1 Modules

| Module | Responsibility |
|---|---|
| `alx_io` | Abstract random-access reads (`read_at(ctx, volume, offset, buf, len)`). Default implementation uses stdio, which ESP-IDF's VFS also provides. |
| `alx_pack` | Open/validate a pack, read the section directory, metadata, article table entries and titles. |
| `alx_search` | Normalise a query; binary-search the title index; return a prefix range. |
| `alx_article` | Load and decompress one article; iterate its token stream. |
| `gfx`, `font` | Palette framebuffer, font sets, text measuring and drawing (`alx/gfx.h`). |
| `layout` | Token stream → lines of styled runs and links; page breaking; drawing (`alx/layout.h`). |
| `profile` | Built-in display profiles (`alx/profile.h`). |
| `ui` | Reader state machine and screens driven by rotate/press/back/menu (`alx/ui.h`). |

### 8.2 Memory rules

- No global mutable state. All state hangs off `alx_pack` / caller structs.
- Allocation goes through `ALX_MALLOC` / `ALX_FREE` macros so firmware can
  route it to PSRAM.
- Steady-state RAM: one decompressed article (bounded by `max_article_size`
  in the header), one zstd decompression context, a few KB of read buffers.
  The title index is never loaded into RAM; it is binary-searched on storage.

### 8.3 Error handling

Functions return `alx_status` codes (`ALX_OK`, `ALX_E_IO`, `ALX_E_FORMAT`,
`ALX_E_NOMEM`, `ALX_E_RANGE`, `ALX_E_CORRUPT`). A failure inside one article
yields `ALX_E_CORRUPT` for that article only.

### 8.4 Measured figures

Measured 2026-12-01, converter 0.1.0, zstd level 19 with a 110 KB trained
dictionary, 4-core x86-64 cloud VM. Desktop read timings are with the pack in
the OS page cache; SD-card figures will be dominated by seek latency and must
be measured on the hardware.

| Pack | Articles | Titles (incl. redirects) | Source ZIM | Pack size | Build time |
|---|---|---|---|---|---|
| WikiMed nopic 2026-10 (converter 0.1.0) | 104,217 | 332,482 | 1,048 MB | 161 MB | 524 s |
| WikiMed nopic 2026-10 (+ word index, fast dictionary) | 104,217 | 332,482 + 144,257 word entries | 1,048 MB | **165 MB** | **166 s** |

Breakdown for WikiMed nopic:

| Quantity | Value |
|---|---|
| Token stream (uncompressed) | 449 MB |
| Stored article bodies | 140.8 MB (ratio 3.19) |
| Title index + string pool | 18.0 MB |
| Article body size: median / p90 / p99 / max | 1.1 KB / 11.8 KB / 44.7 KB / 284 KB |
| Stored (compressed) size: median / p99 / max | 0.4 KB / 13.1 KB / 64 KB |
| Build phases | HTML → tokens 114 s · dictionary training 381 s · compression 31 s |
| Desktop: random article load + decompress | 0.016 ms (≈260 MB/s) |
| Desktop: prefix search, 10 hits | 0.053 ms |

The pack is 6.5× smaller than the source ZIM. This comes mainly from dropping
references, navigation, styles and the Xapian full-text index, and from the
compact token encoding.

**Layout cost.** The largest article (*List of bacteria genera*, 284 KB:
8,144 lines, 33,287 runs, 6,074 links) lays out in about 25 ms on the desktop,
including process start, and needs about 0.9 MB of layout data. On the
ESP32-S3, expect roughly 0.5–1.5 s (to be measured). Lazy page-by-page layout
is the planned mitigation. A typical article (median 1.1 KB) is negligible.

**Font sets** are 1.24 MB (`sans-m`) and 0.85 MB (`sans-s`), held in PSRAM.

**Implied ESP32-S3 RAM budget** (PSRAM): largest body 284 KB, plus the
largest stored body 64 KB, plus the zstd decompression context (≈100–160 KB),
plus the dictionary/DDict (≈250 KB). That is under 1 MB of the 8 MB
available, leaving ample room for the framebuffer and layout.

---

## 9. Interaction model

One logical control with three actions. Every platform maps its inputs onto
these.

| Action | Knob | Simulator | Android |
|---|---|---|---|
| ROTATE ±n | Turn | Mouse wheel / arrow keys | Swipe / volume keys |
| PRESS | Short push | Left click / Enter | Tap |
| BACK | Long push (≥600 ms) | Right click / long click / Backspace | Back gesture / long tap |
| MENU | Very long push (≥2.5 s) | Middle click / Esc | Long press on title bar |

Screens: **Home** (search, bookmarks, history, random, contents, about) ·
**Search** (letter wheel + live result list) · **Article** (scroll mode; PRESS
enters link mode, in which ROTATE moves between visible links and PRESS
follows one) · **Menu** (bookmark, sleep, settings).

Search input: the letter wheel offers `a–z 0–9 space ⌫ ✓`. After each letter
the result list updates with the matching titles in index order. Redirects are
shown as "Heart attack → Myocardial infarction".

---

## 10. Dedicated hardware (reference design, Phase 5)

| Subsystem | Choice | Rationale / notes |
|---|---|---|
| MCU | ESP32-S3, 16 MB flash, 8 MB PSRAM (e.g. N16R8) | Deep sleep ≈10 µA; enough PSRAM for framebuffer + article; native USB |
| Radios | Disabled in firmware | Power, simplicity, attack surface |
| Storage | Industrial pSLC/SLC microSD, SDMMC 4-bit | Endurance, power-loss tolerance; FAT32/exFAT, volumes < 2 GiB |
| Display | Colour e-paper, see §11 | Zero power to hold an image; readable in sunlight |
| Input | Magnetic knob through a solid wall: external knob with magnet; internal TMAG5273 3D Hall sensor for angle + push; DRV5032-class µA Hall switch for wake | Zero mechanical penetrations |
| Battery | Single cell, LiFePO4 preferred (18650/26650); Li-ion alternative | Ageing and abuse tolerance, low self-discharge |
| Charger | Single-cell linear charger supporting the chosen chemistry (e.g. BQ25170-class), NTC-gated (no charging < 0 °C) | |
| Fuel gauge | MAX17048-class | |
| Charging port | Panel-mount USB-C receptacle rated IP67 unmated, O-ring sealed, tethered cap; 5.1 kΩ on CC1/CC2; TVS on VBUS; firmware moisture check on the CC lines before charging | Ubiquitous connector |
| Content loading | Remove the SD card (sealed service hatch). USB full-speed (~1 MB/s) is too slow for multi-GB packs. | |
| Enclosure | Aluminium or thick PC/ABS; O-ring gland (Parker handbook dimensions); bonded window (OCA/VHB); ePTFE vent; conformal-coated PCB | IP67 target |

### 10.1 Power budget (estimate; to be measured)

- Page turn: ≈1–2 s awake at 100–200 mA plus the e-paper refresh → ≈0.05–0.1 mAh.
- Sleep: target ≤ 20 µA total, achievable only with a custom board.
- Conclusion: self-discharge and sleep current, not reading, set the battery
  life. Standby of several months is the target.

---

## 11. Display decision (open)

| Option | Refresh | Colour | Availability | Assessment |
|---|---|---|---|---|
| Kaleido 3 (colour filter over grey e-ink), driven by epdiy | ~1 s full; fast B/W partial | ~4096, muted; colour at ~⅓ resolution | Poor for hobbyists | **Preferred** if a panel and its waveforms can be sourced |
| Spectra 6 (e.g. 7.3" 800×480) | 12–30 s full; usually no partial | 6 saturated colours, dithered | Good (SPI modules) | Too slow as the only display; acceptable only with a fast B/W mode |
| JDI/Sharp colour memory LCD | Fast | 8 colours | Moderate; ≤ ~3" | Fallback if a small screen is acceptable |

The simulator (Phase 2) must emulate each candidate's resolution, palette and
refresh latency, so the decision can be made from use rather than datasheets.
The core must keep the display swappable: palette, resolution and refresh
policy are configuration, not code.

Cold: e-paper refresh degrades below ≈0 °C. Firmware reads temperature before
each refresh and selects waveforms accordingly.

Darkness: e-paper needs external light. A front light is undecided (power,
stack-up). Default assumption: user-supplied light (headlamp).

---

## 12. Android appliance (Phase 4)

- A normal APK (no rooting or flashing). It can optionally be set as the home
  launcher and use lock-task mode, so the phone boots straight into the reader.
- Minimum Android version: to be decided (proposed API 21 / Android 5.0).
- Reads packs from internal storage or the SD card (Storage Access Framework).
- Renders through the same core layout; the screen is a larger framebuffer.
- User guidance: inspect old batteries for swelling; the app can run on USB
  power with the battery removed where the hardware allows.
- Differentiation from Kiwix: appliance mode, curated practical content, the
  very-low-end device target, and parity with the dedicated device. If these
  prove unimportant, contributing an appliance mode to Kiwix is an alternative.

---

## 13. Risks and open questions

| # | Risk / question | Mitigation / next step |
|---|---|---|
| R1 | Colour e-paper sourcing (Kaleido) and driver support | Keep the display swappable; evaluate in the simulator; Spectra 6 dual-mode fallback |
| R2 | Slow e-paper refresh makes knob navigation unpleasant | Simulator latency emulation; partial refresh; batch scroll steps |
| R3 | Title search without full-text search may miss queries | Redirects included; measure miss rate; optional inverted index for the Core tier later |
| R4 | Long-term storage reliability of SD cards | Industrial cards; read-only; spare card with the device; checksums per section |
| R5 | Battery ageing and cold charging | LiFePO4; NTC-gated charger |
| R6 | IP67 sealing of USB-C and window | Rated receptacle, cap, bonded window, ePTFE vent, immersion tests |
| R7 | Wikipedia's medical accuracy and photo misrepresentation | Notice; prioritise procedural sources; text over images |
| Q1 | Minimum Android API level | Decide at the start of Phase 4 |
| Q2 | Front light or not | Decide after display selection |
| Q3 | Unicode normalisation beyond ASCII in on-device search | v1: ASCII folding in the converter; revisit for non-English packs |
| R8 | Binary token streams are easy to corrupt in the converter (found once: byte-pattern trimming hit LEB128 operands) | All trimming is position-tracked; both readers verify every article; fuzz and regression tests; `alx verify` must pass before a pack is released |
| R9 | Prefix-only search misses mid-title words ("infarction") | Planned word-start index entries (R3); measure index growth |

---

## 14. Decision log

| Date | Decision | Rationale |
|---|---|---|
| 2026-12-01 | Dedicated device uses ESP32-S3, not Raspberry Pi | Months of standby and instant wake; the Pi has no suspend |
| 2026-12-01 | Colour e-paper display | Colour carries information in medical/technical content; zero static power |
| 2026-12-01 | Single magnetic rotary control instead of touch | Works wet/gloved; no penetrations; touch is unreliable wet |
| 2026-12-01 | Charging via IP67-rated USB-C | Ubiquitous; no special charger needed |
| 2026-12-01 | Build order: backend + simulator → Android → hardware | Cheapest risk reduction first; real users before hardware spend |
| 2026-12-01 | Android as an ordinary APK with appliance mode, not a flashed ROM | Locked bootloaders and per-device images make flashing unmaintainable |
| 2026-12-01 | Core in C99 | Portability to ESP-IDF and the Android NDK |
| 2026-12-01 | Licence: MIT (code) | Maximum reuse |
| 2026-12-01 | First content: WikiMed | Matches the medical priority; small enough to iterate quickly |
| 2026-12-01 | Custom pack format instead of ZIM on device | ZIM clusters and HTML are too heavy for the MCU; pre-resolved links and pre-sorted titles make device code trivial |
| 2026-12-01 | Per-article zstd with a trained dictionary | One seek + one decompression per article; the dictionary recovers most of the ratio lost by not compressing articles together |
| 2026-12-01 | Volumes < 2 GiB | 32-bit `fseek` on ESP-IDF/newlib; also under the FAT32 4 GiB limit |
| 2026-12-01 | Lead infobox placed after the first lead paragraph | Reading starts with prose; the infobox summary (symptoms, causes, treatment) follows immediately |
| 2026-12-01 | Title index and article table are read from storage, never cached in RAM | Scales to the full English Wikipedia (millions of titles) on 8 MB PSRAM; ~2 reads per binary-search probe |
| 2026-12-01 | Among redirects with the same key and target, keep the plainest display form | "Heart attack" rather than "Heart-attack" / "HEART ATTACK" in result lists |
| 2026-12-01 | Release gate: a pack ships only if both the C and Python verifiers pass | Two independent implementations of the format catch converter and reader bugs |
| 2026-12-01 | Word-start search as an optional `WIDX` section (format 1.1) | Older readers ignore it; canonical titles only and a stop list keep it small (+2.2% pack size) |
| 2026-12-01 | Fonts are pre-rasterised 4-bit coverage bitmaps in a runtime-loaded file, rasterised from DejaVu Sans | No TrueType engine on the MCU; identical rendering everywhere; swappable per display; DejaVu has broad coverage (Greek, symbols, arrows) and a permissive licence |
| 2026-12-01 | Text anti-aliasing only uses palette colours on the fg–bg line | Prevents coloured fringes on Spectra 6; greys used where the panel has them |
| 2026-12-01 | The UI is in the core library, not in each platform | Simulator, Android and firmware behave identically; the simulator tests the real device UI |
| 2026-12-01 | One detent = one page on e-paper profiles; 3 lines on the instant LCD profile | Each e-paper refresh is costly; scrolling is natural on fast displays (configurable) |
| 2026-12-01 | Search wheel: a–z, 0–9, space, ⌫, ✓ with live results; hold = delete | Minimal rotations per letter; results update after every letter so most lookups need 3–5 letters |
| 2026-12-01 | Link mode moves between links in document order, turning pages as needed | Every link is reachable with the knob alone |
| 2026-12-01 | Search collapses multiple titles of one article, preferring the canonical title | "Tourniquet" rather than a misspelling redirect |
