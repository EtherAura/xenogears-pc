"""tools/l10n.py: which sources it reads (every directory under port/src one of whose files includes
ui/l10n.h, not the tests' folders) and when `check` fails (a string new in the sources, a stale entry, an
untranslated one), on a synthetic tree; that `update` edits a catalog in place, on synthetic ones and on
copies of this tree's; and that this tree's patterns reach port C (gpu/hires.c)."""
import argparse
import contextlib
import io
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import l10n

FILES = {
    "port/src/ui/l10n.h": "#define N_(s) s\n",
    "port/src/ui/menu.cpp": '#include "l10n.h"\nvoid f() { hint("Shown in the menu"); tr("Hello"); }\n',
    "port/src/ui/helpers.cpp": 'void g() { hint("No include, same folder"); }\n',
    "port/src/ui/test/l10ntest.cpp": '#include "../l10n.h"\nvoid t() { tr("A test\'s own string"); }\n',
    "port/src/gpu/hires.c": '#include "ui/l10n.h"\nconst char* s(void) { return N_("Marked in port C"); }\n',
    "port/src/gpu/table.h": 'static const char* const names[] = {N_("In a header there")};\n',
    # Outside ui/ and extras/ only the marks count: a status() or hint() there is no menu helper.
    "port/src/gpu/notices.c": 'void n(void) { presentNotice(N_("A notice")); status("over desync"); hint("x y"); }\n',
    "port/src/system/other.c": 'const char* o(void) { return N_("No file here includes l10n.h"); }\n',
}
IN_SOURCES = ["Shown in the menu", "Hello", "No include, same folder", "Marked in port C", "In a header there",
              "A notice"]

HEADER = 'msgid ""\nmsgstr ""\n"Language: xx\\n"\n"X-Language-Name: Test\\n"\n'


def catalog(entries: dict[str, str], extra: str = "") -> str:
    out = [HEADER]
    for msgid, msgstr in entries.items():
        out.append(f'msgid "{msgid}"\nmsgstr "{msgstr}"\n')
    return "\n".join(out) + extra


