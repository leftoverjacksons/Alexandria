from alexandria_convert import tokens as T
from alexandria_convert.html2tok import html_to_tokens
from alexandria_convert.normalize import title_key

from conftest import page

LINKS = {"Heart": 1, "Aspirin": 2, "dir/Sub_page": 3}


def resolve(href):
    return LINKS.get(href.split("#")[0])


def conv(body, self_id=None):
    return html_to_tokens(page("X", body), resolve, self_id)


def text(body):
    return T.to_text(conv(body))


def test_normalization_examples_from_spec():
    assert title_key("Ménière's disease") == "menieres disease"
    assert title_key("Myocardial infarction") == "myocardial infarction"
    assert title_key("COVID-19") == "covid 19"
    assert title_key("α-Synuclein") == "α synuclein"
    assert title_key("Æsir — Þór") == "aesir thor"
    assert title_key("???") == "???"  # empty after rules -> casefolded title


def test_paragraph_whitespace_and_styles():
    out = conv("<p>  Hello   <b>bold</b>  and <i> italic </i>world. </p>")
    assert out == (
        bytes([T.BLOCK, T.PARAGRAPH, 0]) + b"Hello " + bytes([T.BOLD_ON]) + b"bold"
        + bytes([T.BOLD_OFF]) + b" and " + bytes([T.ITALIC_ON]) + b"italic" + bytes([T.ITALIC_OFF])
        + b" world."
    )


def test_links_resolved_and_unresolved():
    out = conv('<p>See <a href="Heart">the heart</a>, <a href="https://x.org">web</a> and '
               '<a href="Missing">missing</a>.</p>')
    toks = list(T.decode(out))
    assert ("LINK_START", 1) in toks
    assert T.to_text(out) == "See [the heart], web and missing."


def test_self_link_is_plain_text():
    out = conv('<p><a href="Heart">Heart</a></p>', self_id=1)
    assert not any(t[0] == "LINK_START" for t in T.decode(out))


def test_references_and_dropped_sections():
    body = (
        '<section><p>Fact.<sup class="mw-ref reference"><a href="#cite">[1]</a></sup></p></section>'
        '<section><div class="mw-heading mw-heading2"><h2>Signs</h2></div><p>Pain.</p></section>'
        '<section><div class="mw-heading mw-heading2"><h2>References</h2></div>'
        '<ol class="references"><li>Ref</li></ol></section>'
        '<section><div class="mw-heading mw-heading2"><h2>External links</h2></div><p>x</p></section>'
    )
    assert text(body) == "Fact.\n## Signs\nPain."


def test_lists_nested_and_ordered():
    body = "<ul><li>A<ul><li>A1</li></ul></li><li>B</li></ul><ol><li>One</li></ol>"
    assert text(body) == "- A\n  - A1\n- B\n1. One"
    toks = [t for t in T.decode(conv(body)) if t[0] == "BLOCK"]
    assert toks[1] == ("BLOCK", T.LIST_ITEM, 2)
    assert toks[3] == ("BLOCK", T.LIST_ITEM, 1 | 0x80)


def test_table_rows_cells_and_header():
    body = ("<table><caption>Doses</caption><tr><th>Drug</th><th>Dose</th></tr>"
            "<tr><td><a href='Aspirin'>Aspirin</a></td><td>300 mg<br>once</td></tr></table>")
    out = conv(body)
    blocks = [t for t in T.decode(out) if t[0] == "BLOCK"]
    assert blocks == [("BLOCK", T.CAPTION, 0), ("BLOCK", T.TABLE_ROW, 1), ("BLOCK", T.TABLE_ROW, 0)]
    assert T.to_text(out) == "Doses\n| Drug | Dose\n| [Aspirin] | 300 mg\nonce"


def test_infobox_moved_after_first_paragraph():
    body = ('<section><table class="infobox"><tr><th>Specialty</th><td>Cardiology</td></tr></table>'
            "<p>Lead paragraph.</p><p>Second.</p></section>")
    assert text(body) == "Lead paragraph.\n| Specialty | Cardiology\nSecond."


