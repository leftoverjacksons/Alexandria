"""Drive the reader UI headlessly (alx-sim --headless) against a synthetic
pack and check the resulting states and snapshots."""

import pathlib
import subprocess

import pytest

from alexandria_convert.packreader import PackReader

from conftest import ROOT
from test_roundtrip import build

FONTS = ROOT / "assets" / "fonts"


@pytest.fixture
def sim_bin(alx_bin):
    b = pathlib.Path(alx_bin).with_name("alx-sim")
    if not b.exists():
        pytest.skip("alx-sim not built")
    return str(b)


@pytest.fixture(scope="module")
def pack(tmp_path_factory):
    return build(tmp_path_factory.mktemp("ui"))


def run(sim_bin, pack, events, profile="spectra6", shots=None, extra=()):
    args = [sim_bin, str(pack), "--fonts", str(FONTS), "--profile", profile, "--headless", "--events", events]
    if shots:
        args += ["--shots", str(shots)]
    out = subprocess.run([*args, *extra], capture_output=True, text=True, check=True).stdout
    return out.strip().splitlines()


def state(sim_bin, pack, events, **kw):
    return run(sim_bin, pack, events, **kw)[-1]


def ids(pack):
    r = PackReader(str(pack))
    return {r.article(i).title: i for i in range(r.article_count)}


def test_home(sim_bin, pack):
    assert state(sim_bin, pack, "") == "home sel=Search"
    assert state(sim_bin, pack, "r+1") == "home sel=Random article"
    assert state(sim_bin, pack, "r+99") == "home sel=About this pack"  # clamps


def test_search_and_open(sim_bin, pack):
    t = ids(pack)
    assert state(sim_bin, pack, "p type:heart_att") == "search q='heart att' wheel=t results=1 wheel_mode=1"
    # Redirect resolves to the article; results come back after BACK.
    s = state(sim_bin, pack, "p type:heart_att results p p")
    assert s.startswith(f"article id={t['Myocardial infarction']} page=1/")
    assert state(sim_bin, pack, "p type:heart_att results p p b").startswith("search q='heart att'")
    # Word-start search finds titles by a later word.
    s = state(sim_bin, pack, "p type:infarc results p p")
    assert s.startswith(f"article id={t['Myocardial infarction']}")


def test_search_editing(sim_bin, pack):
    assert state(sim_bin, pack, "p type:abc b") == "search q='ab' wheel=c results=0 wheel_mode=1"
    assert state(sim_bin, pack, "p type:a b b") == "home sel=Search"  # empty query: back goes home
    # The delete mark (index 37) removes a letter.
    assert state(sim_bin, pack, "p type:ab r+36 p").startswith("search q='a' wheel=")


def test_links_and_back(sim_bin, pack):
    t = ids(pack)
    mi = t["Myocardial infarction"]
    base = "p type:myocardial results p p"
    assert state(sim_bin, pack, base + " p") == f"article id={mi} page=1/1 link=0"
    assert state(sim_bin, pack, base + " p r+1") == f"article id={mi} page=1/1 link=1"
    assert state(sim_bin, pack, base + " p r+1 b") == f"article id={mi} page=1/1 link=-1"
    s = state(sim_bin, pack, base + " p p")
    assert s.startswith(f"article id={t['Coronary artery']} ")
    assert state(sim_bin, pack, base + " p p b") == f"article id={mi} page=1/1 link=-1"


def test_menu_contents_about(sim_bin, pack):
    base = "p type:myocardial results p p"
    assert state(sim_bin, pack, base + " m") == "menu sel=Contents"
    assert state(sim_bin, pack, base + " m p") == "contents sel=0 n=2"  # title + "Treatment"
    s = state(sim_bin, pack, base + " m p r+1 p")
    assert s.endswith("link=-1") and s.startswith("article")
    assert state(sim_bin, pack, base + " m b").startswith("article")
    assert state(sim_bin, pack, "r+4 p").startswith("article id=-1 ")  # About page
    assert state(sim_bin, pack, "r+4 p b") == "home sel=Search"


def test_random_and_history(sim_bin, pack):
    s = state(sim_bin, pack, "r+1 p")
    assert s.startswith("article id=")
    assert state(sim_bin, pack, "r+1 p m r+3 p").startswith("history sel=0 n=1")


@pytest.mark.parametrize("profile", ["spectra6", "kaleido3", "mono4", "lcd"])
def test_profiles_render(sim_bin, pack, tmp_path, profile):
    lines = run(sim_bin, pack, "shot:home p type:topic shot:search results p p shot:article m shot:menu",
                profile=profile, shots=tmp_path)
    assert len(lines) == 4
    for name in ("home", "search", "article", "menu"):
        data = (tmp_path / f"{name}.png").read_bytes()
        assert data[:8] == b"\x89PNG\r\n\x1a\n" and len(data) > 1000