class Tree(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        for rel, text in FILES.items():
            (self.root / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.root / rel).write_text(text, encoding="utf-8")
        self.lang = self.root / "port/src/ui/lang"
        self.lang.mkdir()
        self.saved = l10n.ROOT, l10n.LANG_DIR
        l10n.ROOT, l10n.LANG_DIR = self.root, self.lang

    def tearDown(self):
        l10n.ROOT, l10n.LANG_DIR = self.saved
        self.tmp.cleanup()

    def check(self, text: str) -> tuple[int, str]:
        (self.lang / "xx.po").write_text(text, encoding="utf-8")
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = l10n.cmd_check(argparse.Namespace(po=[], glyphs=False, verbose=True))
        return status, out.getvalue()

    def test_sources(self):
        self.assertEqual(l10n.source_patterns(self.root),
                         ["port/src/gpu/*.c", "port/src/gpu/*.cpp", "port/src/gpu/*.h",
                          "port/src/ui/*.c", "port/src/ui/*.cpp", "port/src/ui/*.h"])
        self.assertEqual(sorted(l10n.extract()), sorted(IN_SOURCES))

    def test_complete(self):
        status, out = self.check(catalog({m: "x " + m for m in IN_SOURCES}))
        self.assertEqual(status, 0, out)
        self.assertIn(f"l10n: 1 catalogs, {len(IN_SOURCES)} strings", out)

    def test_new(self):
        status, out = self.check(catalog({m: "x " + m for m in IN_SOURCES[1:]}))
        self.assertEqual(status, 1, out)
        self.assertIn("1 new in the sources", out)
        self.assertIn("new (not in the catalog): 'Shown in the menu'", out)

    def test_stale(self):
        entries = {m: "x " + m for m in IN_SOURCES}
        entries["Gone from the sources"] = "x"
        status, out = self.check(catalog(entries))
        self.assertEqual(status, 1, out)
        self.assertIn("1 stale", out)

    def test_runtime_entry_is_not_stale(self):
        extra = '\n#. runtime: a C table the extraction cannot see\nmsgid "From a C table"\nmsgstr "x"\n'
        status, out = self.check(catalog({m: "x " + m for m in IN_SOURCES}, extra))
        self.assertEqual(status, 0, out)

    def test_untranslated(self):
        entries = {m: "x " + m for m in IN_SOURCES}
        entries["Hello"] = ""
        status, out = self.check(catalog(entries))
        self.assertEqual(status, 1, out)
        self.assertIn("1 untranslated", out)

    def test_place_words_in_menu(self):
        # A menu string using "above" or "below" about a place fails check even when translated.
        bad = "See the setting below."
        (self.root / "port/src/ui/place.cpp").write_text(f'void p() {{ hint("{bad}"); }}\n', encoding="utf-8")
        entries = {m: "x " + m for m in IN_SOURCES + [bad]}
        status, out = self.check(catalog(entries))
        self.assertEqual(status, 1, out)
        self.assertIn("place word ('above'/'below') in menu text: 'See the setting below.'", out)
        self.assertIn("1 menu strings use 'above' or 'below'", out)

        # Numeric "above <N>x" scales pass without being in PLACE_WORD_ALLOW.
        numeric = "Available above 1x Resolution (and above 2x)."
        (self.root / "port/src/ui/place.cpp").write_text(f'void p() {{ hint("{numeric}"); }}\n', encoding="utf-8")
        entries = {m: "x " + m for m in IN_SOURCES + [numeric]}
        status, out = self.check(catalog(entries))
        self.assertEqual(status, 0, out)

        # Having "above 1x" does not excuse another "above" or "below" in the same string.
        mixed = "Available above 1x; pick it below."
        (self.root / "port/src/ui/place.cpp").write_text(f'void p() {{ hint("{mixed}"); }}\n', encoding="utf-8")
        entries = {m: "x " + m for m in IN_SOURCES + [mixed]}
        status, out = self.check(catalog(entries))
        self.assertEqual(status, 1, out)
        self.assertIn(mixed, out)

        # Fixed-layout extras viewers (port/src/extras/) are outside the settings menu check.
        (self.root / "port/src/ui/place.cpp").unlink()
        (self.root / "port/src/extras").mkdir(parents=True, exist_ok=True)
        (self.root / "port/src/extras/view.cpp").write_text(
            '#include "ui/l10n.h"\nvoid v() { status("Choose one below."); }\n', encoding="utf-8"
        )
        entries = {m: "x " + m for m in IN_SOURCES + ["Choose one below."]}
        status, out = self.check(catalog(entries))
        self.assertEqual(status, 0, out)

    def test_layout_refused_by_check(self):
        # check compares each catalog with its committed copy (stubbed here): a reorder is an error.
        base = catalog({m: "x " + m for m in IN_SOURCES})
        reordered = catalog({m: "x " + m for m in reversed(IN_SOURCES)})
        with mock.patch.object(l10n, "committed", lambda path: base):
            status, out = self.check(reordered)
            self.assertEqual(status, 1, out)
            self.assertIn("xx.po: layout against HEAD: 5 unchanged entries moved and 0 rewrapped", out)
            self.assertIn("1 errors", out)
            status, out = self.check(base)
            self.assertEqual(status, 0, out)
            self.assertNotIn("layout", out)

    def test_layout_without_history(self):
        # The synthetic tree is no git repository (as a tree without history): the layout is not compared.
        with mock.patch.dict(os.environ):
            for name in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"):
                os.environ.pop(name, None)
            os.environ["GIT_CEILING_DIRECTORIES"] = str(self.root.parent)
            status, out = self.check(catalog({m: "x " + m for m in reversed(IN_SOURCES)}))
            self.assertIsNone(l10n.committed(self.lang / "xx.po"))
        self.assertEqual(status, 0, out)
        self.assertIn("xx.po: no committed catalog (no git history, or new in the working tree): "
                      "layout not compared", out)
        self.assertNotIn("layout against HEAD", out)

    def test_update_then_check(self):
        # update with the strings extracted from the tree (a context too): check then finds the layout kept
        # and nothing new.
        (self.root / "port/src/ui/open.cpp").write_text('const char* o = NC_("verb", "Open");\n', encoding="utf-8")
        old = catalog({m: "x " + m for m in reversed(IN_SOURCES) if m != "A notice"})
        po = self.lang / "xx.po"
        po.write_text(old, encoding="utf-8")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(l10n.cmd_update(argparse.Namespace(po=str(po))), 0)
        new = po.read_text(encoding="utf-8")
        want = old
        for after, block in (("Marked in port C", '#: port/src/gpu/notices.c\nmsgid "A notice"\nmsgstr ""\n'),
                             ("Hello", '#: port/src/ui/open.cpp\nmsgctxt "verb"\nmsgid "Open"\nmsgstr ""\n')):
            want = want.replace(f'msgstr "x {after}"\n', f'msgstr "x {after}"\n\n{block}')
        self.assertEqual(new, want)
        with mock.patch.object(l10n, "committed", lambda path: old):
            status, out = self.check(new)
        self.assertEqual(status, 1, out)
        self.assertIn("5 translated, 2 untranslated, 0 new in the sources, 0 stale, 0 errors", out)


# A catalog as blocks (one entry each) to reorder, rewrap, add to and edit: comments, a context, a wrapped
# entry, a fuzzy one and an obsolete one.
LAYOUT = [
    HEADER.rstrip("\n"),
    '#: port/src/ui/a.cpp\nmsgid "One"\nmsgstr "Un"',
    'msgid "Two"\nmsgstr "Deux"',
    'msgctxt "verb"\nmsgid "Three"\nmsgstr "Trois"',
    'msgid ""\n"A long string that the catalog wraps over two lines, "\n"as msgcat does"\n'
    'msgstr ""\n"Une longue chaîne que le catalogue coupe sur deux lignes, "\n"comme le fait msgcat"',
    '#, fuzzy\nmsgid "Five"\nmsgstr "Cinq"',
    '#~ msgid "Gone"\n#~ msgstr "Parti"',
]
LONG = 4  # the wrapped entry's block


def layout(blocks: list[str]) -> str:
    return "\n\n".join(blocks) + "\n"


class Layout(unittest.TestCase):
    """layout_problem: an unchanged entry moved or rewrapped is refused; a catalog that only adds, edits
    or removes entries passes."""

    def assert_refused(self, blocks: list[str], *words: str) -> str:
        problem = l10n.layout_problem(layout(LAYOUT), layout(blocks))
        self.assertIsNotNone(problem)
        for word in words:
            self.assertIn(word, problem)
        return problem

    def assert_passes(self, blocks: list[str]) -> None:
        self.assertIsNone(l10n.layout_problem(layout(LAYOUT), layout(blocks)))

    def test_identical(self):
        self.assert_passes(LAYOUT)

    def test_reordered(self):
        blocks = list(LAYOUT)
        blocks[1], blocks[2] = blocks[2], blocks[1]
        self.assert_refused(blocks, "1 unchanged entries moved and 0 rewrapped", "moved")
        self.assert_refused(LAYOUT[:1] + LAYOUT[:0:-1], "5 unchanged entries moved")

    def test_one_moved(self):
        blocks = [LAYOUT[0], LAYOUT[5]] + LAYOUT[1:5] + LAYOUT[6:]
        problem = self.assert_refused(blocks, "1 unchanged entries moved and 0 rewrapped")
        self.assertIn("line 7, moved: 'Five'", problem)

    def test_rewrapped(self):
        blocks = list(LAYOUT)
        blocks[LONG] = ('msgid ""\n"A long string that the catalog wraps over two lines, "\n"as msgcat does"\n'
                        'msgstr "Une longue chaîne que le catalogue coupe sur deux lignes, comme le fait msgcat"')
        self.assert_refused(blocks, "0 unchanged entries moved and 1 rewrapped", "rewrapped: 'A long string")

    def test_rewrapped_msgid(self):
        blocks = list(LAYOUT)
        blocks[LONG] = blocks[LONG].replace('lines, "\n"as', 'lines, as', 1)
        self.assert_refused(blocks, "1 rewrapped")
        blocks = list(LAYOUT)
        blocks[2] = 'msgid ""\n"Two"\nmsgstr "Deux"'
        self.assert_refused(blocks, "1 rewrapped", "'Two'")

    def test_added(self):
        new = 'msgid "New"\nmsgstr "Nouveau"'
        for at in range(1, len(LAYOUT) + 1):
            with self.subTest(at=at):
                self.assert_passes(LAYOUT[:at] + [new] + LAYOUT[at:])

    def test_edited(self):
        # one msgstr changed, and wrapped as po_quote wraps it: passes
        blocks = list(LAYOUT)
        text = "Deux, et une traduction assez longue pour que po_quote la coupe sur plusieurs lignes"
        blocks[2] = 'msgid "Two"\nmsgstr ' + l10n.po_quote(text)
        self.assertIn("\n", blocks[2].split("msgstr ", 1)[1])
        self.assert_passes(blocks)
        # the wrapped entry edited onto one line, and an edited entry moved: still passes
        edited = ('msgid ""\n"A long string that the catalog wraps over two lines, "\n"as msgcat does"\n'
                  'msgstr "Une chaîne modifiée"')
        self.assert_passes([LAYOUT[0], edited] + LAYOUT[1:LONG] + LAYOUT[LONG + 1:])
        # a fuzzy mark dropped is an edit too
        blocks = list(LAYOUT)
        blocks[5] = 'msgid ""\n"Five"\nmsgstr "Cinq"'
        self.assert_passes(blocks)

    def test_removed(self):
        self.assert_passes(LAYOUT[:3] + LAYOUT[4:])

    def test_comments_not_compared(self):
        blocks = list(LAYOUT)
        blocks[1] = '#: port/src/ui/b.cpp\n#. a note\nmsgid "One"\nmsgstr "Un"'
        self.assert_passes(blocks)

    def test_added_and_edited_with_a_move(self):
        blocks = list(LAYOUT)
        blocks[2] = 'msgid "Two"\nmsgstr "Deux (modifié)"'
        blocks.insert(3, 'msgid "New"\nmsgstr "Nouveau"')
        blocks = blocks[:1] + blocks[2:6] + blocks[1:2] + blocks[6:]
        self.assert_refused(blocks, "1 unchanged entries moved and 0 rewrapped", "moved: 'One'")

    def test_outside_the_repository(self):
        self.assertIsNone(l10n.committed(l10n.ROOT.parent / "outside.po"))

    def test_this_tree_against_itself(self):
        for path in sorted(l10n.LANG_DIR.glob("*.po")):
            with self.subTest(catalog=path.name):
                text = path.read_text(encoding="utf-8")
                self.assertIsNone(l10n.layout_problem(text, text))


# A catalog for update, as blocks: not in the sources' order (SOURCES), wrapped as write_po would not wrap
# it, with references that are out of date or missing, a comment of no entry and two blank lines in a row.
SOURCES = {
    "Alpha": ["port/src/ui/a.cpp"],
    "Bravo %d": ["port/src/ui/a.cpp"],
    "verb\x04Open": ["port/src/ui/a.cpp"],
    "Delta": ["port/src/ui/b.cpp"],
}
HEAD, DELTA, ALPHA, SECTION, OPEN, GONE, BRAVO = CATALOG = [
    "# A note above the header.\n" + HEADER.rstrip("\n"),
    '#: port/src/ui/old_name.cpp\nmsgid "Delta"\nmsgstr "Del"\n"ta (xx)"',
    '# a note\nmsgid ""\n"Al"\n"pha"\nmsgstr "Alpha (xx)"',
    "\n# The title of a section, no entry's comment.",
    'msgctxt "verb"\nmsgid "Open"\nmsgstr ""\n"Ouvrir"',
    '#~ msgid "Gone long ago"\n#~ msgstr ""\n#~ "Parti "\n#~ "depuis longtemps"',
    '#: port/src/ui/a.cpp\n#, c-format\nmsgid "Bravo %d"\nmsgstr "Bravo (xx) %d"',
]


def sources(*new: tuple[str, str], gone: tuple[str, ...] = ()) -> dict[str, list[str]]:
    """SOURCES without `gone`, and with each (msgid, the msgid it comes after or "") of `new`."""
    keys = [k for k in SOURCES if k not in gone]
    for key, after in new:
        keys.insert(keys.index(after) + 1 if after else 0, key)
    return {k: SOURCES.get(k, ["port/src/ui/n.cpp"]) for k in keys}


def added(msgid: str) -> str:
    return f'#: port/src/ui/n.cpp\nmsgid "{msgid}"\nmsgstr ""'


class Update(unittest.TestCase):
    """cmd_update edits the catalog's text in place: only the entries that have to change differ."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.po = Path(self.tmp.name) / "xx.po"

    def tearDown(self):
        self.tmp.cleanup()

    def run_update(self, found: dict[str, list[str]]) -> str:
        """The catalog's text after update, the sources' strings being `found`."""
        out = io.StringIO()
        with mock.patch.object(l10n, "extract", lambda: found), contextlib.redirect_stdout(out):
            self.assertEqual(l10n.cmd_update(argparse.Namespace(po=str(self.po))), 0)
        text = self.po.read_bytes().decode("utf-8")
        obsolete = len(re.findall("^#~ msgid ", text, re.M))
        self.assertEqual(out.getvalue().splitlines()[-1],
                         f"l10n: {self.po}: {len(found)} msgids, {obsolete} obsolete")
        return text

    def assert_untouched(self, text: str, found: dict[str, list[str]]) -> None:
        """update leaves the file with this text alone: not even written again."""
        self.po.write_bytes(text.encode("utf-8"))
        old_mtime_ns = 1_000_000_000_000_000_000
        os.utime(self.po, ns=(old_mtime_ns, old_mtime_ns))
        self.assertEqual(self.run_update(found), text)
        self.assertEqual(self.po.stat().st_mtime_ns, old_mtime_ns)

    def assert_updates(self, old: list[str], found: dict[str, list[str]], new: list[str]) -> None:
        """update makes the blocks `old` the blocks `new`, moves and rewraps nothing, and is then done."""
        self.po.write_bytes(layout(old).encode("utf-8"))
        text = self.run_update(found)
        self.assertEqual(text, layout(new))
        self.assertIsNone(l10n.layout_problem(layout(old), text))
        self.assert_untouched(text, found)

    def test_nothing_to_change(self):
        self.assert_untouched(layout(CATALOG), SOURCES)

    def test_added(self):
        # after Alpha, the string before it in the sources, wherever Alpha is in the catalog
        self.assert_updates(CATALOG, sources(("New", "Alpha")),
                            [HEAD, DELTA, ALPHA, added("New"), SECTION, OPEN, GONE, BRAVO])

    def test_added_references_and_format(self):
        found = {**SOURCES, "%s of %d": ["port/src/ui/z.cpp", "port/src/ui/a.cpp", "port/src/ui/z.cpp"]}
        block = '#: port/src/ui/a.cpp port/src/ui/z.cpp\n#, c-format\nmsgid "%s of %d"\nmsgstr ""'
        self.assert_updates(CATALOG, found, [HEAD, DELTA, block, ALPHA, SECTION, OPEN, GONE, BRAVO])

    def test_added_with_context(self):
        # "Open" with another context is another string
        block = '#: port/src/ui/n.cpp\nmsgctxt "state"\nmsgid "Open"\nmsgstr ""'
        self.assert_updates(CATALOG, sources(("state\x04Open", "verb\x04Open")),
                            [HEAD, DELTA, ALPHA, SECTION, OPEN, block, GONE, BRAVO])

    def test_added_neighbours(self):
        # several after one string, one after the catalog's last entry, two before every known string
        found = sources(("New 1", "Alpha"), ("New 2", "New 1"), ("New 3", "New 2"), ("Last", "Bravo %d"),
                        ("First", ""), ("Second", "First"))
        self.assert_updates(CATALOG, found,
                            [HEAD, added("First"), added("Second"), DELTA, ALPHA, added("New 1"), added("New 2"),
                             added("New 3"), SECTION, OPEN, GONE, BRAVO, added("Last")])

    def test_gone_is_obsoleted_in_place(self):
        # the lines get the prefix as they are wrapped; the references go, other comments stay
        self.assert_updates(CATALOG, sources(gone=("Delta", "Alpha", "Bravo %d")),
                            [HEAD, '#~ msgid "Delta"\n#~ msgstr "Del"\n#~ "ta (xx)"',
                             '# a note\n#~ msgid ""\n#~ "Al"\n#~ "pha"\n#~ msgstr "Alpha (xx)"', SECTION, OPEN, GONE,
                             '#, c-format\n#~ msgid "Bravo %d"\n#~ msgstr "Bravo (xx) %d"'])

    def test_gone_and_untranslated_is_removed(self):
        empty = '#: port/src/ui/a.cpp\nmsgid "Empty"\nmsgstr ""'
        other = 'msgctxt "verb"\nmsgid "Empty"\nmsgstr ""'
        self.assert_updates([HEAD, empty, DELTA, ALPHA, SECTION, OPEN, other, GONE, BRAVO], SOURCES, CATALOG)
        self.assert_updates(CATALOG + [empty, other], SOURCES, CATALOG)
        # beside a new string
        self.assert_updates(CATALOG + [empty], sources(("New", "Bravo %d")), CATALOG + [added("New")])

    def test_runtime_entry_is_left_alone(self):
        for msgstr in ("x", ""):
            with self.subTest(msgstr=msgstr):
                block = f'#. runtime: a C table\n#: port/src/ui/t.c\nmsgid "From a C table"\nmsgstr "{msgstr}"'
                self.assert_untouched(layout(CATALOG[:3] + [block] + CATALOG[3:]), SOURCES)

    def test_obsolete_is_revived_in_place(self):
        old = '# a note\n#~ msgctxt "noun"\n#~ msgid "Back %s"\n#~ msgstr ""\n#~ "Re"\n#~ "tour %s"'
        new = ('#: port/src/ui/n.cpp\n# a note\n#, c-format\nmsgctxt "noun"\nmsgid "Back %s"\nmsgstr ""\n"Re"\n'
               '"tour %s"')
        # a new string after it in the sources goes after it in the catalog
        self.assert_updates([HEAD, DELTA, old, ALPHA, SECTION, OPEN, GONE, BRAVO],
                            sources(("noun\x04Back %s", "Alpha"), ("New", "noun\x04Back %s")),
                            [HEAD, DELTA, new, added("New"), ALPHA, SECTION, OPEN, GONE, BRAVO])

    def test_obsoleted_and_revived(self):
        # gone and back: the entry's lines as they were
        self.po.write_bytes(layout(CATALOG).encode("utf-8"))
        self.assertNotEqual(self.run_update(sources(gone=("Bravo %d",))), layout(CATALOG))
        self.assertEqual(self.run_update(SOURCES), layout(CATALOG))

    def test_live_and_obsolete(self):
        obsolete = '#~ msgid "Alpha"\n#~ msgstr "Another alpha"'
        self.assert_untouched(layout([HEAD, obsolete] + CATALOG[1:]), SOURCES)
        self.assert_untouched(layout(CATALOG + [obsolete]), SOURCES)

    def test_one_of_two_obsolete_is_revived(self):
        first, last = ('#~ msgid "Back"\n#~ msgstr "Un"', '#~ msgid "Back"\n#~ msgstr "Deux"')
        self.assert_updates(CATALOG + [first, last], sources(("Back", "Alpha")),
                            CATALOG + [first, '#: port/src/ui/n.cpp\nmsgid "Back"\nmsgstr "Deux"'])

    def test_all_at_once(self):
        empty = 'msgid "Empty"\nmsgstr ""'
        self.assert_updates([HEAD, empty, DELTA, ALPHA, SECTION, OPEN, GONE, BRAVO, empty.replace("Empty", "Void")],
                            sources(("Gone long ago", "Alpha"), ("New", "Bravo %d"), ("First", ""), gone=("Delta",)),
                            [HEAD, added("First"), '#~ msgid "Delta"\n#~ msgstr "Del"\n#~ "ta (xx)"', ALPHA, SECTION,
                             OPEN, '#: port/src/ui/n.cpp\nmsgid "Gone long ago"\nmsgstr ""\n"Parti "\n'
                             '"depuis longtemps"', BRAVO, added("New")])

    def test_entries_without_a_blank_line(self):
        tight = HEADER + 'msgid "Alpha"\nmsgstr "A"\nmsgid "Empty"\nmsgstr ""\n\nmsgid "Delta"\nmsgstr "D"\n'
        self.po.write_bytes(tight.encode("utf-8"))
        found = {"Alpha": ["port/src/ui/a.cpp"], "Delta": ["port/src/ui/b.cpp"]}
        text = self.run_update(found)
        self.assertEqual(text, HEADER + 'msgid "Alpha"\nmsgstr "A"\n\nmsgid "Delta"\nmsgstr "D"\n')
        text = self.run_update({"First": ["port/src/ui/n.cpp"], **found})
        self.assertEqual(text, HEADER + "\n" + added("First") + '\n\nmsgid "Alpha"\nmsgstr "A"\n\n'
                                                                'msgid "Delta"\nmsgstr "D"\n')

    def test_line_ends(self):
        # a file with CR LF keeps it, and one without an end to its last line gets one before a new entry
        text = layout(CATALOG).replace("\n", "\r\n")
        self.assert_untouched(text, SOURCES)
        self.po.write_bytes(text.encode("utf-8"))
        self.assertEqual(self.run_update(sources(("Last", "Bravo %d"))),
                         layout(CATALOG + [added("Last")]).replace("\n", "\r\n"))
        text = layout(CATALOG).rstrip("\n")
        self.assert_untouched(text, SOURCES)
        self.assertEqual(self.run_update(sources(("Last", "Bravo %d"))), layout(CATALOG + [added("Last")]))

    def test_this_trees_catalogs(self):
        # Copies of them, against this tree's sources (read once). They may lack strings or have stale ones.
        found = l10n.extract()
        keys = list(found)
        middle = len(keys) // 2
        probe = "A string that no catalog has"
        self.assertNotIn(probe, found)
        with_probe = {k: found.get(k, ["port/src/ui/n.cpp"]) for k in keys[:middle] + [probe] + keys[middle:]}

        def known(text: str) -> dict[str, list[str]]:
            return {e.key: e.comments + e.fields for e in l10n.parse_po(text) if not e.obsolete and e.key in found}

        for path in sorted(l10n.LANG_DIR.glob("*.po")):
            with self.subTest(catalog=path.name):
                shutil.copyfile(path, self.po)
                original = self.po.read_bytes().decode("utf-8")
                updated = self.run_update(found)
                self.assertIsNone(l10n.layout_problem(original, updated))
                before, after = known(original), known(updated)
                self.assertEqual([k for k in before if after.get(k) != before[k]], [])
                self.assertEqual([k for k in found if k not in after], [])
                # A second run with one more string puts its block in and changes nothing else, whatever the
                # catalog lacked before.
                text = l10n.update_text(updated, with_probe)
                self.assertEqual(text.count("\n" + added(probe) + "\n"), 1)
                self.assertTrue(text.replace("\n" + added(probe) + "\n", "", 1) == updated)


class Embed(unittest.TestCase):
    def test_preserves_unchanged_header_and_rewrites_stale_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            po = Path(tmp) / "catalog.po"
            out = Path(tmp) / "a" / "b" / "catalogs.h"
            args = argparse.Namespace(po=[po], out=out)
            po.write_text(catalog({"Hello": "Bonjour"}), encoding="utf-8")

            self.assertEqual(l10n.cmd_embed(args), 0)
            self.assertTrue(out.is_file())
            self.assertIn(b'"Bonjour"', out.read_bytes())

            old_mtime_ns = 1_000_000_000_000_000_000
            os.utime(out, ns=(old_mtime_ns, old_mtime_ns))
            original = out.read_bytes()
            self.assertEqual(l10n.cmd_embed(args), 0)
            self.assertEqual(out.read_bytes(), original)
            self.assertEqual(out.stat().st_mtime_ns, old_mtime_ns)

            po.write_text(catalog({"Hello": "Salut"}), encoding="utf-8")
            self.assertEqual(l10n.cmd_embed(args), 0)
            rewritten = out.read_bytes()
            self.assertIn(b'"Salut"', rewritten)
            self.assertNotIn(b'"Bonjour"', rewritten)
            self.assertNotEqual(rewritten, original)

    def test_po_escapes_and_filtering(self):
        fixture = HEADER + r'''
msgctxt "dialog"
msgid ""
"Open "
"the file"
" now"
msgstr ""
"Déjà? "
"\"file\"\\folder"
"\nDone"

#, fuzzy
msgid "Fuzzy source"
msgstr "Fuzzy translation"

#~ msgid "Obsolete source"
#~ msgstr "Obsolete translation"

msgid "Untranslated source"
msgstr ""

msgid "Count: %d"
msgstr "Total: %s"

msgid "Button label"
msgstr "Translated button##hidden"
'''
        with tempfile.TemporaryDirectory() as tmp:
            po = Path(tmp) / "catalog.po"
            out = Path(tmp) / "catalogs.h"
            po.write_text(fixture, encoding="utf-8")
            self.assertEqual(l10n.cmd_embed(argparse.Namespace(po=[po], out=out)), 0)
            generated = out.read_text(encoding="utf-8")

        self.assertIn(
            'static const L10nPair l10n_xx[] = {\n'
            r'    {"dialog\004Open the file now",' '\n'
            r'     "D\303\251j\303\240\077 \"file\"\\folder\nDone"},' '\n'
            '};\n',
            generated,
        )
        self.assertIn('    {"xx", "Test", l10n_xx, 1},\n', generated)
        for excluded in (
            "Fuzzy source", "Fuzzy translation",
            "Obsolete source", "Obsolete translation",
            "Untranslated source",
            "Count: %d", "Total: %s",
            "Button label", "Translated button##hidden",
        ):
            with self.subTest(excluded=excluded):
                self.assertNotIn(excluded, generated)

    def assert_compiles(self, generated):
        prelude = (l10n.ROOT / "port/src/ui/l10n_builtin.h").read_text(encoding="utf-8")
        prelude = prelude.replace("#pragma once\n", "")
        compiler = shutil.which("c++")
        if compiler is None:
            self.skipTest("c++ compiler unavailable for strict C++17 syntax check")
        result = subprocess.run(
            [compiler, "-std=c++17", "-pedantic-errors", "-fsyntax-only", "-x", "c++", "-"],
            input=prelude + "\n" + generated, text=True, capture_output=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_catalog_definitions(self):
        cases = (
            ("header only", {}, 0),
            ("untranslated", {"Hello": ""}, 0),
            ("translated", {"Hello": "Bonjour"}, 1),
        )
        with tempfile.TemporaryDirectory() as tmp:
            po = Path(tmp) / "catalog.po"
            out = Path(tmp) / "catalogs.h"
            for label, entries, count in cases:
                with self.subTest(catalog=label):
                    po.write_text(catalog(entries), encoding="utf-8")
                    self.assertEqual(l10n.cmd_embed(argparse.Namespace(po=[po], out=out)), 0)
                    generated = out.read_text(encoding="utf-8")
                    self.assertRegex(generated, rf'\{{"xx", "Test", \w+, {count}\}},')
                    with self.subTest(check="strict C++17"):
                        self.assert_compiles(generated)

    def test_distinct_catalog_codes(self):
        cases = (
            ("xx-YY", "Hello", "Bonjour"),
            ("xx_YY", "Goodbye", "Au revoir"),
        )
        with tempfile.TemporaryDirectory() as tmp:
            paths = []
            for code, english, translation in cases:
                path = Path(tmp) / f"{code}.po"
                path.write_text(catalog({english: translation}).replace("Language: xx", f"Language: {code}"),
                                encoding="utf-8")
                paths.append(path)
            out = Path(tmp) / "catalogs.h"
            self.assertEqual(l10n.cmd_embed(argparse.Namespace(po=paths, out=out)), 0)
            generated = out.read_text(encoding="utf-8")

        with self.subTest(check="strict C++17"):
            self.assert_compiles(generated)

        identifiers = set()
        for code, english, translation in cases:
            row = re.search(rf'\{{"{re.escape(code)}", "Test", (\w+), 1\}},', generated)
            self.assertIsNotNone(row, generated)
            ident = row.group(1)
            self.assertNotIn(ident, identifiers)
            identifiers.add(ident)
            self.assertIn(f'static const L10nPair {ident}[] = {{\n'
                          f'    {{"{english}",\n     "{translation}"}},\n}};', generated)


class ThisTree(unittest.TestCase):
    def test_patterns(self):
        patterns = l10n.source_patterns()
        for want in ("port/src/ui/*.cpp", "port/src/extras/*.cpp", "port/src/extras/*.h", "port/src/gpu/*.c"):
            self.assertIn(want, patterns)
        self.assertFalse([p for p in patterns if "/test/" in p or p.startswith("port/src/test/")])

    def test_no_place_words_in_menu(self):
        found = l10n.extract()
        self.assertEqual(l10n.place_word_problems(found), [])
        texts = {k.split(l10n.CONTEXT_END, 1)[-1] for k in found}
        self.assertEqual(sorted(l10n.PLACE_WORD_ALLOW - texts), [])


if __name__ == "__main__":
    unittest.main()
