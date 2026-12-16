"""Synthetic CLI regression tests for the JP layout end marker."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import jp_layout
from test_jp_layout_segment_start import write_fixture


class JpLayoutEndTests(unittest.TestCase):
    def run_layout(self, jp_label, *args):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp)
            write_fixture(
                root, "us", 0, 0x80001000,
                "      - [0x0, rodata]\n      - [0x10, c, mapped]\n",
                [("shared_label", 0x80001010)],
            )
            jp = write_fixture(
                root, "jp", 0, 0x80002000,
                "      - [0x0, rodata]\n",
                [("shared_label", jp_label)],
            )
            before = jp.read_bytes()
            stderr = io.StringIO()
            with (
                patch.object(jp_layout, "ROOT", root),
                patch.object(sys, "argv", ["jp_layout.py", "fixture", "--write", *args]),
                redirect_stdout(io.StringIO()),
                redirect_stderr(stderr),
            ):
                status = jp_layout.main()
            return status, stderr.getvalue(), before, jp.read_bytes()

    def test_manual_start_at_end_is_rejected(self):
        status, stderr, before, after = self.run_layout(0x80002010, "--set", "c:mapped=0x100")
        self.assertEqual(status, 1)
        self.assertEqual(stderr, "0x000100 c mapped: at or beyond JP end 0x000100\n")
        self.assertEqual(after, before)

    def test_label_start_beyond_end_is_rejected(self):
        status, stderr, before, after = self.run_layout(0x80002101)
        self.assertEqual(status, 1)
        self.assertEqual(stderr, "0x000101 c mapped: at or beyond JP end 0x000100\n")
        self.assertEqual(after, before)

    def test_start_immediately_below_end_is_written(self):
        status, stderr, _, after = self.run_layout(0x800020FF)
        self.assertEqual(status, 0)
        self.assertEqual(stderr, "")
        self.assertIn(b"      - [0xFF, c, mapped]", after)
        self.assertTrue(after.endswith(b"  - [0x100]\n"))


if __name__ == "__main__":
    unittest.main()
