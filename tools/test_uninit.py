"""Regression tests for preprocessing failures in the uninitialized-read gate."""

import importlib.util
import io
import subprocess
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location("uninit", Path(__file__).with_name("uninit.py"))
uninit = importlib.util.module_from_spec(SPEC)
with patch("sys.dont_write_bytecode", True):
    SPEC.loader.exec_module(uninit)

SOURCE = "src/example.c"
DIAGNOSTIC = "fatal error: fixture header missing"


def compiler_result(cmd, **kwargs):
    if "-E" in cmd:
        return subprocess.CompletedProcess(cmd, 1, "", f"preprocessing fixture\n{DIAGNOSTIC}\n")
    return clean_result(cmd, **kwargs)


def clean_result(cmd, **kwargs):
    return subprocess.CompletedProcess(cmd, 0, "", "")


class UninitTests(unittest.TestCase):
    def run_main(self, version, result):
        stdout = io.StringIO()
        with (
            patch.object(uninit.subprocess, "run", side_effect=result),
            patch.object(uninit, "jobs_for", return_value=[(SOURCE, version, "clang", "gcc")]),
            patch.object(uninit, "load_allow", return_value={}),
            patch("sys.argv", ["uninit.py", "--ver", version]),
            redirect_stdout(stdout),
        ):
            status = uninit.main()
        return status, stdout.getvalue()

    def test_run_records_preprocessing_failure(self):
        with patch.object(uninit.subprocess, "run", side_effect=compiler_result):
            unit = uninit.run((SOURCE, "us", "clang", "gcc"))
        self.assertEqual(unit["errors"], [f"clang -E: {DIAGNOSTIC}"])

    def test_main_reports_preprocessing_failure(self):
        for version in ("us", "jp"):
            with self.subTest(version=version):
                status, output = self.run_main(version, compiler_result)
                self.assertEqual(status, 1)
                self.assertIn(f"error: {SOURCE} ({version.upper()}): clang -E: {DIAGNOSTIC}",
                              output.splitlines())

    def test_successful_preprocessing(self):
        with patch.object(uninit.subprocess, "run", side_effect=clean_result):
            unit = uninit.run((SOURCE, "us", "clang", "gcc"))
        self.assertEqual(unit["errors"], [])
        self.assertEqual(
            self.run_main("us", clean_result),
            (0, "uninit US: 1 files, 0 variables (0 by clang and gcc), 0 reviewed, "
                "0 not reviewed, 0 stale list entries\n"),
        )


if __name__ == "__main__":
    unittest.main()
