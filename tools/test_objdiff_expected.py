#!/usr/bin/env python3
"""Exercise expected-object assembly's fullasm failure boundary on the host."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import objdiff_expected


class ObjdiffExpectedTests(unittest.TestCase):
    def test_fullasm_failure_stops_before_build(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir="."))).resolve()
        out = root / "expected"
        command = [sys.executable, str(root / "tools/fullasm.py"), "us", "synthetic",
                   "--out", str(out / "asm/synthetic")]
        failure = subprocess.CompletedProcess(command, returncode=7)

        def run_fullasm(args, *, check=False, **kwargs):
            self.assertEqual(args, command)
            if check:
                failure.check_returncode()
            return failure

        # If the failure is ignored, construction can finish and main has work to build.
        splat = root / "build/us/splat"
        splat.mkdir(parents=True)
        (splat / "synthetic.paths.yaml").write_text(
            "options:\n  target_path: synthetic.img\n  symbol_addrs_path: []\n",
            encoding="utf-8",
        )
        (root / "synthetic.img").touch()
        (root / "config").mkdir()
        (root / "config/handwritten.yaml").write_text("{}\n", encoding="utf-8")
        objects = {"build/us/src/synthetic/sample.c.o": [(".text", 0, 4)]}

        with (
            mock.patch.object(objdiff_expected, "ROOT", root),
            mock.patch.object(sys, "argv", ["objdiff_expected.py", "us", "synthetic", "--out", str(out)]),
            mock.patch.object(subprocess, "run", side_effect=run_fullasm) as run,
            mock.patch.object(objdiff_expected, "asm_parts", return_value=[]),
            mock.patch.object(objdiff_expected, "Elf", return_value=mock.Mock(symbols=[])),
            mock.patch.object(objdiff_expected, "c_objects", return_value=objects),
            mock.patch.object(objdiff_expected.Module, "build", return_value=None) as build,
        ):
            self.addCleanup(build.assert_not_called)
            with self.assertRaises(subprocess.CalledProcessError) as raised:
                objdiff_expected.main()

        run.assert_called_once()
        self.assertEqual(raised.exception.cmd, command)
        self.assertEqual(raised.exception.returncode, failure.returncode)


if __name__ == "__main__":
    unittest.main()
