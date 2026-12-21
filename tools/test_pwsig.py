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
    row_a = ("PWP_A", "sample", None, 0, pwsig.fnv32(b"A" * 8))
    row_b = ("PWP_B", "sample", None, 8, pwsig.fnv32(b"B" * 8))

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
        return self.run_with_modules(modules, *args)

    def run_with_modules(self, modules, *args):
        images = [str(path) for path in modules if path != self.retail]
        stderr = io.StringIO()
        with (
            mock.patch("sys.argv", ["pwsig.py", *args, *images]),
            mock.patch.object(pwsig.vd, "read_module", side_effect=lambda image, entry, disc: modules[image]),
            contextlib.redirect_stdout(io.StringIO()),
            contextlib.redirect_stderr(stderr),
        ):
            result = pwsig.main()
        return result, stderr.getvalue()

    def run_two_markers(self, *args, include_b=False):
        markers = [("PWP_A", "sample", None, 0x1000), ("PWP_B", "sample", None, 0x1008)]
        modules = {self.retail: bytes(16), self.variant: b"A" * 8 + bytes(8)}
        if include_b:
            modules[self.variant.with_name("second.cue")] = bytes(8) + b"B" * 8
        with mock.patch.object(pwsig, "MARKERS", markers):
            return self.run_with_modules(modules, *args)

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

    def test_missing_part_preserves_complete_table(self):
        original = pwsig.render([self.row_a, self.row_b]).encode("utf-8")
        self.out.write_bytes(original)
        result, stderr = self.run_two_markers()
        self.assertNotEqual(result, 0)
        self.assertIn("PWP_B: in none of the images", stderr)
        self.assertEqual(self.out.read_bytes(), original)

    def test_missing_part_fails_check_even_for_matching_partial_table(self):
        self.out.write_text(pwsig.render([self.row_a]), encoding="utf-8")
        result, stderr = self.run_two_markers("--check")
        self.assertNotEqual(result, 0)
        self.assertIn("PWP_B: in none of the images", stderr)

    def test_complementary_images_write_and_verify_both_markers(self):
        result, stderr = self.run_two_markers(include_b=True)
        self.assertEqual(result, 0, stderr)
        self.assertEqual(self.out.read_text(encoding="utf-8"), pwsig.render([self.row_a, self.row_b]))
        result, stderr = self.run_two_markers("--check", include_b=True)
        self.assertEqual(result, 0, stderr)


if __name__ == "__main__":
    unittest.main()
