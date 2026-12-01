"""Reference pack reader in Python, used for tests and inspection. The device
reader is core/ (C)."""

from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass
from typing import Optional

import zstandard

from . import packformat as F
from .normalize import title_key


class PackError(Exception):
    pass


@dataclass
class Article:
    id: int
    volume: int
    offset: int
    codec: int
    stored_size: int
    body_size: int
    title: str


class PackReader:
    def __init__(self, path: str):
        self.path = path
        self._files = {}
        f = self._vol(0)
        hdr = f.read(F.HEADER.size)
        if len(hdr) != F.HEADER.size:
            raise PackError("short header")
        (magic, vmaj, vmin, flags, hsize, nsec, dir_off, self.article_count,
         self.title_count, self.max_article_size, self.volume_count, _r,
         main_id, dir_crc, self.uid) = F.HEADER.unpack(hdr)
        if magic != F.MAGIC:
            raise PackError("bad magic")
        if vmaj != F.VERSION_MAJOR:
            raise PackError(f"unsupported major version {vmaj}")
        self.version = (vmaj, vmin)
        self.main_id = None if main_id == F.NO_ARTICLE else main_id
        f.seek(dir_off)
        dir_buf = f.read(nsec * F.DIR_ENTRY.size)
        if zlib.crc32(dir_buf) != dir_crc:
            raise PackError("section directory CRC mismatch")
        self.sections = []
        for i in range(nsec):
            typ, vol, _, off, ln, crc, _ = F.DIR_ENTRY.unpack_from(dir_buf, i * F.DIR_ENTRY.size)
            self.sections.append((typ, vol, off, ln, crc))
        self.meta = self._parse_meta(self._section(F.SEC_META))
        self.strs = self._section(F.SEC_STRS)
        self.arti = self._section(F.SEC_ARTI)
        self.tidx = self._section(F.SEC_TIDX)
        self.widx = self._section(F.SEC_WIDX, required=False) or b""
        if len(self.widx) % F.TIDX_ENTRY.size:
            raise PackError("WIDX size not a multiple of the entry size")
        self.word_count = len(self.widx) // F.TIDX_ENTRY.size
        d = self._section(F.SEC_DICT, required=False)
        self.dict = zstandard.ZstdCompressionDict(d) if d else None
        if len(self.arti) != self.article_count * F.ARTI_ENTRY.size:
            raise PackError("ARTI size mismatch")
        if len(self.tidx) != self.title_count * F.TIDX_ENTRY.size:
            raise PackError("TIDX size mismatch")

    def _vol(self, n):
        f = self._files.get(n)
        if f is None:
            f = open(self.path if n == 0 else f"{self.path}.{n}", "rb")
            self._files[n] = f
        return f

    def close(self):
        for f in self._files.values():
            f.close()

    def _section(self, typ, required=True) -> Optional[bytes]:
        for t, vol, off, ln, crc in self.sections:
            if t == typ:
                f = self._vol(vol)
                f.seek(off)
                return f.read(ln)
        if required:
            raise PackError(f"missing section {typ.to_bytes(4, 'little').decode()}")
        return None

    @staticmethod
    def _parse_meta(buf: bytes) -> dict:
        (n,) = struct.unpack_from("<I", buf, 0)
        pos = 4
        out = {}
        for _ in range(n):
            (kl,) = struct.unpack_from("<H", buf, pos)
            k = buf[pos + 2: pos + 2 + kl].decode()
            pos += 2 + kl
            (vl,) = struct.unpack_from("<I", buf, pos)
            v = buf[pos + 4: pos + 4 + vl].decode()
            pos += 4 + vl
            out[k] = v
        return out

    def string(self, off: int) -> str:
        (ln,) = struct.unpack_from("<H", self.strs, off)
        return self.strs[off + 2: off + 2 + ln].decode("utf-8")

    def article(self, aid: int) -> Article:
        if not 0 <= aid < self.article_count:
            raise IndexError(aid)
        off, vol, codec, _f, ssz, bsz, toff = F.ARTI_ENTRY.unpack_from(self.arti, aid * F.ARTI_ENTRY.size)
        return Article(aid, vol, off, codec, ssz, bsz, self.string(toff))

    def body(self, aid: int) -> bytes:
        a = self.article(aid)
        f = self._vol(a.volume)
        f.seek(a.offset)
        data = f.read(a.stored_size)
        if a.codec == F.CODEC_STORED:
            out = data
        elif a.codec == F.CODEC_ZSTD:
            out = zstandard.ZstdDecompressor().decompress(data)
        elif a.codec == F.CODEC_ZSTD_DICT:
            out = zstandard.ZstdDecompressor(dict_data=self.dict).decompress(data)
        else:
            raise PackError(f"unknown codec {a.codec}")
        if len(out) != a.body_size:
            raise PackError("body size mismatch")
        return out

    def title_entry(self, i: int, index: Optional[bytes] = None):
        koff, doff, tgt = F.TIDX_ENTRY.unpack_from(self.tidx if index is None else index,
                                                   i * F.TIDX_ENTRY.size)
        return self.string(koff), self.string(doff), tgt & ~F.ALIAS_BIT, bool(tgt & F.ALIAS_BIT)

    def _key_bytes(self, index: bytes, i: int) -> bytes:
        (koff,) = struct.unpack_from("<I", index, i * F.TIDX_ENTRY.size)
        (ln,) = struct.unpack_from("<H", self.strs, koff)
        return self.strs[koff + 2: koff + 2 + ln]

    def _prefix_search(self, index: bytes, count: int, query: str, limit: int):
        q = title_key(query).encode("utf-8") if query.strip() else b""
        lo, hi = 0, count
        while lo < hi:
            mid = (lo + hi) // 2
            if self._key_bytes(index, mid) < q:
                lo = mid + 1
            else:
                hi = mid
        out = []
        i = lo
        while i < count and len(out) < limit:
            if not self._key_bytes(index, i).startswith(q):
                break
            out.append(self.title_entry(i, index))
            i += 1
        return out

    def search(self, query: str, limit: int = 20):
        """Titles (and redirects) whose key starts with the query."""
        return self._prefix_search(self.tidx, self.title_count, query, limit)

    def search_words(self, query: str, limit: int = 20):
        """Titles containing a word that starts with the query (WIDX)."""
        return self._prefix_search(self.widx, self.word_count, query, limit)

    def verify(self) -> list[str]:
        problems = []
        for t, vol, off, ln, crc in self.sections:
            if crc == 0:
                continue
            f = self._vol(vol)
            f.seek(off)
            c = 0
            left = ln
            while left:
                chunk = f.read(min(left, 1 << 20))
                if not chunk:
                    problems.append("short read")
                    break
                c = zlib.crc32(chunk, c)
                left -= len(chunk)
            if c != crc:
                problems.append(f"CRC mismatch in {t.to_bytes(4, 'little').decode()} (volume {vol})")
        return problems