def test_hatnote_heading_quote_pre_defs():
    body = ('<div class="hatnote">Not to be confused with X.</div>'
            "<h3>Sub <a href='Heart'>head</a></h3><blockquote><p>Quoted</p></blockquote>"
            "<pre>a  b\nc</pre><dl><dt>Term</dt><dd>Desc</dd></dl>")
    out = conv(body)
    blocks = [t[1:] for t in T.decode(out) if t[0] == "BLOCK"]
    assert blocks == [(T.NOTE, 0), (T.HEADING, 3), (T.QUOTE, 0), (T.PREFORMATTED, 0),
                      (T.DEF_TERM, 0), (T.DEF_DESC, 0)]
    assert b"a  b\nc" in out  # pre keeps spaces; newline is LINE_BREAK (0x0A)
    assert not any(t[0] == "LINK_START" for t in T.decode(out))  # no links in headings


def test_hidden_math_sup_sub_and_controls():
    body = ('<p>H<sub>2</sub>O x<sup>2</sup> <span style="display: none">hidden</span>'
            '<span class="mwe-math-element"><math alttext="{\\displaystyle a+b}"></math></span>'
            "tab\there\x07</p>")
    out = conv(body)
    assert T.to_text(out) == "H2O x2 a+btab here"
    assert bytes([T.SUB_ON]) + b"2" + bytes([T.SUB_OFF]) in out
    assert all(b >= 0x20 or b in (1, 2, 3, 4, 5, 6, 7, 8, 10, 16, 17, 18, 19) for b in out[3:])


def test_empty_and_unbalanced_input():
    assert conv("") == b""
    assert conv("<p>   </p><p><b></b></p>") == b""
    out = conv("<p><b>open bold<p>next</p>")
    for _ in T.decode(out):  # must decode cleanly
        pass


def test_every_body_starts_with_block():
    out = conv("loose text <b>here</b><p>para</p>")
    assert out[0] == T.BLOCK
    assert T.to_text(out) == "loose text here\npara"


def test_link_ids_whose_bytes_look_like_whitespace_or_opcodes():
    # Regression: LEB128 bytes of article IDs (e.g. 10 = 0x0A, 32 = 0x20,
    # 0x2D2 -> D2 05) must never be mistaken for text or trimmed.
    ids = {"A": 10, "B": 32, "C": 2, "D": 0x2D2, "E": 0x0A << 7 | 0x05, "F": 3}

    def res(h):
        return ids.get(h)

    for name, aid in ids.items():
        for inner in ("μ", "κ-opioid", "x", "", " ", "<br>", "<b></b>"):
            html = page("X", f'<p>a <a href="{name}">{inner}</a> <b><a href="{name}">{inner}</a></b></p>'
                             f'<ul><li><a href="{name}">{inner}</a> </li></ul>')
            out = html_to_tokens(html, res)
            toks = list(T.decode(out))  # must not raise
            for t in toks:
                if t[0] == "LINK_START":
                    assert t[1] == aid
            opens = sum(t[0] == "LINK_START" for t in toks)
            assert opens == sum(t[0] == "LINK_END" for t in toks)


def test_random_html_always_decodes():
    import random

    rng = random.Random(7)
    tags = ["b", "i", "sup", "sub", "a", "span", "p", "br", "li", "ul", "td", "tr", "table", "div"]
    ids = {f"L{i}": i for i in range(0, 400, 3)}

    def frag(depth):
        parts = []
        for _ in range(rng.randint(0, 4)):
            r = rng.random()
            if r < 0.4 or depth > 4:
                parts.append(rng.choice(["", " ", "  x ", "μ", "κ ", "word", "\n", "\t", "é", "a b"]))
            else:
                t = rng.choice(tags)
                if t == "br":
                    parts.append("<br>")
                elif t == "a":
                    parts.append(f'<a href="L{rng.randrange(0, 400)}">{frag(depth + 1)}</a>')
                else:
                    parts.append(f"<{t}>{frag(depth + 1)}</{t}>")
        return "".join(parts)

    for _ in range(400):
        out = html_to_tokens(page("X", frag(0)), ids.get)
        depth = 0
        for tok in T.decode(out):
            if tok[0] == "LINK_START":
                assert tok[1] in ids.values()
            if tok[0] == "TEXT":
                assert "  " not in tok[1]
        assert not out or out[0] == T.BLOCK
