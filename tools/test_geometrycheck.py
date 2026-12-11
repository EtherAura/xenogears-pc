"""Exercise the geometrycheck CPU wrapper with synthetic executables."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
GTE = "gte_precisiontest"
MODEL = "model_geometrytest"
SUCCESS = "geometrycheck: projection, integer registers, packet tags passed"


class GeometrycheckTest(unittest.TestCase):
    def setUp(self):
        scratch = self.enterContext(tempfile.TemporaryDirectory(dir=ROOT))
        self.build = Path(scratch)

    def make_executable(self, target, exit_code=0):
        executable = self.build / target
        executable.write_text(
            f"#!/bin/sh\nprintf '%s\\n' '{target} stdout'\n"
            f"printf '%s\\n' '{target} stderr' >&2\nexit {exit_code}\n",
            encoding="utf-8",
        )
        executable.chmod(0o700)

    def run_geometrycheck(self):
        return subprocess.run(
            [sys.executable, "-B", str(ROOT / "tools/geometrycheck.py"),
             "--cpu-only", "--no-build", "--build", str(self.build)],
            cwd=ROOT,
            env={**os.environ, "TMPDIR": str(self.build)},
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=10,
        )

    def test_both_cpu_targets_pass(self):
        self.make_executable(GTE)
        self.make_executable(MODEL)

        result = self.run_geometrycheck()

        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(
            result.stdout.splitlines(),
            [f"{GTE} stdout", f"{GTE} stderr", f"{MODEL} stdout", f"{MODEL} stderr", SUCCESS],
        )

    def test_child_exit_is_propagated(self):
        for failing_target in (GTE, MODEL):
            with self.subTest(target=failing_target):
                self.make_executable(GTE, exit_code=7 if failing_target == GTE else 0)
                self.make_executable(MODEL, exit_code=7 if failing_target == MODEL else 0)

                result = self.run_geometrycheck()

                self.assertEqual(result.returncode, 7, result.stdout)
                self.assertNotIn(SUCCESS, result.stdout)
                self.assertIn(f"{failing_target} stdout", result.stdout)
                self.assertIn(f"{failing_target} stderr", result.stdout)
                if failing_target == GTE:
                    self.assertNotIn(MODEL, result.stdout)
                else:
                    self.assertIn(f"{GTE} stdout", result.stdout)

    def test_missing_executable_fails(self):
        self.make_executable(GTE)

        result = self.run_geometrycheck()

        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(f"{GTE} stdout", result.stdout)
        self.assertIn(str(self.build / MODEL), result.stdout)
        self.assertNotIn(SUCCESS, result.stdout)


if __name__ == "__main__":
    unittest.main()
