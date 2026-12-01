# Session handoff: cloud → local (2026-12-01)

This file carries context from one working session to the next. `DESIGN.md`
remains the source of truth; this file only says where to start. Replace it
at each handoff.

## Start prompt for the next session

Paste the following as the first message of a Claude Code session running in a
local clone of this repository:

---

> This is the Alexandria project: an offline reference library (WikiMed first)
> for an ESP32-S3 handheld with colour e-paper and a single rotary knob. A
> previous cloud session built Phases 1 and 2. Please:
>
> 1. Read `DESIGN.md` in full (it is the source of truth: goals, roadmap §3,
>    decisions §14, risks §13). Then read `docs/HANDOFF.md`, and skim
>    `docs/pack-format.md` and `docs/font-format.md`.
> 2. Set up locally: install dependencies (README "Quick start"), create the
>    venv, build with CMake, and run `ctest` and the pytest suite. Then
>    produce the WikiMed pack with `scripts/build-pack.sh`, or download it from
>    the GitHub Release if one exists. Report anything that fails on this
>    machine.
> 3. Launch the interactive simulator (`./build/alx-sim packs/… --profile
>    spectra6`) and lead me through the hands-on evaluation protocol in
>    `docs/HANDOFF.md`. Record findings and decisions in `DESIGN.md` §11/§14,
>    then fix the UX problems we find.
>
> Working rules: keep `DESIGN.md` updated in the same commit as any decision;
> a pack is released only if both `alx verify` and the Python verifier pass;
> run the tests before committing; never commit packs or ZIMs. I prefer a
> precise, scientific tone, without exaggeration.

---

## State at handoff

- **Branch:** `main`. CI (GitHub Actions) is green at commit `5459647`.
- **Phase 1 (backend):** done. Pack format 1.1 with title and word-start
  indexes, converter, C core, `alx` CLI, `scripts/build-pack.sh`.
- **Phase 2 (simulator):** implemented, but not yet evaluated by a person:
  - fonts (`assets/fonts`);
  - layout engine;
  - display profiles: `spectra6`, `kaleido3`, `mono4`, `lcd`;
  - reader UI: home, search wheel, article pages, link mode, menu, contents,
    history, about;
  - `alx-sim`: SDL2 window with e-paper refresh emulation, plus a headless
    scripted mode.
- **Tests:** 44 pytest tests (converter, cross-language, headless UI) plus C
  unit tests. ASan stress run over 400 random articles is clean.
- **Pack:** `wikipedia_en_medicine_nopic_2026-10.alx`, 165 MB, SHA-256
  `b99db7d17d4ac10d1f8a15020291a3c6358b76a82256fe9269587e780cf2b35c`. It is
  reproducible with `scripts/build-pack.sh`.

## Not done in the cloud session (needs the local machine)

1. **GitHub Release of the pack.** The cloud session was not permitted to
   create releases. From a local clone with `gh` authenticated:
   ```sh
   cd packs && sha256sum wikipedia_en_medicine_nopic_2026-10.alx > wikipedia_en_medicine_nopic_2026-10.alx.sha256 && cd ..
   gh release create pack-wikimed-nopic-2026-10 \
     packs/wikipedia_en_medicine_nopic_2026-10.alx packs/wikipedia_en_medicine_nopic_2026-10.alx.sha256 \
     --title "WikiMed pack (text, 2026-10)" \
     --notes "Built from wikipedia_en_medicine_nopic_2026-10.zim (Kiwix). Content: Wikipedia, CC BY-SA 4.0, simplified (references, navigation and images removed). Not a clinical reference."
   ```
   On macOS, use `shasum -a 256` instead of `sha256sum`. Check that the
   checksum matches the one above if the pack was rebuilt from the same ZIM
   with the same converter version. (The bytes can differ between builds
   because `pack_uid` is random. Both verifiers passing is the real check.)
2. **Interactive simulator use.** The SDL window has only been compiled, not
   used interactively: the cloud container has no display.
3. **macOS/Windows build.** Only Linux (Ubuntu 24.04, GCC 13) has been
   tested. On macOS, `pkg-config`, `zstd` and `sdl2` come from Homebrew. On
   Windows, use WSL2.

## Hands-on evaluation protocol (Phase 2 exit criterion)

The aim is to decide the display (DESIGN.md §11, R1/R2) and settle the
interaction details from use rather than from datasheets. For each profile
(`spectra6`, `kaleido3`, `lcd`; `mono4` optionally), run the same tasks with
e-paper emulation on, timing them roughly:

1. From Home, find *Sepsis* and reach its "Treatment" section (via Contents).
2. Find *Tourniquet*, follow two links in the article, then come back to it.
3. Find the article on a drug (e.g. *Amoxicillin*) and locate its dosage or
   administration information.
4. Use "Random article" three times and judge readability: font size, line
   length, table rows, lists.

Record for each task: time, number of knob actions, errors or confusion, and
subjective comfort (1–5). Then decide:

- Spectra 6 vs Kaleido 3, given realistic refresh times (is a 15 s full
  refresh acceptable for page turns?);
- whether one detent per page is right, or whether a detent should accumulate
  (turn several detents, then one refresh);
- long-press thresholds (0.6 s back, 2.5 s menu);
- font size and margins for the chosen panel; regenerate with
  `tools/fontgen.py --profile s|m|l|xl` if needed;
- anything confusing in search (wheel order, ✓ to reach results, hold to
  delete).

Useful flags:
- `--refresh-scale 0.25` speeds up the emulation;
- F5 toggles the emulation off;
- `--scale 2` for HiDPI screens;
- `--scroll-lines N` forces scroll mode.

## Suggested next work, in order

1. Fix the UX issues found in the evaluation. Likely candidates:
   - detent accumulation during slow refreshes;
   - page numbers in Contents;
   - a "results" entry reachable faster than rotating to ✓.
2. Bookmarks and persistent history: add a small platform storage hook to
   `alx_ui_config`.
3. Lazy (page-by-page) layout for very long articles (DESIGN.md §8.4).
4. Phase 3 (images): converter extraction, scaling and palette-aware
   dithering, an `EXT` token or image section, and evaluation of medical
   images per palette.
5. Phase 4 (Android shell), or an early Phase 5 dev-board spike to measure
   real SD-card latency and layout time on the ESP32-S3.

## Gotchas

- The pack body buffer is owned by the `alx_pack`, and each
  `alx_article_load` overwrites it. The UI keeps the layout pointing at it, so
  nothing else may load an article while an article is displayed. Use
  `alx_article_info_get` for metadata only.
- Converter output is a binary token stream. Never trim or edit it by byte
  pattern: operand bytes (LEB128 IDs) can take any value. See R8 and
  `Emitter` in `converter/alexandria_convert/html2tok.py`.
- The headless `type:` script command assumes the search wheel starts at `a`
  (a fresh search screen).
- `assets/fonts/*.alf` are generated files, committed so that firmware builds
  need no Python. Regenerate them with `tools/fontgen.py`, which needs the
  DejaVu fonts installed (`fonts-dejavu-core`, `fonts-dejavu-extra`).
