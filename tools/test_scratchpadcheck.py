"""Regression tests for the scratchpad literal gate."""

import io
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import scratchpadcheck


class ScratchpadCheckTests(unittest.TestCase):
    def setUp(self):
        repo_root = Path(__file__).resolve().parents[1]
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=repo_root)))

    def run_gate(self, *args):
        stdout = io.StringIO()
        stderr = io.StringIO()
        with (
            patch.object(scratchpadcheck, "ROOT", self.root),
            patch("sys.argv", ["scratchpadcheck.py", *args]),
            redirect_stdout(stdout),
            redirect_stderr(stderr),
        ):
            code = scratchpadcheck.main()
        return code, stdout.getvalue(), stderr.getvalue()

    def write_source(self, contents):
        path = self.root / "src" / "example.c"
        path.parent.mkdir()
        path.write_text(contents, encoding="utf-8")
        return path

    def assert_empty_scan(self):
        for args in ((), ("--fix",)):
            with self.subTest(args=args):
                code, stdout, stderr = self.run_gate(*args)
                self.assertEqual(code, 2)
                self.assertEqual(stdout, "")
                self.assertIn("input error: no eligible source files", stderr)
                self.assertIn(str(self.root), stderr)

    def test_empty_tree(self):
        self.assert_empty_scan()

    def test_missing_root(self):
        self.root = self.root / "missing"
        self.assert_empty_scan()

    def test_no_eligible_files(self):
        source = self.root / "src"
        source.mkdir()
        (source / "notes.txt").write_text("0x1F800010\n", encoding="utf-8")
        self.assert_empty_scan()

    def test_clean_scan(self):
        self.write_source(
            "unsigned addr = PSX_SCRATCH(0x1F800000);\n"
            "// 0x1F800010\n"
            'const char *label = "0x1F800020";\n'
        )
        self.assertEqual(self.run_gate(), (0, "scratchpadcheck: 1 files, 0 raw scratchpad literals\n", ""))

    def test_raw_literal_and_fix(self):
        path = self.write_source("\nunsigned addr = 0x1F800010;\n")
        self.assertEqual(
            self.run_gate(),
            (
                1,
                "src/example.c:2: 0x1F800010 not through PSX_SCRATCH: unsigned addr = 0x1F800010;\n"
                "scratchpadcheck: 1 files, 1 raw scratchpad literals\n",
                "",
            ),
        )
        self.assertEqual(self.run_gate("--fix"), (0, "scratchpadcheck: wrapped 1 literals in 1 files\n", ""))
        self.assertEqual(path.read_text(encoding="utf-8"), "\nunsigned addr = PSX_SCRATCH(0x1F800010);\n")
        self.assertEqual(self.run_gate(), (0, "scratchpadcheck: 1 files, 0 raw scratchpad literals\n", ""))


if __name__ == "__main__":
    unittest.main()
