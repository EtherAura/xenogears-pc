#!/usr/bin/env python3
"""Check declcheck's exit status and diagnostics without a compiler."""

import contextlib
import io
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

import declcheck


MISMATCH = (
    "src/field/use.c:1:13: warning: type of ‘shared’ does not match original declaration "
    "[-Wlto-type-mismatch]\n"
    "src/field/define.c:1:5: note: ‘shared’ was previously declared here\n"
)


class DeclcheckTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.allow = self.root / "allow.txt"
        self.enterContext(mock.patch.object(declcheck, "ROOT", self.root))

    def add_sources(self):
        field = self.root / "src" / "field"
        field.mkdir(parents=True)
        (field / "use.c").write_text("extern long shared;\n", encoding="utf-8")
        (field / "define.c").write_text("int shared;\n", encoding="utf-8")

    def run_check(self, link_status=0, link_stderr=""):
        def gcc(cmd, *, cwd, capture_output, text):
            self.assertEqual(cwd, self.root)
            if "-c" in cmd:
                return subprocess.CompletedProcess(cmd, 0, "", "")
            self.assertIn("-r", cmd)
            self.assertEqual(len(cmd[cmd.index("-o") + 2:]), 2)
            return subprocess.CompletedProcess(cmd, link_status, "", link_stderr)

        stdout, stderr = io.StringIO(), io.StringIO()
        with mock.patch.object(declcheck.subprocess, "run", side_effect=gcc) as compiler:
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                status = declcheck.main(["--allow", str(self.allow), "--gcc", "gcc"])
        return status, stdout.getvalue(), stderr.getvalue(), compiler.call_count

    def test_empty_tree(self):
        status, stdout, stderr, calls = self.run_check()
        self.assertEqual(status, 2)
        self.assertEqual(calls, 0)
        self.assertEqual(stdout, "")
        self.assertIn("no C files", stderr)
        self.assertIn(str(self.root / "src"), stderr)

    def test_failed_links(self):
        self.add_sources()
        status, stdout, stderr, _ = self.run_check(1, "synthetic linker failure\n")
        self.assertEqual(status, 2)
        self.assertEqual(stdout, "")
        for group in ("main + field", "main + field + field_mecha + video_player + field_debug",
                      "main + field_mecha + field"):
            self.assertIn(f"{group}:\nsynthetic linker failure\n", stderr)

    def test_clean_links(self):
        self.add_sources()
        status, stdout, stderr, calls = self.run_check()
        self.assertEqual(status, 0)
        self.assertEqual(calls, 5)
        self.assertIn("2 files, 0 symbols with mismatched declarations", stdout)
        self.assertEqual(stderr, "")

    def test_unreviewed_mismatch(self):
        self.add_sources()
        status, stdout, stderr, _ = self.run_check(link_stderr=MISMATCH)
        self.assertEqual(status, 1)
        self.assertIn("1 symbols with mismatched declarations", stdout)
        self.assertIn("shared  (type mismatch)", stdout)
        self.assertEqual(stderr, "")

    def test_reviewed_mismatch(self):
        self.add_sources()
        self.allow.write_text("shared | src/field/use.c, src/field/define.c | fixture\n", encoding="utf-8")
        status, stdout, stderr, _ = self.run_check(link_stderr=MISMATCH)
        self.assertEqual(status, 0)
        self.assertIn("0 symbols with mismatched declarations, 1 reviewed", stdout)
        self.assertIn("shared  reviewed: fixture", stdout)
        self.assertEqual(stderr, "")


if __name__ == "__main__":
    unittest.main()
