"""Check capture failure handling without launching the PC port."""

import io
import subprocess
import tempfile
import unittest
from argparse import Namespace
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import widecheck


class WidecheckTest(unittest.TestCase):
    def setUp(self):
        self.out = Path(self.enterContext(tempfile.TemporaryDirectory(dir=widecheck.ROOT)))
        self.args = Namespace(out=str(self.out), bin=str(self.out / "dummy-game"),
                              disc=str(self.out / "dummy.cue"), pad="dummy.pad",
                              quit=1, aspect="16:9", env=[], timeout=1)
        self.capture = self.enterContext(patch("widecheck.subprocess.run"))
        self.compare = self.enterContext(patch("widecheck.compare", return_value=3))
        self.output = io.StringIO()
        self.enterContext(redirect_stdout(self.output))
        self.enterContext(redirect_stderr(self.output))

    def assert_capture_failed(self, name, reason):
        self.assertNotEqual(widecheck.run(self.args), 0)
        self.compare.assert_not_called()
        output = self.output.getvalue()
        self.assertIn(f"{name} capture failed", output)
        self.assertIn(reason, output)
        self.assertIn(str(self.out / f"{name}.log"), output)
        self.assertNotIn("widecheck: pass", output)

    def test_4x3_capture_times_out(self):
        self.capture.return_value = subprocess.CompletedProcess([], 137)
        self.assert_capture_failed("4x3", "exit status 137")
        self.capture.assert_called_once()

    def test_wide_capture_exits_nonzero(self):
        self.capture.side_effect = [
            subprocess.CompletedProcess([], 0),
            subprocess.CompletedProcess([], 126),
        ]
        self.assert_capture_failed("wide", "exit status 126")
        self.assertEqual(self.capture.call_count, 2)

    def test_capture_launch_raises_oserror(self):
        self.capture.side_effect = FileNotFoundError("timeout executable missing")
        self.assert_capture_failed("4x3", "no exit status")
        self.assertIn("timeout executable missing", self.output.getvalue())
        self.capture.assert_called_once()

    def test_successful_captures_return_comparison_result(self):
        self.capture.return_value = subprocess.CompletedProcess([], 0)
        self.assertEqual(widecheck.run(self.args), 3)
        self.assertEqual(self.capture.call_count, 2)
        self.compare.assert_called_once_with(self.out / "4x3", self.out / "wide")


if __name__ == "__main__":
    unittest.main()
