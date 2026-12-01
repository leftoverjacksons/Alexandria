"""Command-line interface.

    python -m alexandria_convert convert INPUT.zim OUTPUT.alx [options]
    python -m alexandria_convert info PACK
    python -m alexandria_convert search PACK QUERY
    python -m alexandria_convert show PACK (TITLE | #ID)
    python -m alexandria_convert verify PACK
"""

from __future__ import annotations

import argparse
import multiprocessing as mp
import os
import random
import struct
import sys
import tempfile
import time

import zstandard

from . import __version__
from . import packformat as F
from .html2tok import html_to_tokens
from .normalize import NORMALIZATION_VERSION
from .packreader import PackReader
from .packwriter import PackWriter
from .tokens import to_text
from .zimsource import ZimIndex, index_zim

# Worker state, inherited through fork().
_IDX: ZimIndex | None = None
_ARC = None
_ZC = None


def _parse_worker(aid: int):
    global _ARC
    from libzim.reader import Archive

    if _ARC is None:
        _ARC = Archive(_IDX.path)
    path = _IDX.articles[aid]
    try:
        html = bytes(_ARC.get_entry_by_path(path).get_item().content)
        return aid, html_to_tokens(html, _IDX.resolver_for(path), aid), None
    except Exception as ex:  # one bad page must not stop the build
        return aid, b"", f"{path}: {type(ex).__name__}: {ex}"


def _compress_worker(args):
    body, = args
    if not body:
        return b"", F.CODEC_STORED, 0
    c = _ZC.compress(body)
    codec = F.CODEC_ZSTD_DICT if _ZC_DICT else F.CODEC_ZSTD
    if len(c) >= len(body):
        return body, F.CODEC_STORED, len(body)
    return c, codec, len(body)


_ZC_DICT = False


def _init_compressor(level: int, dict_bytes: bytes | None):
    global _ZC, _ZC_DICT
    params = dict(level=level, write_content_size=True, write_checksum=True, write_dict_id=False)
    if dict_bytes:
        _ZC = zstandard.ZstdCompressor(dict_data=zstandard.ZstdCompressionDict(dict_bytes), **params)
        _ZC_DICT = True
    else:
        _ZC = zstandard.ZstdCompressor(**params)
        _ZC_DICT = False


def _log(msg):
    print(msg, file=sys.stderr, flush=True)


