#!/usr/bin/env python3
"""The recommended CRT setups' slang preset files against the table they are made from (tools/shader_presets.py).

The files kept in the repository, read here without the tool's own parser, and the tool on temporary copies: a changed,
a missing or an extra file and a broken table each make it fail, and a broken table writes nothing.
"""

import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import shader_presets

# The names players choose from: a changed one is a preset somebody's setup no longer finds.
NAMES = [
    "crt-geom-sharp.slangp", "crt-geom-standard.slangp", "crt-geom-soft.slangp",
    "crt-easymode-sharp.slangp", "crt-easymode-standard.slangp", "crt-easymode-soft.slangp",
    "crt-hyllian-sharp.slangp", "crt-hyllian-standard.slangp", "crt-hyllian-soft.slangp",
    "crt-lottes-sharp.slangp", "crt-lottes-standard.slangp", "crt-lottes-soft.slangp",
    "crt-royale-sharp.slangp", "crt-royale-standard.slangp", "crt-royale-soft.slangp",
    "crt-guest-advanced-sharp.slangp", "crt-guest-advanced-standard.slangp", "crt-guest-advanced-soft.slangp",
    "crt-consumer-sharp.slangp", "crt-consumer-standard.slangp", "crt-consumer-soft.slangp",
    "crt-guest-advanced-ntsc-sharp.slangp", "crt-guest-advanced-ntsc-standard.slangp",
    "crt-guest-advanced-ntsc-soft.slangp",
    "newpixie-crt-sharp.slangp", "newpixie-crt-standard.slangp", "newpixie-crt-soft.slangp",
]
SOURCE = shader_presets.TABLE.read_text(encoding="utf-8")


def table():
    """{file name: (the preset it is for, [[name, value]])}, from the strings of the table alone: seven to a row, the
    file, the name, what it is, the common parameters and the three variants'."""
    body = SOURCE.split("const RecommendedShader shaders[] = {", 1)[1].split("\n};", 1)[0]
    strings = re.findall(r'"([^"]*)"', re.sub(r'"\s*"', "", body))  # (adjacent strings are one)
    rows = [strings[at:at + 7] for at in range(0, len(strings), 7)]
    return {f"{file[:-len('.slangp')]}-{variant}.slangp":
            (file, [item.split("=") for item in f"{common};{own}".split(";")])
            for file, _, _, common, *variants in rows
            for variant, own in zip(("sharp", "standard", "soft"), variants, strict=True)}


