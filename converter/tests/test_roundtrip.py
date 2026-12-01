"""End to end: synthetic ZIM -> converter -> pack, read back by the Python
reference reader and the C core (`alx`), which must agree byte for byte."""

import subprocess

import pytest

from alexandria_convert import tokens as T
from alexandria_convert.cli import main as convert_main
from alexandria_convert.packreader import PackReader

from conftest import make_zim

WORDS = ("cardiac muscle ischemia artery pain treatment aspirin oxygen dose patient "
         "symptom diagnosis infection fever wound bandage pressure").split()


def corpus(n):
    arts = [
        ("Myocardial_infarction", "Myocardial infarction",
         '<p>A <b>heart attack</b> occurs when <a href="Coronary_artery">blood flow</a> stops.'
         '<sup class="reference">[1]</sup></p>'
         '<section><div class="mw-heading mw-heading2"><h2>Treatment</h2></div>'
         '<ul><li>Give <a href="./Aspirin">aspirin</a></li><li>Oxygen</li></ul></section>'),
        ("Aspirin", "Aspirin", "<p>Aspirin is a medication. See <a href='Heart_attack'>MI</a>.</p>"),
        ("Coronary_artery", "Coronary artery", "<p>Supplies the heart.</p>"),
        ("Ménière's_disease", "Ménière's disease", "<p>Inner ear disorder.</p>"),
        ("Main", "Main page", "<p>Welcome. <a href='Aspirin'>Aspirin</a></p>"),
        ("Empty", "Empty", ""),
    ]
    for i in range(n):
        words = " ".join(WORDS[(i * 7 + j) % len(WORDS)] for j in range(40 + i % 50))
        arts.append((f"Topic_{i:03d}", f"Topic {i:03d}",
                     f"<p>{words}. Related: <a href='Topic_{(i + 1) % n:03d}'>next</a>.</p>"
                     f"<table><tr><th>Key</th><th>Value</th></tr><tr><td>n</td><td>{i}</td></tr></table>"))
    redirects = [
        ("Heart_attack", "Heart attack", "Myocardial_infarction"),
        ("MI", "MI", "Myocardial_infarction"),
        ("Acetylsalicylic_acid", "Acetylsalicylic acid", "Aspirin"),
        ("Double_redirect", "Double redirect", "Heart_attack"),
        ("Heart-attack", "Heart-attack", "Myocardial_infarction"),
        ("HEART_ATTACK", "HEART ATTACK", "Myocardial_infarction"),
    ]
    return arts, redirects


def build(tmp_path, n=120, extra_args=()):
    arts, reds = corpus(n)
    zim = make_zim(tmp_path / "t.zim", arts, reds, main="Main",
                   extra_items=[("style.css", "", "text/css", "body{}")])
    pack = tmp_path / "t.alx"
    convert_main(["convert", str(zim), str(pack), "--jobs", "2", "--level", "3", *extra_args])
    return pack


@pytest.fixture(scope="module")
def pack(tmp_path_factory):
    return build(tmp_path_factory.mktemp("rt"))


def test_python_reader(pack):
    r = PackReader(str(pack))
    assert r.article_count == 126  # 6 named + 120 topics; CSS excluded
    assert r.meta["title"] == "Test Encyclopedia"
    assert r.meta["license"] == "CC BY-SA 4.0"
    assert r.dict is not None  # enough articles to train a dictionary
    assert r.article(r.main_id).title == "Main page"
    assert r.verify() == []

    hits = r.search("heart att")
    assert [(h[1], h[3]) for h in hits] == [("Heart attack", True)]
    assert r.article(hits[0][2]).title == "Myocardial infarction"
    assert r.search("double")[0][2] == hits[0][2]  # redirect chain resolved
    assert r.search("Meniere")[0][1] == "Ménière's disease"
    assert r.search("ACETYL")[0][1] == "Acetylsalicylic acid"
    assert r.search("zzz") == []

    mi = r.search("myocardial infarction")[0][2]
    text = T.to_text(r.body(mi))
    assert text == ("A heart attack occurs when [blood flow] stops.\n## Treatment\n"
                    "- Give [aspirin]\n- Oxygen")
    links = [t[1] for t in T.decode(r.body(mi)) if t[0] == "LINK_START"]
    assert [r.article(a).title for a in links] == ["Coronary artery", "Aspirin"]
    asp = r.search("aspirin")[0][2]
    assert [t[1] for t in T.decode(r.body(asp)) if t[0] == "LINK_START"] == [mi]

    empty = r.search("empty")[0][2]
    assert r.body(empty) == b""


