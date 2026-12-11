#!/usr/bin/env python3
"""Exercise split_c's CLI with synthetic C and JSON inputs."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOL = Path(__file__).resolve().with_name("split_c.py")
INCLUDE = b'#include "sample.h"\n'
LEADING = b"int leading(void) {\n    return 1;\n}\n"
MIDDLE = b"int middle(void) {\n    return leading();\n}\n"
FINAL = b"int final(void) {\n    return middle();\n}\n"
SOURCE = b"\n".join((INCLUDE, LEADING, MIDDLE, FINAL))


class SplitC(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=Path.cwd(), prefix="split c ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "sample.c"
        self.source.write_bytes(SOURCE)

    def run_cli(self, names, *, bare=False):
        spec = self.root / "split.json"
        spec.write_text(json.dumps({
            "path": self.source.name if bare else str(self.source),
            "parts": [
                {"at": function, "name": name, "header": ""}
                for function, name in zip(("middle", "final"), names)
            ],
        }))
        return subprocess.run(
            [sys.executable, "-B", str(TOOL), spec.name],
            cwd=self.root, capture_output=True, text=True,
        )

    def assert_rejected(self, names, diagnostic):
        result = self.run_cli(names)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(diagnostic, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertEqual(self.source.read_bytes(), SOURCE)
        self.assertCountEqual(self.root.iterdir(), [self.source, self.root / "split.json"])

    def test_duplicate_part_names(self):
        self.assert_rejected(("piece", "piece"), "Duplicate split destination")

    def test_part_named_like_source(self):
        self.assert_rejected(("piece", self.source.stem), "Duplicate split destination")

    def test_invalid_part_names(self):
        for name in ("", "missing/piece", "../piece", r"missing\piece", ".."):
            with self.subTest(name=name):
                self.assert_rejected(("piece", name), "Invalid split destination name")

    def test_bare_input_filename_in_spaced_directory(self):
        result = self.run_cli(("one", "two"), bare=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.source.read_bytes(), INCLUDE + b"\n" + LEADING)
        self.assertEqual(
            (self.root / "one.c").read_bytes(),
            INCLUDE + b"\n/* defined in earlier files */\nint leading(void);\n\n" + MIDDLE,
        )
        self.assertEqual(
            (self.root / "two.c").read_bytes(),
            INCLUDE + b"\n/* defined in earlier files */\nint middle(void);\n\n" + FINAL,
        )
        self.assertEqual(result.stdout, "sample 5 lines\none 8 lines\ntwo 8 lines\n")


if __name__ == "__main__":
    unittest.main()
