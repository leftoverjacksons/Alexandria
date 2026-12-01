"""Convert MediaWiki/Parsoid HTML (as stored in Kiwix ZIMs) to the Alexandria
article token stream (docs/pack-format.md §6).

The converter is deliberately conservative: anything it does not understand is
reduced to its text content.
"""

from __future__ import annotations

import re
from typing import Callable, Optional

import lxml.html
from lxml import etree

from . import tokens as T

Resolver = Callable[[str], Optional[int]]

# Elements whose entire subtree is dropped.
SKIP_TAGS = {
    "script", "style", "link", "meta", "noscript", "img", "figure", "audio",
    "video", "source", "track", "map", "svg", "button", "input", "form",
    "iframe", "object", "canvas", "nav", "picture", "head", "title",
}

# Elements carrying any of these classes are dropped.
SKIP_CLASSES = {
    "reference", "mw-ref", "mw-editsection", "navbox", "navbox-styles",
    "reflist", "references", "mw-references-wrap", "thumb", "gallery",
    "metadata", "ambox", "mbox-small", "sistersitebox", "portalbox",
    "side-box", "noprint", "mw-empty-elt", "zim-footer", "mw-cite-backlink",
    "printfooter", "catlinks", "mw-jump-link", "shortdescription", "toc",
    "vertical-navbox", "sidebar", "authority-control", "mw-authority-control",
    "stub", "mwe-math-fallback-image-inline", "mwe-math-fallback-image-display",
    "mw-kartographer-maplink", "noviewer", "mw-file-description",
    "infobox-image", "mw-default-size", "plainlinks-print", "geo-nondefault",
    "geo-multi-punct", "navigation-box", "refbegin", "reflist-columns",
    "citation", "error",
}

# Sections whose headings match these (case-insensitive) are dropped whole.
DROP_SECTIONS = {
    "references", "notes", "citations", "sources", "bibliography",
    "further reading", "external links", "footnotes", "notes and references",
    "references and notes", "works cited", "general references",
    "cited sources", "explanatory notes", "literature", "notes and citations",
    "sources cited", "general and cited references", "gallery",
}

BLOCK_CONTAINERS = {
    "p", "div", "blockquote", "center", "section", "article", "main",
    "header", "footer", "aside", "details", "summary", "figcaption",
    "body", "html",
}

_WS = re.compile(r"[ \t\n\r\f\v  -   　]+")
_CTRL = re.compile(r"[\x00-\x1f\x7f]")
_DISPLAYSTYLE = re.compile(r"^\{\\displaystyle\s*(.*)\}$", re.S)


def _classes(el) -> set:
    c = el.get("class")
    return set(c.split()) if c else set()


def _hidden(el) -> bool:
    st = el.get("style")
    if st:
        st = st.replace(" ", "").lower()
        if "display:none" in st:
            return True
    if el.get("hidden") is not None:
        return True
    return el.get("aria-hidden") == "true" and el.tag in ("span", "div")


def _heading_text(sec) -> Optional[str]:
    for child in sec:
        if not isinstance(child.tag, str):
            continue
        tag = child.tag
        if tag in ("h1", "h2", "h3", "h4", "h5", "h6"):
            return child.text_content()
        if tag == "div" and "mw-heading" in _classes(child):
            for h in child:
                if isinstance(h.tag, str) and h.tag[:1] == "h" and h.tag[1:].isdigit():
                    return h.text_content()
        # Only look at the first element child(ren) before content begins.
        if tag not in ("div",):
            return None
    return None