class CommittedFiles(unittest.TestCase):
    def test_check_passes(self):
        done = subprocess.run([sys.executable, shader_presets.__file__, "--check"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_the_27_names(self):
        self.assertEqual(len(NAMES), 27)
        self.assertEqual(sorted(p.name for p in shader_presets.FOLDER.glob("*.slangp")), sorted(NAMES))
        self.assertEqual(sorted(table()), sorted(NAMES))

    def test_each_has_its_reference_and_the_tables_values(self):
        for name, (file, values) in table().items():
            with self.subTest(name):
                lines = (shader_presets.FOLDER / name).read_text(encoding="ascii").splitlines()
                self.assertEqual([line for line in lines if line.startswith("#")], [f'#reference "../crt/{file}"'])
                self.assertEqual([re.fullmatch(r'(\w+) = "([^"]+)"', line).groups() for line in lines[1:]],
                                 [tuple(value) for value in values])

    def test_the_pages_name_every_file(self):
        for page in ("README.md", "README.ja.md"):
            text = (shader_presets.FOLDER / page).read_text(encoding="utf-8")
            self.assertEqual(sorted(re.findall(r"`([\w-]+\.slangp)`", text)), sorted(NAMES), page)


class OnCopies(unittest.TestCase):
    def setUp(self):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.folder = temp / "slang"
        self.source = temp / "shaders.cpp"
        self.source.write_text(SOURCE, encoding="utf-8")
        shutil.copytree(shader_presets.FOLDER, self.folder)

    def contents(self):
        return {p.name: p.read_bytes() for p in self.folder.iterdir()}

    def run_tool(self, *args):
        return subprocess.run([sys.executable, shader_presets.__file__, "--table", str(self.source), "--folder",
                               str(self.folder), *args], capture_output=True, text=True)

    def check_fails(self, message):
        """--check fails with the message, and leaves the folder as it was"""
        before = self.contents()
        done = self.run_tool("--check")
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertRegex(done.stderr, message)
        self.assertEqual(self.contents(), before)

    def test_untouched_copies_pass(self):
        done = self.run_tool("--check")
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_a_changed_value(self):
        path = self.folder / "crt-lottes-sharp.slangp"
        text = path.read_text(encoding="ascii")
        self.assertIn('hardPix = "-6"', text)
        path.write_text(text.replace('hardPix = "-6"', 'hardPix = "-5"'), encoding="ascii")
        self.check_fails(r"crt-lottes-sharp\.slangp: line \d+ is 'hardPix = \"-5\"', the table gives 'hardPix = \"-6\"'")

    def test_a_changed_table(self):
        self.source.write_text(SOURCE.replace("hardScan=-16;", "hardScan=-15;"), encoding="utf-8")
        self.check_fails(r"crt-lottes-sharp\.slangp: line \d+ is 'hardScan = \"-16\"'")

    def test_a_missing_file(self):
        (self.folder / "newpixie-crt-soft.slangp").unlink()
        self.check_fails(r"newpixie-crt-soft\.slangp: missing")

    def test_an_extra_file(self):
        shutil.copy(self.folder / "crt-geom-soft.slangp", self.folder / "crt-geom-softer.slangp")
        self.check_fails(r"crt-geom-softer\.slangp: no look of the table")
        self.assertEqual(self.run_tool().returncode, 1, "written with an extra file left there")

    def test_written_anew(self):
        before = self.contents()
        for name in NAMES:
            (self.folder / name).unlink()
        done = self.run_tool()
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(self.contents(), before)

    def test_broken_tables(self):
        last_row = re.search(r'    \{"newpixie-crt\.slangp".*?\}\},\n', SOURCE, re.S)[0]
        cases = [
            (last_row, "", "8 rows, want 9"),
            (last_row, last_row * 2, "10 rows, want 9"),
            ('"SHARPER=3", "SHARPER=2", ', '"SHARPER=3", ', r"crt-geom\.slangp: 2 variants, want 3"),
            ('"SHARPER=3", "SHARPER=2"', '"SHARPER=3" "SHARPER=2"', r"crt-geom\.slangp: 2 variants, want 3"),
            ("SHARPER=2", "SHARPER=two", r"\(Standard\): 'SHARPER=two' is not name=number"),
            ("SHARPER=2", "SHARPER", r"\(Standard\): 'SHARPER' is not name=number"),
            ("SHARPER=2", "SHARPER=2;", r"\(Standard\): '' is not name=number"),
            ("DOTMASK=0.3", "DOTMASK=0.3;CURVATURE=1", r"crt-geom\.slangp \(Sharp\): CURVATURE given twice"),
            ("SHARPER=1", "SHARPER=1;DOTMASK=1", r"crt-geom\.slangp \(Soft\): DOTMASK given twice"),
            ("SHARPER=1", "SHARPEN=1", r"\(Soft\): not the parameters of the Sharp variant"),
            ('{"crt-geom.slangp", ', "{", "row 1: not {file, name, about, common, {variants}}"),
            ('{"crt-geom.slangp"', '{"../crt-geom.slangp"', "row 1: '../crt-geom.slangp' is not a preset's file name"),
            ('{"crt-easymode.slangp"', '{"crt-geom.slangp"', "row 2: .* is another row's too"),
            ('{"crt-geom.slangp"', "{GEOM_FILE", "GEOM_FILE where a value was expected"),
            ("RecommendedShader shaders[] =", "RecommendedShader looks[] =", "0 tables"),
            ('"Sharp"), NC_("shader variant", "Standard")', '"Standard"), NC_("shader variant", "Sharp")', "variantNames is"),
        ]
        before = self.contents()
        for old, new, message in cases:
            with self.subTest(message=message, new=new[:40]):
                self.assertEqual(SOURCE.count(old), 1, old)
                self.source.write_text(SOURCE.replace(old, new), encoding="utf-8")
                self.check_fails(message)
                for name in NAMES:
                    (self.folder / name).unlink()
                done = self.run_tool()
                self.assertEqual(done.returncode, 1, done.stdout)
                self.assertRegex(done.stderr, message)
                self.assertEqual([p.name for p in self.folder.glob("*.slangp")], [], "files of a broken table")
                for name in NAMES:
                    (self.folder / name).write_bytes(before[name])


if __name__ == "__main__":
    if not unittest.main(exit=False).result.wasSuccessful():
        sys.exit(1)
    print("test_shader_presets: ok")
