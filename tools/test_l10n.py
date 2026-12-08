"""tools/l10n.py: which sources it reads (every directory under port/src one of whose files includes
ui/l10n.h, not the tests' folders) and when `check` fails (a string new in the sources, a stale entry, an
untranslated one), on a synthetic tree; and that this tree's patterns reach port C (gpu/hires.c)."""
import argparse
import contextlib
import io
import tempfile
import unittest
from pathlib import Path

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


class ThisTree(unittest.TestCase):
    def test_patterns(self):
        patterns = l10n.source_patterns()
        for want in ("port/src/ui/*.cpp", "port/src/extras/*.cpp", "port/src/extras/*.h", "port/src/gpu/*.c"):
            self.assertIn(want, patterns)
        self.assertFalse([p for p in patterns if "/test/" in p or p.startswith("port/src/test/")])


if __name__ == "__main__":
    unittest.main()