class Emitter:
    """Accumulates blocks into a token stream with whitespace normalisation.

    Removable bytes (a trailing space, trailing line breaks, empty style
    spans) are tracked by position, never by inspecting byte values, because
    opcode operands (LEB128 article IDs) can contain any byte value.
    """

    def __init__(self):
        self.out = bytearray()
        self.block: Optional[bytearray] = None
        self.btype = 0
        self.bparam = 0
        self.styles: list[list] = []  # [opcode bytes, offset before, offset after]
        self.first_para_hook: Optional[bytes] = None  # deferred content after first paragraph
        self._first_para_done = False
        self._reset_block_state()

    def _reset_block_state(self):
        self.has_text = False
        self.space = False           # a space is pending before the next text
        self.no_space = True         # suppress a space (start, after LB/CELL/space)
        self.soft_space_end = -1     # offset just after a removable space
        self.lb_start = -1           # trailing run of LINE_BREAKs: [lb_start, lb_end)
        self.lb_end = -1

    # -- blocks ---------------------------------------------------------
    def start_block(self, btype: int, param: int = 0):
        self.end_block()
        self.block = bytearray()
        self.btype, self.bparam = btype, param
        self._reset_block_state()
        for st in self.styles:
            st[1] = len(self.block)
            self.block += st[0]
            st[2] = len(self.block)

    def ensure_block(self, btype: int = T.PARAGRAPH, param: int = 0):
        if self.block is None:
            self.start_block(btype, param)

    def _strip_soft_space(self):
        if self.soft_space_end >= 0 and self.soft_space_end == len(self.block):
            del self.block[-1]
            self.soft_space_end = -1

    def end_block(self):
        if self.block is None:
            return
        blk = self.block
        if self.lb_end == len(blk):
            del blk[self.lb_start:]
        self._strip_soft_space()
        for st in reversed(self.styles):
            self._close(st)
        self._strip_soft_space()
        if self.has_text:
            self.out += bytes((T.BLOCK, self.btype, self.bparam))
            self.out += blk
            if (
                self.first_para_hook is not None
                and not self._first_para_done
                and self.btype == T.PARAGRAPH
            ):
                self.out += self.first_para_hook
                self._first_para_done = True
        self.block = None
        self._reset_block_state()

    def finish(self) -> bytes:
        self.end_block()
        if self.first_para_hook is not None and not self._first_para_done:
            self.out += self.first_para_hook
            self._first_para_done = True
        return bytes(self.out)

    # -- inline -----------------------------------------------------------
    def text(self, s: str):
        if not s:
            return
        s = _WS.sub(" ", _CTRL.sub(" ", s))
        if not s:
            return
        if s == " ":
            if self.block is not None and self.has_text:
                self.space = True
            return
        self.ensure_block()
        lead, trail = s[0] == " ", s[-1] == " "
        s = s.strip(" ")
        if (lead or self.space) and self.has_text and not self.no_space:
            self.block += b" "
        self.block += s.encode("utf-8")
        self.has_text = True
        self.no_space = False
        self.space = trail

    def _append_lb(self):
        if self.lb_end != len(self.block):
            self.lb_start = len(self.block)
        self.block.append(T.LINE_BREAK)
        self.lb_end = len(self.block)

    def raw_text(self, s: str):
        """Text inside <pre>: keep spaces, map newlines to LINE_BREAK."""
        self.ensure_block(T.PREFORMATTED)
        s = s.replace("\r\n", "\n").replace("\t", "    ")
        for i, part in enumerate(s.split("\n")):
            if i and self.has_text:
                self._append_lb()
            part = _CTRL.sub(" ", part)
            if part.strip() or (part and self.has_text):
                self.block += part.encode("utf-8")
                self.has_text = self.has_text or bool(part.strip())

    def _flush_space(self):
        if self.space and self.has_text and not self.no_space:
            self.block += b" "
            self.soft_space_end = len(self.block)
            self.no_space = True
        self.space = False

    def _close(self, st):
        if len(self.block) == st[2]:
            del self.block[st[1]:]  # nothing inside: drop the opening opcode
        else:
            self.block.append(_OFF_FOR[st[0][0]])

    def style_on(self, op: bytes):
        self.ensure_block()
        self._flush_space()
        start = len(self.block)
        self.block += op
        self.styles.append([op, start, len(self.block)])

    def style_off(self, op_on: bytes):
        # Pop the matching ON (search from the top for robustness).
        for i in range(len(self.styles) - 1, -1, -1):
            if self.styles[i][0] == op_on:
                st = self.styles.pop(i)
                if self.block is not None:
                    if i == len(self.styles):
                        self._close(st)
                    else:
                        self.block.append(_OFF_FOR[op_on[0]])
                return

    def line_break(self):
        if self.block is not None and self.has_text:
            self._strip_soft_space()
            self._append_lb()
            self.space = False
            self.no_space = True

    def cell(self):
        self.ensure_block(T.TABLE_ROW)
        self._strip_soft_space()
        self.block.append(T.CELL)
        self.space = False
        self.no_space = True


