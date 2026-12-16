"""Synthetic CLI regression tests for JP layout offset translation."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import jp_layout


def write_fixture(root, version, start, vram, rows, labels):
    config = root / "config" / version / "fixture.yaml"
    config.parent.mkdir(parents=True)
    header = "  - [0x0, header, header]\n" if start else ""
    start_key = f"    start: 0x{start:X}\n" if start is not None else ""
    config.write_text(
        f"segments:\n{header}  - name: fixture\n    type: code\n"
        f"{start_key}    vram: 0x{vram:08X}\n    subsegments:\n"
        f"{rows}  - [0x100]\n"
    )
    asm = root / "work/fullasm" / version / "fixture/asm"
    asm.mkdir(parents=True)
    (asm / "fixture.s").write_text(
        "".join(f"glabel {name}\n/* {address:08X} */\n" for name, address in labels)
    )
    return config


class JpLayoutSegmentStartTests(unittest.TestCase):
    def run_layout(self, root, *args):
        stdout = io.StringIO()
        with (
            patch.object(jp_layout, "ROOT", root),
            patch.object(sys, "argv", ["jp_layout.py", "fixture", "--write", *args]),
            redirect_stdout(stdout),
        ):
            self.assertEqual(jp_layout.main(), 0)
        return [line.split() for line in stdout.getvalue().splitlines()]

    def test_header_bearing_segments(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp)
            write_fixture(
                root, "us", 0x10, 0x80001000,
                "      - [0x10, rodata]\n"
                "      - [0x40, c, mapped]\n"
                "      - [0x60, c, override]\n",
                [("shared_label", 0x80001030), ("unrelated_label", 0x80001040)],
            )
            jp = write_fixture(
                root, "jp", 0x20, 0x80002000,
                "      - [0x20, rodata]\n",
                [("shared_label", 0x80002030), ("unrelated_label", 0x80002070)],
            )
            rows = self.run_layout(root, "--set", "c:override=0x70")
            self.assertEqual(rows[:3], [
                ["0x000020", "rodata"],
                ["0x000050", "c", "mapped", "shared_label"],
                ["0x000070", "c", "override", "manual"],
            ])
            self.assertEqual(
                [line.split() for line in jp.read_text().splitlines() if line.startswith("      -")],
                [
                    ["-", "[0x20,", "rodata]", "#", "0x80002000"],
                    ["-", "[0x50,", "c,", "mapped]", "#", "0x80002030"],
                    ["-", "[0x70,", "c,", "override]", "#", "0x80002050"],
                ],
            )

    def test_zero_starts_with_missing_us_start_key(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp)
            write_fixture(
                root, "us", None, 0x80001000,
                "      - [0x0, rodata]\n      - [0x10, c, mapped]\n",
                [("shared_label", 0x80001010)],
            )
            jp = write_fixture(
                root, "jp", 0, 0x80002000,
                "      - [0x0, rodata]\n",
                [("shared_label", 0x80002030)],
            )
            rows = self.run_layout(root)
            self.assertEqual(rows[:2], [
                ["0x000000", "rodata"],
                ["0x000030", "c", "mapped", "shared_label"],
            ])
            self.assertIn(f"{'      - [0x30, c, mapped]':<48}# 0x80002030\n", jp.read_text())


if __name__ == "__main__":
    unittest.main()
