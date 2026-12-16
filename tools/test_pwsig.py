#!/usr/bin/env python3
"""Exercise fingerprint generation with synthetic retail and variant windows."""

import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import pwsig


class PwsigTests(unittest.TestCase):
    row = '    {PWP_SAMPLE, "sample", -1, -1, 0x2, 0x8829E4A5u},'

    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=pwsig.ROOT)))
        config = root / "config" / "us"
        config.mkdir(parents=True)
        (config / "disc.yaml").write_text(
            "files:\n  - {name: sample, vram: 0x1000}\n", encoding="utf-8"
        )
        self.out = root / "pwsig.c"
        self.retail = root / "retail.cue"
        self.variant = root / "variant.cue"
        self.enterContext(mock.patch.object(pwsig, "ROOT", root))
        self.enterContext(mock.patch.object(pwsig, "OUT", self.out))
        self.enterContext(mock.patch.object(
            pwsig, "MARKERS", [("PWP_SAMPLE", "sample", None, 0x1002)]
        ))
        self.enterContext(mock.patch.object(pwsig.vd, "default_retail", return_value=self.retail))
        self.enterContext(mock.patch.object(pwsig.vd, "Image", side_effect=lambda path: path))

    def run_pwsig(self, retail_window, *args):
        modules = {self.retail: b"__" + retail_window, self.variant: b"__variant!"}
        stderr = io.StringIO()
        with (
            mock.patch("sys.argv", ["pwsig.py", *args, str(self.variant)]),
            mock.patch.object(pwsig.vd, "read_module", side_effect=lambda image, entry, disc: modules[image]),
            contextlib.redirect_stdout(io.StringIO()),
            contextlib.redirect_stderr(stderr),
        ):
            result = pwsig.main()
        return result, stderr.getvalue()

    def test_complete_windows_write_one_marker(self):
        result, stderr = self.run_pwsig(b"retail!!")
        self.assertEqual(result, 0, stderr)
        output = self.out.read_text(encoding="utf-8")
        rows = [line for line in output.splitlines() if line.lstrip().startswith("{")]
        self.assertEqual(rows, [self.row])
        self.assertIn("const int pwMarkerCount = 1;\n", output)
        result, stderr = self.run_pwsig(b"retail!!", "--check")
        self.assertEqual(result, 0, stderr)

    def test_incomplete_retail_window_preserves_output_in_both_modes(self):
        # Seed a file that would pass --check if the short slice were accepted.
        result, stderr = self.run_pwsig(b"retail!!")
        self.assertEqual(result, 0, stderr)
        original = self.out.read_bytes()
        for args in ((), ("--check",)):
            with self.subTest(mode=args or "generate"):
                result, stderr = self.run_pwsig(b"retail!", *args)
                self.assertNotEqual(result, 0)
                self.assertIn("PWP_SAMPLE: sample +0x2: incomplete retail window", stderr)
                self.assertEqual(self.out.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
