#!/usr/bin/env python3
"""Exercise add_c_file with synthetic US and JP configs."""

import io
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from subprocess import CompletedProcess
from unittest.mock import patch

import add_c_file


class SdkTableTest(unittest.TestCase):
    def test_successful_scan_parses_report_rows(self):
        scan = CompletedProcess([], 0, stdout=(
            "scanner report\n"
            "0x80010010 0x80010020 lib obj\n"
            "0x80010020 0x80010030 lib obj\n"
        ), stderr="")
        with patch.object(add_c_file.subprocess, "run", return_value=scan):
            self.assertEqual(add_c_file.sdk_table("us"), {
                ("lib", "obj", 0): (0x80010010, 0x80010020),
                ("lib", "obj", 1): (0x80010020, 0x80010030),
            })


class AddCFileTest(unittest.TestCase):
    def setUp(self):
        temp = self.enterContext(tempfile.TemporaryDirectory(dir=add_c_file.ROOT))
        root = Path(temp)
        self.enterContext(patch.object(add_c_file, "CONFIG_ROOT", root))
        self.us = root / "us" / "main.yaml"
        self.jp = root / "jp" / "main.yaml"
        self.us.parent.mkdir()
        self.jp.parent.mkdir()
        self.us_original = b"      - [0x800, asm]\n      - [0x830, asm]\n"
        self.jp_original = b"      - [0x900, asm]\n      - [0x930, asm]\n"
        self.us.write_bytes(self.us_original)
        self.stdout = self.enterContext(redirect_stdout(io.StringIO()))

    def run_editor(self, us_end="80010020", jp_end="80010120"):
        argv = ["add_c_file.py", "example", "80010010", us_end,
                "--jp", "80010110", jp_end]
        with patch("sys.argv", argv):
            add_c_file.main()

    def assert_edit_fails(self, message):
        with self.assertRaisesRegex(SystemExit, message) as failure:
            self.run_editor()
        self.assertTrue(failure.exception.code)
        self.assertEqual(len(str(failure.exception.code).splitlines()), 1)
        self.assertEqual(self.stdout.getvalue(), "")
        self.assertEqual(self.us.read_bytes(), self.us_original)

    def test_missing_jp_config_leaves_us_unchanged(self):
        self.assert_edit_fails(r"No such file.*jp/main\.yaml")
        self.assertFalse(self.jp.exists())

    def test_failed_jp_scan_leaves_both_configs_unchanged(self):
        self.jp.write_bytes(self.jp_original)
        us_scan = CompletedProcess([], 0, stdout="0x80010010 0x80010020 lib obj\n", stderr="")
        jp_scan = CompletedProcess([], 2, stdout="0x80010110 0x80010120 lib obj\n",
                                   stderr="  missing signature data\n")
        argv = ["add_c_file.py", "psyq/lib/obj", "80010010", "80010020"]
        with (patch("sys.argv", argv),
              patch.object(add_c_file.subprocess, "run", side_effect=[us_scan, jp_scan])):
            with self.assertRaises(SystemExit) as failure:
                add_c_file.main()
        self.assertEqual(failure.exception.code,
                         "jp: PSY-Q scan 0x8003F790-0x8004E948 failed with exit status "
                         "2: missing signature data")
        self.assertEqual(self.stdout.getvalue(), "")
        self.assertEqual(self.us.read_bytes(), self.us_original)
        self.assertEqual(self.jp.read_bytes(), self.jp_original)

    def test_jp_without_text_group_leaves_both_configs_unchanged(self):
        jp_original = b"      - [0x900, rodata]\r\n"
        self.jp.write_bytes(jp_original)
        self.assert_edit_fails(r"jp/main\.yaml: no text-group entry")
        self.assertEqual(self.jp.read_bytes(), jp_original)

    def test_jp_write_failure_restores_us(self):
        self.jp.write_bytes(self.jp_original)
        open_config = Path.open

        def fail_jp_write(path, mode="r", *args, **kwargs):
            if path == self.jp and mode == "wb":
                raise PermissionError("JP config is read-only")
            return open_config(path, mode, *args, **kwargs)

        with patch.object(Path, "open", fail_jp_write):
            self.assert_edit_fails("JP config is read-only")
        self.assertEqual(self.jp.read_bytes(), self.jp_original)

    def test_inserts_boundaries_in_both_configs(self):
        self.jp.write_bytes(self.jp_original)
        self.run_editor()
        self.assertEqual(self.us.read_bytes(), (
            b"      - [0x800, asm]\n"
            b"      - [0x810, c, example]              # 0x80010010\n"
            b"      - [0x820, asm]                     # 0x80010020\n"
            b"      - [0x830, asm]\n"
        ))
        self.assertEqual(self.jp.read_bytes(), (
            b"      - [0x900, asm]\n"
            b"      - [0x910, c, example]              # 0x80010110\n"
            b"      - [0x920, asm]                     # 0x80010120\n"
            b"      - [0x930, asm]\n"
        ))
        self.assertEqual(self.stdout.getvalue(), (
            "us: example at 0x80010010-0x80010020\n"
            "jp: example at 0x80010110-0x80010120\n"
        ))

    def test_existing_end_entries_are_preserved(self):
        self.jp.write_bytes(self.jp_original)
        self.run_editor(us_end="80010030", jp_end="80010130")
        self.assertEqual(self.us.read_bytes(), (
            b"      - [0x800, asm]\n"
            b"      - [0x810, c, example]              # 0x80010010\n"
            b"      - [0x830, asm]\n"
        ))
        self.assertEqual(self.jp.read_bytes(), (
            b"      - [0x900, asm]\n"
            b"      - [0x910, c, example]              # 0x80010110\n"
            b"      - [0x930, asm]\n"
        ))


if __name__ == "__main__":
    unittest.main()
