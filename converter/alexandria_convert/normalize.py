"""Title-key normalisation, version 1 (docs/pack-format.md §5.1)."""

import unicodedata

NORMALIZATION_VERSION = 1

_TRANSLIT = {
    "æ": "ae",
    "œ": "oe",
    "ø": "o",
    "đ": "d",
    "ð": "d",
    "ł": "l",
    "þ": "th",
    "ı": "i",
}
_APOSTROPHES = {"'", "`", "‘", "’", "ʼ"}


def title_key(title: str) -> str:
    s = unicodedata.normalize("NFKD", title)
    s = "".join(ch for ch in s if unicodedata.category(ch) != "Mn")
    s = s.casefold()
    s = "".join(_TRANSLIT.get(ch, ch) for ch in s)
    out = []
    for ch in s:
        if ch in _APOSTROPHES:
            continue
        o = ord(ch)
        if o < 0x80:
            if ("a" <= ch <= "z") or ("0" <= ch <= "9"):
                out.append(ch)
            else:
                out.append(" ")
        elif unicodedata.category(ch)[0] in ("L", "N"):
            out.append(ch)
        else:
            out.append(" ")
    key = " ".join("".join(out).split())
    if not key:
        key = title.casefold().strip()
    return key
