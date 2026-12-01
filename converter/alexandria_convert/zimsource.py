"""Enumerate articles and redirects in a Kiwix ZIM file and resolve links."""

from __future__ import annotations

import posixpath
from dataclasses import dataclass, field
from typing import Optional
from urllib.parse import unquote, urlsplit

from libzim.reader import Archive


@dataclass
class ZimIndex:
    path: str
    articles: list[str] = field(default_factory=list)  # article ID -> path
    titles: list[str] = field(default_factory=list)  # article ID -> title
    id_of: dict[str, int] = field(default_factory=dict)  # path -> article ID
    aliases: list[tuple[str, int]] = field(default_factory=list)  # (title, article ID)
    alias_of: dict[str, int] = field(default_factory=dict)  # redirect path -> article ID
    main_id: Optional[int] = None
    metadata: dict[str, str] = field(default_factory=dict)

    def resolve_path(self, path: str) -> Optional[int]:
        aid = self.id_of.get(path)
        if aid is None:
            aid = self.alias_of.get(path)
        return aid

    def resolver_for(self, article_path: str):
        base = posixpath.dirname(article_path)

        def resolve(href: str) -> Optional[int]:
            if not href or href.startswith("#"):
                return None
            parts = urlsplit(href)
            if parts.scheme or parts.netloc:
                return None
            p = unquote(parts.path)
            if not p:
                return None
            if p.startswith("/"):
                p = p.lstrip("/")
            else:
                p = posixpath.normpath(posixpath.join(base, p)) if base else posixpath.normpath(p)
            if p.startswith("./"):
                p = p[2:]
            return self.resolve_path(p)

        return resolve


def _is_html(mimetype: str) -> bool:
    return mimetype.split(";")[0].strip() == "text/html"


META_KEYS = ["Title", "Description", "Language", "Date", "Source", "Creator",
             "Publisher", "Name", "Flavour", "Scraper", "License"]


def index_zim(zim_path: str, log=print) -> ZimIndex:
    arc = Archive(zim_path)
    if not arc.has_new_namespace_scheme:
        raise SystemExit("Only ZIM files using the new namespace scheme are supported")
    idx = ZimIndex(path=zim_path)
    for k in META_KEYS:
        try:
            idx.metadata[k] = bytes(arc.get_metadata(k)).decode("utf-8", "replace")
        except Exception:
            pass

    n = arc.entry_count
    html_entries: list[tuple[str, str]] = []
    redirects: list[tuple[str, str, str]] = []  # (path, title, target path)
    for i in range(n):
        e = arc.get_entry_by_id(i)
        if e.is_redirect:
            try:
                tgt = e.get_redirect_entry()
            except Exception:
                continue
            redirects.append((e.path, e.title, tgt.path))
        else:
            if _is_html(e.get_item().mimetype):
                html_entries.append((e.path, e.title))
        if log and i and i % 100000 == 0:
            log(f"  indexed {i}/{n} entries")

    html_entries.sort(key=lambda t: t[0])
    for aid, (path, title) in enumerate(html_entries):
        idx.articles.append(path)
        idx.titles.append(title or path.replace("_", " "))
        idx.id_of[path] = aid

    # Resolve redirect chains (libzim's get_redirect_entry follows one step).
    red_target = {p: t for p, _, t in redirects}
    for path, title, target in redirects:
        seen = 0
        while target not in idx.id_of and target in red_target and seen < 16:
            target = red_target[target]
            seen += 1
        aid = idx.id_of.get(target)
        if aid is None:
            continue
        idx.alias_of[path] = aid
        idx.aliases.append((title or path.replace("_", " "), aid))

    if arc.has_main_entry:
        me = arc.main_entry
        try:
            p = me.get_redirect_entry().path if me.is_redirect else me.path
            idx.main_id = idx.resolve_path(p)
        except Exception:
            idx.main_id = None
    return idx