def cmd_convert(a):
    global _IDX
    t0 = time.time()
    _log(f"Indexing {a.input} ...")
    idx = index_zim(a.input, log=_log)
    if a.sample:
        idx = _subsample(idx, a.sample)
    n = len(idx.articles)
    _log(f"  {n} articles, {len(idx.aliases)} aliases ({time.time() - t0:.1f} s)")
    _IDX = idx

    ctx = mp.get_context("fork")
    tmpdir = a.tmpdir or os.path.dirname(os.path.abspath(a.output))
    errors = []
    with tempfile.TemporaryFile(dir=tmpdir) as raw:
        offsets = [0] * n
        sizes = [0] * n
        t1 = time.time()
        _log(f"Converting HTML with {a.jobs} workers ...")
        with ctx.Pool(a.jobs) as pool:
            done = 0
            for aid, body, err in pool.imap(_parse_worker, range(n), chunksize=64):
                offsets[aid] = raw.tell()
                sizes[aid] = len(body)
                raw.write(body)
                if err:
                    errors.append(err)
                done += 1
                if done % 5000 == 0:
                    _log(f"  {done}/{n}")
        _log(f"  done ({time.time() - t1:.1f} s), {sum(sizes) / 1e6:.1f} MB of tokens, {len(errors)} errors")

        def read_body(aid):
            raw.seek(offsets[aid])
            return raw.read(sizes[aid])

        dict_bytes = None
        if not a.no_dict:
            rng = random.Random(1)
            cand = [i for i in range(n) if sizes[i] > 0]
            rng.shuffle(cand)
            samples, total = [], 0
            for i in cand:
                if total > a.dict_sample_bytes:
                    break
                b = read_body(i)[:65536]
                samples.append(b)
                total += len(b)
            if len(samples) >= 32:
                t2 = time.time()
                try:
                    d = zstandard.train_dictionary(a.dict_size, samples, steps=a.dict_steps, threads=a.jobs)
                    dict_bytes = d.as_bytes()
                    _log(f"Trained {len(dict_bytes)} byte dictionary on {len(samples)} samples ({time.time() - t2:.1f} s)")
                except zstandard.ZstdError as ex:
                    _log(f"Dictionary training failed ({ex}); continuing without")
            else:
                _log("Too few articles for a dictionary; continuing without")

        meta = _metadata(idx, a)
        t3 = time.time()
        _log(f"Compressing (level {a.level}) and writing {a.output} ...")
        with ctx.Pool(a.jobs, initializer=_init_compressor, initargs=(a.level, dict_bytes)) as pool:
            def bodies():
                for aid in range(n):
                    yield (read_body(aid),)

            stats = PackWriter(a.output, a.max_volume_size).write(
                meta, idx.titles, idx.aliases,
                pool.imap(_compress_worker, bodies(), chunksize=64),
                dict_bytes, idx.main_id, word_index=not a.no_word_index,
            )
        _log(f"  done ({time.time() - t3:.1f} s)")

    total = sum(os.path.getsize(p) for p in _volume_paths(a.output))
    _log("")
    _log(f"Articles        {stats['articles']}")
    _log(f"Titles (index)  {stats['titles']}")
    _log(f"Volumes         {stats['volumes']}")
    _log(f"Token bytes     {stats['body_bytes'] / 1e6:.1f} MB")
    _log(f"Stored bytes    {stats['stored_bytes'] / 1e6:.1f} MB "
         f"(ratio {stats['body_bytes'] / max(1, stats['stored_bytes']):.2f})")
    _log(f"Word entries    {stats['word_entries']}")
    _log(f"Index + strings {(stats['index_bytes'] + stats['strings_bytes']) / 1e6:.1f} MB")
    _log(f"Largest article {stats['max_body'] / 1e3:.1f} KB")
    _log(f"Pack size       {total / 1e6:.1f} MB")
    _log(f"Total time      {time.time() - t0:.1f} s")
    if errors:
        _log(f"{len(errors)} articles failed to convert (stored empty); first few:")
        for e in errors[:10]:
            _log("  " + e)


def _volume_paths(path):
    yield path
    n = 1
    while os.path.exists(f"{path}.{n}"):
        yield f"{path}.{n}"
        n += 1


def _subsample(idx: ZimIndex, count: int) -> ZimIndex:
    """Deterministic subset for quick iterations; links outside it are dropped."""
    n = len(idx.articles)
    if count >= n:
        return idx
    step = n / count
    keep = sorted({int(i * step) for i in range(count)})
    if idx.main_id is not None and idx.main_id not in keep:
        keep = sorted(set(keep) | {idx.main_id})
    remap = {old: new for new, old in enumerate(keep)}
    out = ZimIndex(path=idx.path, metadata=idx.metadata)
    for old in keep:
        out.articles.append(idx.articles[old])
        out.titles.append(idx.titles[old])
    out.id_of = {p: i for i, p in enumerate(out.articles)}
    for path, old in idx.alias_of.items():
        if old in remap:
            out.alias_of[path] = remap[old]
    out.aliases = [(t, remap[o]) for t, o in idx.aliases if o in remap]
    out.main_id = remap.get(idx.main_id) if idx.main_id is not None else None
    return out


def _metadata(idx: ZimIndex, a) -> dict:
    m = idx.metadata
    meta = {
        "title": a.title or m.get("Title", ""),
        "description": m.get("Description", ""),
        "language": m.get("Language", ""),
        "date": m.get("Date", ""),
        "source": m.get("Source", ""),
        "license": a.license,
        "attribution": a.attribution or (
            f"Content from {m.get('Source', 'the source')} "
            f"({m.get('Date', 'unknown date')}), via Kiwix/openZIM. "
            f"Licensed under {a.license}. Text may have been simplified."
        ),
        "source_file": os.path.basename(idx.path),
        "generator": f"alexandria_convert {__version__}",
        "normalization": str(NORMALIZATION_VERSION),
    }
    return {k: v for k, v in meta.items() if v}


