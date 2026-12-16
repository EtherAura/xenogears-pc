"""tools/l10n.py: which sources it reads (every directory under port/src one of whose files includes
ui/l10n.h, not the tests' folders) and when `check` fails (a string new in the sources, a stale entry, an
untranslated one), on a synthetic tree; and that this tree's patterns reach port C (gpu/hires.c)."""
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


if __name__ == "__main__":
    unittest.main()