_OFF_FOR = {
    T.BOLD_ON: T.BOLD_OFF,
    T.ITALIC_ON: T.ITALIC_OFF,
    T.LINK_START: T.LINK_END,
    T.SUP_ON: T.SUP_OFF,
    T.SUB_ON: T.SUB_OFF,
}


class Converter:
    def __init__(self, resolve: Resolver, self_id: Optional[int] = None):
        self.resolve = resolve
        self.self_id = self_id

    # Modes: "flow" (block structure allowed), "inline" (inside a block),
    # "cell" (inside a table cell: block structure is flattened).
    def convert(self, html: bytes | str) -> bytes:
        if isinstance(html, bytes):
            html = html.decode("utf-8", errors="replace")
        if not html.strip():
            return b""
        try:
            doc = lxml.html.fromstring(html)
        except (etree.ParserError, ValueError):
            return b""
        roots = doc.xpath('//div[contains(concat(" ", normalize-space(@class), " "), " mw-parser-output ")]')
        root = roots[0] if roots else (doc.find("body") if doc.find("body") is not None else doc)
        em = Emitter()
        self._infobox_deferred: Optional[bytes] = None
        self._lead = True
        self._children(root, em, "flow", 0, T.PARAGRAPH, False)
        return em.finish()

    # -- traversal --------------------------------------------------------
    def _children(self, el, em, mode, depth, ptype, pre):
        if el.text:
            self._text(el.text, em, mode, ptype, pre)
        for child in el:
            self._node(child, em, mode, depth, ptype, pre)
            if child.tail:
                self._text(child.tail, em, mode, ptype, pre)

    def _text(self, s, em, mode, ptype, pre):
        if pre:
            em.raw_text(s)
            return
        if mode == "flow" and em.block is None:
            if not s.strip():
                return
            em.ensure_block(ptype)
        em.text(s)

    def _node(self, el, em, mode, depth, ptype, pre):
        tag = el.tag
        if not isinstance(tag, str):  # comments, processing instructions
            return
        tag = tag.lower()
        if tag in SKIP_TAGS:
            return
        cls = _classes(el)
        if cls & SKIP_CLASSES or _hidden(el) or el.get("id") == "toc":
            return
        if el.get("role") == "navigation":
            return

        # Math: use the TeX alt text.
        if "mwe-math-element" in cls or tag == "math":
            alt = None
            for m in el.iter("math"):
                alt = m.get("alttext")
                break
            if alt is None:
                alt = el.get("alttext")
            if alt:
                mm = _DISPLAYSTYLE.match(alt.strip())
                if mm:
                    alt = mm.group(1)
                self._text(alt, em, mode, ptype, pre)
            return

        if tag == "section":
            ht = _heading_text(el)
            if ht is not None:
                self._lead = False
                if ht.strip().lower() in DROP_SECTIONS:
                    return
            self._block_container(el, em, mode, depth, ptype, pre)
            return

        if tag in ("h1", "h2", "h3", "h4", "h5", "h6"):
            level = int(tag[1])
            if mode == "flow":
                em.start_block(T.HEADING, max(2, level))
                self._children_nolinks(el, em)
                em.end_block()
            else:
                em.style_on(bytes((T.BOLD_ON,)))
                self._children(el, em, mode, depth, ptype, pre)
                em.style_off(bytes((T.BOLD_ON,)))
            return

        if "hatnote" in cls and mode == "flow":
            em.start_block(T.NOTE)
            self._children(el, em, "inline", depth, T.NOTE, pre)
            em.end_block()
            return

        if tag == "table":
            self._table(el, em, mode, depth, ptype, pre, cls)
            return

        if tag in ("ul", "ol"):
            self._list(el, em, mode, depth, ptype, pre, ordered=(tag == "ol"))
            return
        if tag == "li":  # stray <li> outside a list
            self._list_item(el, em, mode, depth or 1, False, ptype, pre)
            return

        if tag == "dl":
            for child in el:
                if not isinstance(child.tag, str):
                    continue
                if child.tag in ("dt", "dd"):
                    if mode == "flow":
                        em.start_block(T.DEF_TERM if child.tag == "dt" else T.DEF_DESC)
                        self._children(child, em, "inline", depth, ptype, pre)
                        em.end_block()
                    else:
                        em.line_break()
                        self._children(child, em, mode, depth, ptype, pre)
                else:
                    self._node(child, em, mode, depth, ptype, pre)
            return

        if tag == "pre":
            if mode == "flow":
                em.start_block(T.PREFORMATTED)
                self._children(el, em, "inline", depth, ptype, True)
                em.end_block()
            else:
                em.line_break()
                self._children(el, em, mode, depth, ptype, pre)
            return

        if tag == "blockquote":
            if mode == "flow":
                em.end_block()
                self._children(el, em, "flow", depth, T.QUOTE, pre)
                em.end_block()
            else:
                self._children(el, em, mode, depth, ptype, pre)
            return

        if tag == "p":
            if mode == "flow":
                em.start_block(ptype)
                self._children(el, em, "inline", depth, ptype, pre)
                em.end_block()
            else:
                em.line_break()
                self._children(el, em, mode, depth, ptype, pre)
                em.line_break()
            return

        if tag in BLOCK_CONTAINERS:
            self._block_container(el, em, mode, depth, ptype, pre)
            return

        if tag == "br":
            em.line_break()
            return

        if tag in ("b", "strong"):
            self._styled(el, em, mode, depth, ptype, pre, T.BOLD_ON)
            return
        if tag in ("i", "em", "var", "cite", "dfn"):
            self._styled(el, em, mode, depth, ptype, pre, T.ITALIC_ON)
            return
        if tag == "sup":
            self._styled(el, em, mode, depth, ptype, pre, T.SUP_ON)
            return
        if tag == "sub":
            self._styled(el, em, mode, depth, ptype, pre, T.SUB_ON)
            return

        if tag == "a":
            self._link(el, em, mode, depth, ptype, pre)
            return

        # Everything else (span, abbr, small, code, ...) is transparent.
        self._children(el, em, mode, depth, ptype, pre)

    def _block_container(self, el, em, mode, depth, ptype, pre):
        if mode == "flow":
            em.end_block()
            self._children(el, em, "flow", depth, ptype, pre)
            em.end_block()
        else:
            em.line_break()
            self._children(el, em, mode, depth, ptype, pre)
            em.line_break()

    def _styled(self, el, em, mode, depth, ptype, pre, on_code):
        if mode == "flow" and em.block is None:
            if not el.text_content().strip():
                return
            em.ensure_block(ptype)
        op = bytes((on_code,))
        em.style_on(op)
        self._children(el, em, mode, depth, ptype, pre)
        em.style_off(op)

    def _children_nolinks(self, el, em):
        """Heading content: text only, no links or styles."""
        em.text(el.text_content())

    def _link(self, el, em, mode, depth, ptype, pre):
        href = el.get("href")
        target = None
        if href and "mw-selflink" not in _classes(el):
            target = self.resolve(href)
        if target is None or target == self.self_id:
            self._children(el, em, mode, depth, ptype, pre)
            return
        if mode == "flow" and em.block is None:
            em.ensure_block(ptype)
        op = bytes((T.LINK_START,)) + T.uleb128(target)
        em.style_on(op)
        self._children(el, em, mode, depth, ptype, pre)
        em.style_off(op)

    # -- lists --------------------------------------------------------------
    def _list(self, el, em, mode, depth, ptype, pre, ordered):
        if mode == "cell":
            for li in el:
                if isinstance(li.tag, str) and li.tag == "li":
                    em.line_break()
                    em.text("• ")
                    self._children(li, em, "cell", depth, ptype, pre)
                elif isinstance(li.tag, str):
                    self._node(li, em, mode, depth, ptype, pre)
            return
        d = min(depth + 1, 0x7F)
        for li in el:
            if not isinstance(li.tag, str):
                continue
            if li.tag == "li":
                self._list_item(li, em, mode, d, ordered, ptype, pre)
            else:
                self._node(li, em, "flow", d, ptype, pre)
        em.end_block()

    def _list_item(self, li, em, mode, depth, ordered, ptype, pre):
        if _classes(li) & SKIP_CLASSES or _hidden(li):
            return
        param = (depth & 0x7F) | (0x80 if ordered else 0)
        em.start_block(T.LIST_ITEM, param)
        # Children: inline content stays in this item; nested lists start
        # new items at depth+1.
        if li.text:
            em.text(li.text)
        for child in li:
            if isinstance(child.tag, str) and child.tag in ("ul", "ol"):
                self._list(child, em, "flow", depth, ptype, pre, child.tag == "ol")
            elif isinstance(child.tag, str) and child.tag in ("p", "div") and not (_classes(child) & SKIP_CLASSES):
                if em.block is None:
                    em.start_block(T.LIST_ITEM, param)
                em.line_break()
                self._children(child, em, "inline", depth, ptype, pre)
            else:
                if em.block is None and isinstance(child.tag, str):
                    em.start_block(T.LIST_ITEM, param)
                self._node(child, em, "inline", depth, ptype, pre)
            if child.tail:
                if em.block is None and child.tail.strip():
                    em.start_block(T.LIST_ITEM, param)
                em.text(child.tail)
        em.end_block()

    # -- tables -------------------------------------------------------------
    def _rows(self, table):
        for child in table:
            if not isinstance(child.tag, str):
                continue
            if child.tag == "tr":
                yield child
            elif child.tag in ("thead", "tbody", "tfoot"):
                for tr in child:
                    if isinstance(tr.tag, str) and tr.tag == "tr":
                        yield tr

    def _table(self, el, em, mode, depth, ptype, pre, cls):
        if mode != "flow":
            # Flatten nested tables: rows become line breaks, cells spaces.
            for tr in self._rows(el):
                em.line_break()
                first = True
                for cell in tr:
                    if not isinstance(cell.tag, str) or cell.tag not in ("td", "th"):
                        continue
                    if not first:
                        em.text(" · ")
                    first = False
                    self._children(cell, em, "cell", depth, ptype, pre)
            return

        if "infobox" in cls and self._lead:
            # Render the infobox separately and place it after the lead's
            # first paragraph, so reading starts with prose.
            sub = Emitter()
            self._emit_table(el, sub, depth, ptype)
            data = sub.finish()
            if data:
                if em.first_para_hook is None and not em._first_para_done:
                    em.first_para_hook = data
                else:
                    em.end_block()
                    em.out += data
            return

        em.end_block()
        self._emit_table(el, em, depth, ptype)

    def _emit_table(self, el, em, depth, ptype):
        for child in el:
            if isinstance(child.tag, str) and child.tag == "caption":
                em.start_block(T.CAPTION)
                self._children(child, em, "cell", depth, ptype, False)
                em.end_block()
        for tr in self._rows(el):
            if _classes(tr) & SKIP_CLASSES or _hidden(tr):
                continue
            cells = [c for c in tr if isinstance(c.tag, str) and c.tag in ("td", "th")]
            cells = [c for c in cells if not (_classes(c) & SKIP_CLASSES) and not _hidden(c)]
            if not cells:
                continue
            header = all(c.tag == "th" for c in cells)
            em.start_block(T.TABLE_ROW, 1 if header else 0)
            for i, cell in enumerate(cells):
                if i:
                    em.cell()
                self._children(cell, em, "cell", depth, ptype, False)
            em.end_block()
        em.end_block()


def html_to_tokens(html, resolve: Resolver, self_id: Optional[int] = None) -> bytes:
    return Converter(resolve, self_id).convert(html)
