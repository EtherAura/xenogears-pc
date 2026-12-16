"""Synthetic CLI regression tests for zero-based JP overlay layouts."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import jp_layout


JP_PREFIX = (
    "segments:\n"
    "  - [0x0, header, fixture_header] # keep this header\n"
    "  - name: fixture\n"
    "    type: code\n"
    "    start: 0x0\n"
    "    vram: 0x12350000 # JP base\n"
    "    subsegments:\n"
)
JP_SUFFIX = "  - [0x90] # JP end\n\n# Keep this trailer.\n"


class JpLayoutOverlayTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.jp = self.write_config(
            "jp", JP_PREFIX + "      - [0x0, rodata] # 0x11111111\n" + JP_SUFFIX
        )

    def write_config(self, version, contents):
        config = self.root / "config" / version / "fixture.yaml"
        config.parent.mkdir(parents=True)
        config.write_text(contents, encoding="utf-8")
        return config

    def write_us_config(self, rows=""):
        self.write_config(
            "us",
            "segments:\n"
            "  - name: fixture\n"
            "    type: code\n"
            "    vram: 0x12340000\n"
            "    subsegments:\n"
            "      - [0x0, rodata]\n"
            f"{rows}  - [0xA0]\n",
        )

    def write_listing(self, version, labels):
        asm = self.root / "work/fullasm" / version / "fixture/asm"
        asm.mkdir(parents=True)
        (asm / "fixture.s").write_text(
            "".join(f"glabel {name}\n/* {address:08X} */\n" for name, address in labels),
            encoding="utf-8",
        )

    def run_layout(self, *args):
        stdout = io.StringIO()
        stderr = io.StringIO()
        with (
            patch.object(jp_layout, "ROOT", self.root),
            patch.object(sys, "argv", ["jp_layout.py", "fixture", *args]),
            redirect_stdout(stdout),
            redirect_stderr(stderr),
        ):
            status = jp_layout.main()
        return status, [line.split() for line in stdout.getvalue().splitlines()], stderr.getvalue()

    def test_offset_zero_maps_without_listings(self):
        self.write_us_config()
        status, rows, stderr = self.run_layout()
        self.assertEqual(status, 0, stderr)
        self.assertEqual(rows, [["0x000000", "rodata"]])

    def test_report_prints_mapped_rows_without_writing(self):
        self.write_us_config("      - [0x10, c, entry]\n")
        self.write_listing("us", [("shared_entry", 0x12340010)])
        self.write_listing("jp", [("shared_entry", 0x12350030)])
        before = self.jp.read_bytes()

        status, rows, stderr = self.run_layout()

        self.assertEqual(status, 0, stderr)
        self.assertEqual(rows, [
            ["0x000000", "rodata"],
            ["0x000030", "c", "entry", "shared_entry"],
        ])
        self.assertEqual(self.jp.read_bytes(), before)

    def test_missing_jp_label_suppresses_write(self):
        self.write_us_config("      - [0x10, c, entry]\n")
        self.write_listing("us", [("us_entry", 0x12340010)])
        self.write_listing("jp", [("jp_only", 0x12350030)])
        before = self.jp.read_bytes()

        status, rows, stderr = self.run_layout("--write")

        self.assertEqual(status, 1)
        self.assertEqual(stderr, "1 start(s) unmapped\n")
        self.assertEqual(rows[1], ["???", "c", "entry", "US", "0x12340010", "['us_entry']"])
        self.assertEqual(self.jp.read_bytes(), before)

    def test_missing_us_label_suppresses_write(self):
        self.write_us_config("      - [0x10, c, entry]\n")
        self.write_listing("us", [("shared_other", 0x12340020)])
        self.write_listing("jp", [("shared_other", 0x12350030)])
        before = self.jp.read_bytes()

        status, rows, stderr = self.run_layout("--write")

        self.assertEqual(status, 1)
        self.assertEqual(stderr, "1 start(s) unmapped\n")
        self.assertEqual(rows[1], ["???", "c", "entry", "US", "0x12340010", "no", "label"])
        self.assertEqual(self.jp.read_bytes(), before)

    def test_unnamed_override_writes_rows_in_jp_order(self):
        self.write_us_config(
            "      - [0x10, c, first]\n"
            "      - [0x20, c]\n"
            "      - [0x30, c, last]\n"
        )
        self.write_listing("us", [("shared_first", 0x12340010), ("shared_last", 0x12340030)])
        self.write_listing("jp", [("shared_last", 0x12350010), ("shared_first", 0x12350040)])

        status, rows, stderr = self.run_layout("--write", "--set", "c:=0x20")

        self.assertEqual(status, 0, stderr)
        self.assertEqual(rows[2], ["0x000020", "c", "manual"])
        expected_rows = (
            f"{'      - [0x0, rodata]':<48}# 0x12350000\n"
            f"{'      - [0x10, c, last]':<48}# 0x12350010\n"
            f"{'      - [0x20, c]':<48}# 0x12350020\n"
            f"{'      - [0x40, c, first]':<48}# 0x12350040\n"
        )
        self.assertEqual(self.jp.read_bytes(), (JP_PREFIX + expected_rows + JP_SUFFIX).encode())


if __name__ == "__main__":
    unittest.main()