def cmd_info(a):
    r = PackReader(a.pack)
    print(f"Version      {r.version[0]}.{r.version[1]}")
    print(f"Articles     {r.article_count}")
    print(f"Titles       {r.title_count}")
    print(f"Word entries {r.word_count}")
    print(f"Volumes      {r.volume_count}")
    print(f"Max article  {r.max_article_size} bytes")
    print(f"Main article {r.main_id if r.main_id is None else f'{r.main_id} ({r.article(r.main_id).title})'}")
    for k, v in r.meta.items():
        print(f"meta.{k:<14} {v}")
    for typ, vol, off, ln, crc in r.sections:
        print(f"section {typ.to_bytes(4, 'little').decode()} vol {vol} off {off} len {ln} crc {crc:08x}")


def cmd_search(a):
    r = PackReader(a.pack)
    hits = r.search_words(a.query, a.limit) if a.words else r.search(a.query, a.limit)
    for key, display, aid, alias in hits:
        target = r.article(aid).title
        if alias and display != target:
            print(f"{aid:>7}  {display} → {target}")
        else:
            print(f"{aid:>7}  {display}")


def cmd_show(a):
    r = PackReader(a.pack)
    if a.what.startswith("#"):
        aid = int(a.what[1:])
    else:
        res = r.search(a.what, 1)
        if not res:
            sys.exit(f"not found: {a.what}")
        aid = res[0][2]
    art = r.article(aid)
    body = r.body(aid)
    if a.raw:
        sys.stdout.buffer.write(body)
        return
    print(f"# {art.title}  (#{aid}, {art.body_size} bytes, stored {art.stored_size})")
    print(to_text(body))


def cmd_verify(a):
    r = PackReader(a.pack)
    problems = r.verify()
    from .tokens import decode

    bad = 0
    for aid in range(r.article_count):
        try:
            for tok in decode(r.body(aid)):
                if tok[0] == "LINK_START" and tok[1] >= r.article_count:
                    raise ValueError(f"link to missing article {tok[1]}")
        except Exception as ex:
            bad += 1
            if bad <= 10:
                problems.append(f"article {aid}: {ex}")
    if bad:
        problems.append(f"{bad} bad articles in total")
    for p in problems:
        print(p)
    print("OK" if not problems else "FAILED")
    sys.exit(1 if problems else 0)


def main(argv=None):
    p = argparse.ArgumentParser(prog="alexandria_convert")
    sub = p.add_subparsers(dest="cmd", required=True)

    c = sub.add_parser("convert", help="convert a ZIM file to a pack")
    c.add_argument("input")
    c.add_argument("output")
    c.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    c.add_argument("--level", type=int, default=19, help="zstd level (default 19)")
    c.add_argument("--no-dict", action="store_true")
    c.add_argument("--no-word-index", action="store_true", help="omit the WIDX section")
    c.add_argument("--dict-size", type=int, default=112640)
    c.add_argument("--dict-sample-bytes", type=int, default=64 << 20)
    c.add_argument("--dict-steps", type=int, default=8,
                   help="dictionary parameter search steps (0 = exhaustive; slow)")
    c.add_argument("--sample", type=int, default=0, help="convert only N evenly spaced articles")
    c.add_argument("--max-volume-size", type=int, default=F.MAX_VOLUME_SIZE)
    c.add_argument("--title", default="")
    c.add_argument("--license", default="CC BY-SA 4.0")
    c.add_argument("--attribution", default="")
    c.add_argument("--tmpdir", default="")
    c.set_defaults(fn=cmd_convert)

    s = sub.add_parser("info")
    s.add_argument("pack")
    s.set_defaults(fn=cmd_info)

    s = sub.add_parser("search")
    s.add_argument("pack")
    s.add_argument("query")
    s.add_argument("--limit", type=int, default=20)
    s.add_argument("--words", action="store_true", help="search the word-start index")
    s.set_defaults(fn=cmd_search)

    s = sub.add_parser("show")
    s.add_argument("pack")
    s.add_argument("what", help="title or #ID")
    s.add_argument("--raw", action="store_true")
    s.set_defaults(fn=cmd_show)

    s = sub.add_parser("verify")
    s.add_argument("pack")
    s.set_defaults(fn=cmd_verify)

    a = p.parse_args(argv)
    a.fn(a)


if __name__ == "__main__":
    main()
