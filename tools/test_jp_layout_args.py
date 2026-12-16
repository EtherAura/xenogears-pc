"""Synthetic regression tests for JP layout override arguments."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import jp_layout
from test_jp_layout_segment_start import write_fixture


class JpLayoutArgsTests(unittest.TestCase):
    def test_malformed_overrides_fail_before_layout_file_access(self):
        for token in ("c:row", "c:row=10=20", "crow=10", "c:row:extra=10", "c:row=zz"):
            with self.subTest(token=token):
                stderr = io.StringIO()
                argv = ["jp_layout.py", "fixture", "--write", "--set", "c:row=10", "--set", token]
                with (
                    patch.object(sys, "argv", argv),
                    patch.object(Path, "rglob", side_effect=AssertionError("asm traversal")),
                    patch.object(Path, "open", side_effect=AssertionError("layout file access")),
                    redirect_stderr(stderr),
                    self.assertRaises(SystemExit) as error,
                ):
                    jp_layout.main()
                self.assertEqual(error.exception.code, 2)
                message = stderr.getvalue()
                self.assertIn("usage:", message)
                self.assertIn(f"argument --set: invalid override {token!r}", message)
                self.assertNotIn("Traceback", message)

    def test_empty_name_override_keeps_hex_offset(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp)
            for version in ("us", "jp"):
                write_fixture(root, version, 0, 0x80001000, "      - [0x0, rodata]\n", [])
            stdout = io.StringIO()
            with (
                patch.object(jp_layout, "ROOT", root),
                patch.object(sys, "argv", ["jp_layout.py", "fixture", "--set", "rodata:=20"]),
                redirect_stdout(stdout),
            ):
                self.assertEqual(jp_layout.main(), 0)
            self.assertEqual(stdout.getvalue().split(), ["0x000020", "rodata", "manual"])


if __name__ == "__main__":
    unittest.main()
