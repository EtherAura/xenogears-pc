#!/usr/bin/env python3
"""Check hostcheck's handling of input errors and located diagnostics."""

import contextlib
import io
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest import mock

import hostcheck


CLANG = shutil.which("clang")


class HostcheckTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(mock.patch.object(hostcheck, "ROOT", self.root))

    def add_source(self, code):
        path = self.root / "src" / "fixture.c"
        path.parent.mkdir()
        (self.root / "include").mkdir()
        path.write_text(code, encoding="utf-8")

    def run_check(self, *args):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            status = hostcheck.main(list(args))
        return status, stdout.getvalue(), stderr.getvalue()

    def test_empty_tree(self):
        status, stdout, stderr = self.run_check()
        self.assertEqual(status, 2)
        self.assertEqual(stdout, "")
        self.assertIn("no C files", stderr)
        self.assertIn(str(self.root / "src"), stderr)

    def test_missing_explicit_file(self):
        status, stdout, stderr = self.run_check("--files", "src/missing.c")
        self.assertEqual(status, 2)
        self.assertEqual(stdout, "")
        self.assertIn("src/missing.c", stderr)
        self.assertIn("no such file", stderr)

    def test_unlocated_compiler_failure(self):
        self.add_source("int f(void) { return 0; }\n")
        driver_error = "clang: error: no such file or directory\n"
        result = subprocess.CompletedProcess(["clang"], 1, "", driver_error)
        with mock.patch.object(hostcheck.subprocess, "run", return_value=result):
            for args in ((), ("--list",)):
                with self.subTest(args=args):
                    status, stdout, stderr = self.run_check(*args)
                    self.assertEqual(status, 2)
                    self.assertEqual(stdout, "")
                    self.assertIn("src/fixture.c", stderr)
                    self.assertIn(driver_error, stderr)

    @unittest.skipUnless(CLANG, "clang is not on PATH")
    def test_located_pointer_cast(self):
        self.add_source("int f(int *p) { return (int)p; }\n")
        status, stdout, stderr = self.run_check("--clang", CLANG)
        self.assertEqual(status, 1)
        self.assertEqual(stderr, "")
        self.assertIn("1 files, 1 diagnostics", stdout)
        self.assertRegex(stdout, r"(?m)^\s+1\s+pointer-to-int-cast$")

        status, stdout, stderr = self.run_check("--clang", CLANG, "--list")
        self.assertEqual(status, 0)
        self.assertEqual(stderr, "")
        self.assertRegex(stdout, r"^src/fixture\.c:1:\d+: \[pointer-to-int-cast\]")

    @unittest.skipUnless(CLANG, "clang is not on PATH")
    def test_clean_file(self):
        self.add_source("int f(void) { return 0; }\n")
        status, stdout, stderr = self.run_check("--clang", CLANG)
        self.assertEqual(status, 0)
        self.assertEqual(stderr, "")
        self.assertIn("1 files, 0 diagnostics", stdout)


if __name__ == "__main__":
    unittest.main()
