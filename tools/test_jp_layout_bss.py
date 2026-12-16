"""Synthetic regression for VRAM-only rows in JP layout rewrites."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import yaml

import jp_layout
from test_jp_layout_segment_start import write_fixture


class JpLayoutBssTests(unittest.TestCase):
    def test_report_and_write_with_bss_rows(self):
        jp_bss = (
            "      - {type: .sbss, vram: 0x80002100, name: jp_small, "
            "linker_section_order: .bss}  # keep this comment\n"
            "      - type: .bss\n"
            "        vram: 0x80002200\n"
            "        name: jp_large\n"
            "        align: 16  # keep this too\n"
        )
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp)
            write_fixture(
                root, "us", 0x10, 0x80001000,
                "      - [0x10, rodata]\n"
                "      - [0x30, c, first]\n"
                "      - [0x50, c, second]\n"
                "      - {type: .sbss, vram: 0x80001100, name: us_small}\n"
                "      - {type: .bss, vram: 0x80001200, name: us_large}\n",
                [("first_label", 0x80001020), ("second_label", 0x80001040)],
            )
            jp = write_fixture(
                root, "jp", 0x20, 0x80002000,
                "      - [0x20, rodata]\n" + jp_bss,
                [("first_label", 0x80002060), ("second_label", 0x80002030)],
            )
            original = jp.read_text()
            header, _, end_marker = original.partition("      - [0x20, rodata]\n" + jp_bss)
            expected_rows = (
                f"{'      - [0x20, rodata]':<48}# 0x80002000\n"
                f"{'      - [0x50, c, second]':<48}# 0x80002030\n"
                f"{'      - [0x80, c, first]':<48}# 0x80002060\n"
            )
            with patch.object(jp_layout, "ROOT", root), redirect_stdout(io.StringIO()) as report:
                with patch.object(sys, "argv", ["jp_layout.py", "fixture"]):
                    self.assertEqual(jp_layout.main(), 0)
                self.assertEqual(report.getvalue().split(), [
                    "0x000020", "rodata",
                    "0x000080", "c", "first", "first_label",
                    "0x000050", "c", "second", "second_label",
                ])
                self.assertEqual(jp.read_text(), original)
                with patch.object(sys, "argv", ["jp_layout.py", "fixture", "--write"]):
                    self.assertEqual(jp_layout.main(), 0)
            written = jp.read_text()
            self.assertEqual(written, header + expected_rows + jp_bss + end_marker)
            self.assertEqual(
                yaml.safe_load(written)["segments"][1]["subsegments"],
                [[0x20, "rodata"], [0x50, "c", "second"], [0x80, "c", "first"],
                 {"type": ".sbss", "vram": 0x80002100, "name": "jp_small",
                  "linker_section_order": ".bss"},
                 {"type": ".bss", "vram": 0x80002200, "name": "jp_large", "align": 16}],
            )


if __name__ == "__main__":
    unittest.main()
