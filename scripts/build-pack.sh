#!/usr/bin/env bash
# Download a Kiwix ZIM, verify its checksum, convert it to an Alexandria pack
# and verify the pack with both readers.
#
#   scripts/build-pack.sh [ZIM_NAME] [OUT_DIR]
#
# ZIM_NAME defaults to the WikiMed nopic snapshot recorded in DESIGN.md.
# Requires: curl, sha256sum, the converter venv (.venv) and build/alx.
set -euo pipefail

ZIM_NAME="${1:-wikipedia_en_medicine_nopic_2026-10.zim}"
OUT_DIR="${2:-packs}"
BASE_URL="${KIWIX_BASE_URL:-https://download.kiwix.org/zim/wikipedia}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="${PYTHON:-$ROOT/.venv/bin/python}"
ALX="${ALX_BIN:-$ROOT/build/alx}"

mkdir -p "$OUT_DIR/zim"
ZIM="$OUT_DIR/zim/$ZIM_NAME"
PACK="$OUT_DIR/${ZIM_NAME%.zim}.alx"

if [ ! -f "$ZIM" ]; then
  echo "Downloading $ZIM_NAME ..."
  curl -fL --retry 4 -o "$ZIM.part" "$BASE_URL/$ZIM_NAME"
  mv "$ZIM.part" "$ZIM"
fi

echo "Verifying checksum ..."
expected="$(curl -fsSL --retry 4 "$BASE_URL/$ZIM_NAME.sha256" | awk '{print $1}')"
actual="$(sha256sum "$ZIM" | awk '{print $1}')"
if [ "$expected" != "$actual" ]; then
  echo "Checksum mismatch for $ZIM (expected $expected, got $actual)" >&2
  exit 1
fi

"$PY" -m alexandria_convert convert "$ZIM" "$PACK"

echo "Verifying pack (C reader) ..."
"$ALX" verify "$PACK"
echo "Verifying pack (Python reader) ..."
"$PY" -m alexandria_convert verify "$PACK"
sha256sum "$PACK"* > "$PACK.sha256"
echo "Done: $PACK"
