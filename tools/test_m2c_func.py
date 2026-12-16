#!/usr/bin/env python3
"""Exercise assembly lookup with synthetic labels."""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import m2c_func


class FindAsmTests(unittest.TestCase):
    version = "us"
    module = "synthetic"
    func = "fixture_target"

    def setUp(self):
        root = Path(self.enterContext(TemporaryDirectory(dir=m2c_func.ROOT)))
        self.enterContext(patch.object(m2c_func, "ROOT", root))
        self.base = root / "asm" / self.version / self.module

    def write_asm(self, filename, label):
        path = self.base / filename
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f"glabel {label}\n", encoding="ascii")
        return path

    def test_nested_nonmatchings_takes_precedence(self):
        self.write_asm("c.s", self.func)
        self.write_asm("b.s", self.func)
        nested = self.write_asm(f"nonmatchings/sub/{self.func}.s", self.func)

        self.assertEqual(m2c_func.find_asm(self.version, self.module, self.func), nested)

    def test_first_sorted_chunk_with_exact_label_wins(self):
        self.write_asm("c.s", self.func)
        first_match = self.write_asm("b.s", self.func)
        self.write_asm("a.s", f"{self.func}_longer")

        self.assertEqual(m2c_func.find_asm(self.version, self.module, self.func), first_match)

    def test_prefix_only_label_reports_missing_function(self):
        self.write_asm("a.s", f"{self.func}_longer")

        with self.assertRaises(SystemExit) as raised:
            m2c_func.find_asm(self.version, self.module, self.func)

        message = str(raised.exception.code)
        self.assertIn(self.func, message)
        self.assertIn(str(self.base), message)


if __name__ == '__main__':
    unittest.main()
