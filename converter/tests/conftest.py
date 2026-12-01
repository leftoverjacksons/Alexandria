import os
import pathlib

import pytest
from libzim.writer import Creator, Hint, Item, StringProvider

ROOT = pathlib.Path(__file__).resolve().parents[2]


class HtmlItem(Item):
    def __init__(self, path, title, html, mimetype="text/html"):
        super().__init__()
        self.path, self.title, self.html, self.mimetype = path, title, html, mimetype

    def get_path(self):
        return self.path

    def get_title(self):
        return self.title

    def get_mimetype(self):
        return self.mimetype

    def get_contentprovider(self):
        return StringProvider(self.html)

    def get_hints(self):
        return {Hint.FRONT_ARTICLE: self.mimetype == "text/html"}


def page(title, body):
    """Minimal Parsoid-like page as produced by mwoffliner."""
    return (
        f"<!DOCTYPE html><html><head><title>{title}</title><style>x{{}}</style></head><body>"
        f'<div id="mw-content-text"><div class="mw-parser-output">{body}</div></div>'
        f'<div class="zim-footer">This article is issued from Wikipedia.</div></body></html>'
    )


def make_zim(path, articles, redirects=(), main=None, extra_items=()):
    """articles: list of (path, title, body_html); redirects: (path, title, target)."""
    with Creator(str(path)).config_indexing(False, "eng") as c:
        if main:
            c.set_mainpath(main)
        for k, v in {
            "Title": "Test Encyclopedia",
            "Description": "Synthetic test content",
            "Language": "eng",
            "Date": "2026-01-02",
            "Source": "test.example",
            "Creator": "tests",
            "Publisher": "tests",
            "Name": "test_en_all",
        }.items():
            c.add_metadata(k, v)
        for p, t, body in articles:
            c.add_item(HtmlItem(p, t, page(t, body)))
        for p, t, mime, data in extra_items:
            c.add_item(HtmlItem(p, t, data, mimetype=mime))
        for p, t, target in redirects:
            c.add_redirection(p, t, target, {Hint.FRONT_ARTICLE: True})
    return path


@pytest.fixture
def alx_bin():
    b = pathlib.Path(os.environ.get("ALX_BIN", ROOT / "build" / "alx"))
    if not b.exists():
        pytest.skip(f"C tool not built ({b}); run cmake first")
    return str(b)