def _alx(alx_bin, *args):
    return subprocess.run([alx_bin, *args], capture_output=True, text=True, check=True).stdout


def test_c_reader_matches_python(pack, alx_bin):
    r = PackReader(str(pack))
    assert "OK" in _alx(alx_bin, "verify", str(pack))
    for aid in range(r.article_count):
        c_out = _alx(alx_bin, "show", str(pack), f"#{aid}")
        header, _, body = c_out.partition("\n")
        assert header.startswith(f"# {r.article(aid).title}  (#{aid},")
        expected = T.to_text(r.body(aid))
        assert body == (expected + "\n" if expected or r.body(aid) else "\n"), aid


@pytest.mark.parametrize("query", ["", "a", "heart", "Heart Attack", "menie", "topic 01", "zz", "acetyl"])
def test_c_search_matches_python(pack, alx_bin, query):
    r = PackReader(str(pack))
    py = []
    for key, display, aid, alias in r.search(query, 25):
        target = r.article(aid).title
        py.append(f"{aid:>7}  {display} → {target}" if alias and display != target else f"{aid:>7}  {display}")
    c = _alx(alx_bin, "search", str(pack), query, "25").splitlines()
    assert c == py


def test_multi_volume_and_no_dict(tmp_path, alx_bin):
    pack = build(tmp_path, n=60, extra_args=("--max-volume-size", "6000", "--no-dict"))
    r = PackReader(str(pack))
    assert r.volume_count > 1
    assert r.dict is None
    assert r.verify() == []
    assert "OK" in _alx(alx_bin, "verify", str(pack))
    for aid in range(r.article_count):
        assert _alx(alx_bin, "show", str(pack), f"#{aid}").partition("\n")[2] in (
            T.to_text(r.body(aid)) + "\n", "\n")


def test_corruption_is_detected(pack, tmp_path, alx_bin):
    data = bytearray(pack.read_bytes())
    bad = tmp_path / "bad.alx"
    # Flip a byte in the middle of the blob area: CRC check must fail.
    data[len(data) // 2] ^= 0xFF
    bad.write_bytes(data)
    res = subprocess.run([alx_bin, "verify", str(bad)], capture_output=True, text=True)
    assert res.returncode != 0
    # Damage the magic: open must fail cleanly.
    data2 = bytearray(pack.read_bytes())
    data2[0] = ord("X")
    bad.write_bytes(data2)
    res = subprocess.run([alx_bin, "info", str(bad)], capture_output=True, text=True)
    assert res.returncode != 0 and "not a supported pack" in res.stderr


def test_word_index(pack):
    r = PackReader(str(pack))
    assert r.word_count > 0
    hits = r.search_words("infarc")
    assert [(h[1], h[3]) for h in hits] == [("Myocardial infarction", False)]
    assert [h[1] for h in r.search_words("artery")] == ["Coronary artery"]
    assert [h[1] for h in r.search_words("disease")] == ["Ménière's disease"]
    assert r.search_words("myocardial") == []  # first words are in TIDX, not WIDX
    assert r.search_words("of") == []


@pytest.mark.parametrize("query", ["", "inf", "artery", "dis", "0", "zz"])
def test_c_word_search_matches_python(pack, alx_bin, query):
    r = PackReader(str(pack))
    py = [f"{aid:>7}  {display}" for key, display, aid, alias in r.search_words(query, 25)]
    assert _alx(alx_bin, "words", str(pack), query, "25").splitlines() == py


def test_pack_without_word_index(tmp_path, alx_bin):
    pack = build(tmp_path, n=40, extra_args=("--no-word-index",))
    r = PackReader(str(pack))
    assert r.word_count == 0 and r.search_words("infarc") == []
    assert _alx(alx_bin, "words", str(pack), "infarc") == ""
