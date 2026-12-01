"""Article body token stream (docs/pack-format.md §6): encoder and decoder."""

from __future__ import annotations

BLOCK = 0x01
BOLD_ON = 0x02
BOLD_OFF = 0x03
ITALIC_ON = 0x04
ITALIC_OFF = 0x05
LINK_START = 0x06
LINK_END = 0x07
CELL = 0x08
LINE_BREAK = 0x0A
SUP_ON = 0x10
SUP_OFF = 0x11
SUB_ON = 0x12
SUB_OFF = 0x13
EXT = 0x1E

# Block types
PARAGRAPH = 1
HEADING = 2
LIST_ITEM = 3
TABLE_ROW = 4
QUOTE = 5
PREFORMATTED = 6
CAPTION = 7
NOTE = 8
DEF_TERM = 9
DEF_DESC = 10

BLOCK_NAMES = {
    PARAGRAPH: "PARAGRAPH",
    HEADING: "HEADING",
    LIST_ITEM: "LIST_ITEM",
    TABLE_ROW: "TABLE_ROW",
    QUOTE: "QUOTE",
    PREFORMATTED: "PREFORMATTED",
    CAPTION: "CAPTION",
    NOTE: "NOTE",
    DEF_TERM: "DEF_TERM",
    DEF_DESC: "DEF_DESC",
}

SIMPLE_OPS = {
    BOLD_ON: "BOLD_ON",
    BOLD_OFF: "BOLD_OFF",
    ITALIC_ON: "ITALIC_ON",
    ITALIC_OFF: "ITALIC_OFF",
    LINK_END: "LINK_END",
    CELL: "CELL",
    LINE_BREAK: "LINE_BREAK",
    SUP_ON: "SUP_ON",
    SUP_OFF: "SUP_OFF",
    SUB_ON: "SUB_ON",
    SUB_OFF: "SUB_OFF",
}


def uleb128(n: int) -> bytes:
    if n < 0:
        raise ValueError("uleb128 of negative number")
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def read_uleb128(buf: bytes, pos: int) -> tuple[int, int]:
    result = 0
    shift = 0
    for i in range(5):
        if pos >= len(buf):
            raise ValueError("truncated uleb128")
        b = buf[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        if not b & 0x80:
            return result, pos
        shift += 7
    raise ValueError("uleb128 too long")


def decode(body: bytes):
    """Yield (op, *args) tuples. Text is yielded as ("TEXT", str)."""
    pos = 0
    n = len(body)
    while pos < n:
        b = body[pos]
        if b >= 0x20:
            end = pos
            while end < n and body[end] >= 0x20:
                end += 1
            yield ("TEXT", body[pos:end].decode("utf-8"))
            pos = end
            continue
        pos += 1
        if b == BLOCK:
            if pos + 2 > n:
                raise ValueError("truncated BLOCK")
            yield ("BLOCK", body[pos], body[pos + 1])
            pos += 2
        elif b == LINK_START:
            aid, pos = read_uleb128(body, pos)
            yield ("LINK_START", aid)
        elif b == EXT:
            if pos >= n:
                raise ValueError("truncated EXT")
            etype = body[pos]
            ln, pos = read_uleb128(body, pos + 1)
            if pos + ln > n:
                raise ValueError("truncated EXT payload")
            yield ("EXT", etype, body[pos : pos + ln])
            pos += ln
        elif b in SIMPLE_OPS:
            yield (SIMPLE_OPS[b],)
        else:
            raise ValueError(f"reserved opcode 0x{b:02x} at {pos - 1}")


def to_text(body: bytes, title_of=None) -> str:
    """Plain-text rendering, for debugging and tests."""
    lines: list[str] = []
    cur: list[str] = []
    prefix = ""

    def flush():
        if cur or prefix:
            lines.append(prefix + "".join(cur))

    for tok in decode(body):
        op = tok[0]
        if op == "BLOCK":
            flush()
            cur = []
            btype, param = tok[1], tok[2]
            if btype == HEADING:
                prefix = "#" * param + " "
            elif btype == LIST_ITEM:
                depth = param & 0x7F
                prefix = "  " * (depth - 1) + ("1. " if param & 0x80 else "- ")
            elif btype == TABLE_ROW:
                prefix = "| "
            elif btype == QUOTE:
                prefix = "> "
            elif btype == NOTE:
                prefix = "(note) "
            else:
                prefix = ""
        elif op == "TEXT":
            cur.append(tok[1])
        elif op == "CELL":
            cur.append(" | ")
        elif op == "LINE_BREAK":
            cur.append("\n")
        elif op == "LINK_START":
            cur.append("[")
        elif op == "LINK_END":
            cur.append("]")
    flush()
    return "\n".join(lines)
