"""Pack writer (docs/pack-format.md).

Volume 0 layout:

    header | META | STRS | TIDX | DICT | ARTI | BLOB ... | section directory

ARTI is written as a placeholder and filled in once the body offsets are known.
Bodies overflow into volumes 1..n when volume 0 would exceed MAX_VOLUME_SIZE.
"""

from __future__ import annotations

import os
import struct
import zlib
from typing import Iterable, Optional

from . import packformat as F
from .normalize import title_key


class StringPool:
    def __init__(self):
        self.buf = bytearray()
        self.index: dict[bytes, int] = {}

    def add(self, s: str) -> int:
        b = s.encode("utf-8")
        if len(b) > 0xFFFF:
            b = b[:0xFFFF]
            # Do not split a UTF-8 sequence.
            b = b.decode("utf-8", "ignore").encode("utf-8")
        off = self.index.get(b)
        if off is None:
            off = len(self.buf)
            self.buf += struct.pack("<H", len(b)) + b
            self.index[b] = off
        return off


def _display_rank(display: str):
    punct = sum(1 for ch in display if not (ch.isalnum() or ch == " "))
    upper = sum(1 for ch in display[1:] if ch.isupper())
    return (punct, upper, len(display), display)


def build_title_index(titles: list[str], aliases: Iterable[tuple[str, int]]):
    """Return a sorted, deduplicated list of (key_bytes, is_alias, article_id, display)."""
    entries = []
    for aid, t in enumerate(titles):
        entries.append((title_key(t).encode("utf-8"), 0, aid, t))
    for t, aid in aliases:
        entries.append((title_key(t).encode("utf-8"), 1, aid, t))
    # Within equal (key, kind, target) the deduplication below keeps the first
    # entry, so prefer the plainest display form ("Heart attack" over
    # "Heart-attack" or "Heart Attack").
    entries.sort(key=lambda e: (e[0], e[1], e[2], _display_rank(e[3])))
    out = []
    seen = set()
    for e in entries:
        k = (e[0], e[2])
        if k in seen:
            continue
        seen.add(k)
        out.append(e)
    return out


# Words that never start a word-index entry (docs/pack-format.md §5.3).
WORD_STOPLIST = frozenset("""
a an and as at by de del der des di du for from in into la le les of on or
the to with von van y
""".split())


def build_word_index(titles: list[str]):
    """Word-start entries for canonical titles: every suffix of the key that
    begins at the second or a later word, unless that word is a stop word or a
    single character. Returns sorted (key_bytes, 0, article_id, display)."""
    entries = set()
    for aid, t in enumerate(titles):
        words = title_key(t).split(" ")
        for i in range(1, len(words)):
            w = words[i]
            if len(w) < 2 or w in WORD_STOPLIST:
                continue
            entries.add((" ".join(words[i:]).encode("utf-8"), 0, aid, t))
    return sorted(entries, key=lambda e: (e[0], e[2]))


def encode_meta(meta: dict[str, str]) -> bytes:
    out = bytearray(struct.pack("<I", len(meta)))
    for k, v in meta.items():
        kb, vb = k.encode("utf-8"), v.encode("utf-8")
        out += struct.pack("<H", len(kb)) + kb + struct.pack("<I", len(vb)) + vb
    return bytes(out)


