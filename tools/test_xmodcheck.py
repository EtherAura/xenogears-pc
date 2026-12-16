#!/usr/bin/env python3
"""Exercise xmodcheck's nm handling with a temporary module tree."""

import io
import subprocess
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import xmodcheck


class NmHandling(unittest.TestCase):
    def setUp(self):
        repo = Path(xmodcheck.__file__).resolve().parent.parent
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=repo)))
        for directory in ("config/us/symbols", "asm/us/main/data", "build/us", "tools"):
            (self.root / directory).mkdir(parents=True)
        self.elf = self.root / "build/us/main.elf"
        self.elf.touch()
        (self.root / "tools/xmodcheck_allow.txt").touch()
        self.enterContext(patch.object(xmodcheck, "ROOT", self.root))
        self.enterContext(patch.object(
            xmodcheck.pc_link, "module_images", return_value={"main": (0x1000, 0x2000)},
        ))
        self.enterContext(patch("sys.argv", ["xmodcheck.py", "--ver", "us"]))

    def run_check(self, **run_mock):
        output = io.StringIO()
        with patch.object(xmodcheck.subprocess, "run", **run_mock) as run, redirect_stdout(output):
            status = xmodcheck.main()
        run.assert_called_once_with([xmodcheck.NM, str(self.elf)], capture_output=True, text=True)
        return status, output.getvalue()

    def assert_nm_error(self, error, **run_mock):
        status, output = self.run_check(**run_mock)
        self.assertNotEqual(status, 0)
        self.assertEqual(len(output.splitlines()), 1)
        self.assertIn("build/us/main.elf", output)
        self.assertIn(error, output)
        self.assertNotIn("cross-module data references", output)

    def test_nm_nonzero_exit(self):
        error = "file format not recognized"
        result = subprocess.CompletedProcess(
            [], 1, "", f"{error}\nCould not read symbol table\n",
        )
        self.assert_nm_error(error, return_value=result)

    def test_nm_launch_failure(self):
        error = "nm executable missing"
        self.assert_nm_error(error, side_effect=FileNotFoundError(error))

    def test_nm_success_without_cross_module_references(self):
        result = subprocess.CompletedProcess([], 0, "00001000 D local_data\n", "")
        status, output = self.run_check(return_value=result)
        self.assertEqual(status, 0)
        self.assertEqual(
            output,
            "xmodcheck us: 0 cross-module data references, 0 named otherwise, "
            "0 allowed, 0 stale allow entries\n",
        )


if __name__ == "__main__":
    unittest.main()