class PackWriter:
    def __init__(self, path: str, max_volume_size: int = F.MAX_VOLUME_SIZE):
        self.path = path
        self.max_volume_size = max_volume_size
        self.uid = os.urandom(8)

    def _vol_path(self, n: int) -> str:
        return self.path if n == 0 else f"{self.path}.{n}"

    def write(
        self,
        meta: dict[str, str],
        titles: list[str],
        aliases: Iterable[tuple[str, int]],
        bodies: Iterable[tuple[bytes, int, int]],
        dictionary: Optional[bytes],
        main_id: Optional[int],
        word_index: bool = True,
    ) -> dict:
        """bodies yields (stored_bytes, codec, body_size) in article-ID order."""
        n_articles = len(titles)
        pool = StringPool()
        title_offs = [pool.add(t) for t in titles]
        tidx = build_title_index(titles, aliases)
        tidx_buf = bytearray()
        for key, is_alias, aid, display in tidx:
            koff = pool.add(key.decode("utf-8"))
            doff = title_offs[aid] if not is_alias else pool.add(display)
            tidx_buf += F.TIDX_ENTRY.pack(koff, doff, aid | (F.ALIAS_BIT if is_alias else 0))
        widx_buf = bytearray()
        widx = build_word_index(titles) if word_index else []
        for key, _, aid, display in widx:
            widx_buf += F.TIDX_ENTRY.pack(pool.add(key.decode("utf-8")), title_offs[aid], aid)
        meta_buf = encode_meta(meta)
        strs_buf = bytes(pool.buf)

        # Remove stale extra volumes from an earlier run.
        n = 1
        while os.path.exists(self._vol_path(n)):
            os.remove(self._vol_path(n))
            n += 1

        sections = []  # (type, volume, offset, length, crc)
        f = open(self._vol_path(0), "wb")
        f.write(b"\0" * F.HEADER.size)

        def put(sec_type, data):
            off = f.tell()
            f.write(data)
            sections.append([sec_type, 0, off, len(data), zlib.crc32(data)])

        put(F.SEC_META, meta_buf)
        put(F.SEC_STRS, strs_buf)
        put(F.SEC_TIDX, bytes(tidx_buf))
        if widx_buf:
            put(F.SEC_WIDX, bytes(widx_buf))
        if dictionary:
            put(F.SEC_DICT, dictionary)
        arti_off = f.tell()
        f.write(b"\0" * (F.ARTI_ENTRY.size * n_articles))
        sections.append([F.SEC_ARTI, 0, arti_off, F.ARTI_ENTRY.size * n_articles, 0])

        # Reserve space for the section directory at the end of volume 0
        # (META, STRS, TIDX, DICT, ARTI + one BLOB per volume; bounded below).
        dir_reserve = F.DIR_ENTRY.size * 64

        arti = bytearray()
        vol = 0
        vf = f
        blob_start = vf.tell()
        blob_crc = 0
        max_body = 0
        stored_total = 0
        body_total = 0
        count = 0
        volume_count = 1

        def close_blob():
            sections.append([F.SEC_BLOB, vol, blob_start, vf.tell() - blob_start, blob_crc])

        for stored, codec, body_size in bodies:
            limit = self.max_volume_size - (dir_reserve if vol == 0 else 0)
            if vf.tell() + len(stored) > limit:
                if len(stored) + F.VOL_HEADER.size > self.max_volume_size:
                    raise ValueError("article larger than a volume")
                close_blob()
                if vol != 0:
                    vf.close()
                vol += 1
                volume_count += 1
                if volume_count > 0xFFFF:
                    raise ValueError("too many volumes")
                vf = open(self._vol_path(vol), "wb")
                vf.write(b"\0" * F.VOL_HEADER.size)
                blob_start = vf.tell()
                blob_crc = 0
            off = vf.tell()
            vf.write(stored)
            blob_crc = zlib.crc32(stored, blob_crc)
            arti += F.ARTI_ENTRY.pack(off, vol, codec, 0, len(stored), body_size, title_offs[count])
            max_body = max(max_body, body_size)
            stored_total += len(stored)
            body_total += body_size
            count += 1
        close_blob()
        if count != n_articles:
            raise ValueError(f"expected {n_articles} bodies, got {count}")

        if vol != 0:
            vf.close()
        # Volume headers for 1..n
        for v in range(1, volume_count):
            with open(self._vol_path(v), "r+b") as g:
                g.write(F.VOL_HEADER.pack(F.VOL_MAGIC, F.VERSION_MAJOR, F.VERSION_MINOR,
                                          v, volume_count, self.uid, 0))

        f.seek(arti_off)
        f.write(arti)
        sections[[s[0] for s in sections].index(F.SEC_ARTI)][4] = zlib.crc32(arti)

        f.seek(0, os.SEEK_END)
        dir_off = f.tell()
        dir_buf = bytearray()
        for typ, v, off, ln, crc in sections:
            dir_buf += F.DIR_ENTRY.pack(typ, v, 0, off, ln, crc, 0)
        if len(sections) > 64:
            raise ValueError("too many sections")
        f.write(dir_buf)
        f.seek(0)
        f.write(F.HEADER.pack(
            F.MAGIC, F.VERSION_MAJOR, F.VERSION_MINOR, 0, F.HEADER.size,
            len(sections), dir_off, n_articles, len(tidx), max_body,
            volume_count, 0,
            F.NO_ARTICLE if main_id is None else main_id,
            zlib.crc32(dir_buf), self.uid,
        ))
        f.close()
        return {
            "articles": n_articles,
            "titles": len(tidx),
            "volumes": volume_count,
            "stored_bytes": stored_total,
            "body_bytes": body_total,
            "max_body": max_body,
            "strings_bytes": len(strs_buf),
            "index_bytes": len(tidx_buf) + len(widx_buf),
            "word_entries": len(widx),
            "dict_bytes": len(dictionary) if dictionary else 0,
        }
