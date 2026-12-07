#!/usr/bin/env python3
"""Exercise BSS placement checks with synthetic linker maps and YAML."""

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import check_bss


class CheckBssTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=".")))
        for version, base in (("us", 0x1000), ("jp", 0x2000)):
            (self.root / "config" / version).mkdir(parents=True)
            (self.root / "build" / version).mkdir(parents=True)
            self.write_module(version, "alpha", ".bss", base)
            self.write_module(version, "beta", ".sbss", base + 0x100)

    def map_path(self, version, module):
        return self.root / "build" / version / f"{module}.map"

    def write_module(self, version, module, section, address):
        (self.root / "config" / version / f"{module}.yaml").write_text(
            "segments:\n"
            f"  - name: {module}\n"
            "    subsegments:\n"
            f"      - {{type: {section}, name: state, vram: {address:#x}}}\n",
            encoding="utf-8",
        )
        self.map_path(version, module).write_text(
            f" {section} {address:#010x} 0x4 build/{version}/src/{module}/state.c.o\n",
            encoding="utf-8",
        )

    def run_checker(self, *args):
        output = io.StringIO()
        with (
            mock.patch.object(check_bss, "ROOT", self.root),
            mock.patch.object(sys, "argv", ["check_bss.py", *args]),
            contextlib.redirect_stdout(output),
        ):
            status = check_bss.main()
        return status, output.getvalue().splitlines()

    def test_all_versions_accept_region_specific_placements(self):
        status, lines = self.run_checker()
        self.assertEqual(status, 0)
        self.assertEqual(lines, ["check_bss: 4 modules, every C .sbss/.bss where its yaml puts it"])

    def test_jp_placement_at_us_address_fails_with_another_module_passing(self):
        self.map_path("jp", "alpha").write_text(
            " .bss 0x00001000 0x4 build/jp/src/alpha/state.c.o\n",
            encoding="utf-8",
        )
        status, lines = self.run_checker("jp", "alpha", "beta")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp alpha: alpha/state.c .bss at 0x00001000 (size 0x4): expected 0x00002000",
            "check_bss: 2 modules, 1 problems",
        ])

    def test_jp_same_object_has_distinct_bss_and_sbss_placements(self):
        config_path = self.root / "config" / "jp" / "alpha.yaml"
        with config_path.open("a", encoding="utf-8") as config:
            config.write("      - {type: .sbss, name: state, vram: 0x2010}\n")

        map_path = self.map_path("jp", "alpha")
        bss_row = map_path.read_text(encoding="utf-8")
        sbss_row = " .sbss {} 0x4 build/jp/src/alpha/state.c.o\n"
        map_path.write_text(bss_row + sbss_row.format("0x00002010"), encoding="utf-8")
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 0)
        self.assertEqual(lines, ["check_bss: 1 modules, every C .sbss/.bss where its yaml puts it"])

        map_path.write_text(bss_row + sbss_row.format("0x00002000"), encoding="utf-8")
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp alpha: alpha/state.c .sbss at 0x00002000 (size 0x4): expected 0x00002010",
            "check_bss: 1 modules, 1 problems",
        ])

    def test_jp_data_row_is_ignored_beside_checked_bss_row(self):
        map_path = self.map_path("jp", "alpha")
        data_row = " .data 0x00002400 0x10 build/jp/src/alpha/state.c.o\n"
        bss_row = " .bss {} 0x4 build/jp/src/alpha/state.c.o\n"
        map_path.write_text(data_row + bss_row.format("0x00002000"), encoding="utf-8")
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 0)
        self.assertEqual(lines, ["check_bss: 1 modules, every C .sbss/.bss where its yaml puts it"])

        map_path.write_text(data_row + bss_row.format("0x00002004"), encoding="utf-8")
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp alpha: alpha/state.c .bss at 0x00002004 (size 0x4): expected 0x00002000",
            "check_bss: 1 modules, 1 problems",
        ])

    def test_jp_nonzero_row_without_placement_fails_with_another_module_passing(self):
        with self.map_path("jp", "beta").open("a", encoding="utf-8") as link_map:
            link_map.write(" .sbss 0x00002104 0x4 build/jp/src/beta/extra.c.o\n")
        status, lines = self.run_checker("jp", "alpha", "beta")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp beta: beta/extra.c .sbss at 0x00002104 (size 0x4): no subsegment places it",
            "check_bss: 2 modules, 1 problems",
        ])

    def test_plain_o_row_is_ignored_beside_c_object_row(self):
        with self.map_path("jp", "beta").open("a", encoding="utf-8") as link_map:
            link_map.write(
                " .sbss 0x00002104 0x4 build/jp/src/beta/assembly.o\n"
                " .sbss 0x00002108 0x4 build/jp/src/beta/extra.c.o\n"
            )
        status, lines = self.run_checker("jp", "beta")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp beta: beta/extra.c .sbss at 0x00002108 (size 0x4): no subsegment places it",
            "check_bss: 1 modules, 1 problems",
        ])

    def test_jp_zero_length_sbss_row_without_placement_is_ignored(self):
        map_path = self.map_path("jp", "beta")
        extra_row = " .sbss 0x00002104 {} build/jp/src/beta/extra.c.o\n"
        with map_path.open("a", encoding="utf-8") as link_map:
            link_map.write(extra_row.format("0x0"))
        status, lines = self.run_checker("jp", "beta")
        self.assertEqual(status, 0)
        self.assertEqual(lines, ["check_bss: 1 modules, every C .sbss/.bss where its yaml puts it"])

        map_text = map_path.read_text(encoding="utf-8")
        map_path.write_text(
            map_text.replace(extra_row.format("0x0"), extra_row.format("0x4")),
            encoding="utf-8",
        )
        status, lines = self.run_checker("jp", "beta")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp beta: beta/extra.c .sbss at 0x00002104 (size 0x4): no subsegment places it",
            "check_bss: 1 modules, 1 problems",
        ])

    def test_jp_two_bad_rows_in_one_map_count_two_problems(self):
        with (self.root / "config" / "jp" / "alpha.yaml").open("a", encoding="utf-8") as config:
            config.write("      - {type: .bss, name: ok, vram: 0x2010}\n")
        map_path = self.map_path("jp", "alpha")
        map_path.write_text(
            " .bss 0x00002004 0x4 build/jp/src/alpha/state.c.o\n"
            " .bss 0x00002010 0x4 build/jp/src/alpha/ok.c.o\n"
            " .bss 0x00002020 0x8 build/jp/src/alpha/extra.c.o\n",
            encoding="utf-8",
        )
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp alpha: alpha/state.c .bss at 0x00002004 (size 0x4): expected 0x00002000",
            "jp alpha: alpha/extra.c .bss at 0x00002020 (size 0x8): no subsegment places it",
            "check_bss: 1 modules, 2 problems",
        ])

        map_path.write_text(
            " .bss 0x00002000 0x4 build/jp/src/alpha/state.c.o\n"
            " .bss 0x00002010 0x4 build/jp/src/alpha/ok.c.o\n",
            encoding="utf-8",
        )
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 0)
        self.assertEqual(lines, ["check_bss: 1 modules, every C .sbss/.bss where its yaml puts it"])

    def test_named_module_skips_failing_unselected_map(self):
        self.map_path("jp", "beta").write_text(
            " .sbss 0x00002104 0x4 build/jp/src/beta/state.c.o\n",
            encoding="utf-8",
        )
        status, lines = self.run_checker("jp", "alpha")
        self.assertEqual(status, 0)
        self.assertEqual(lines, ["check_bss: 1 modules, every C .sbss/.bss where its yaml puts it"])

        status, lines = self.run_checker("jp")
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "jp beta: beta/state.c .sbss at 0x00002104 (size 0x4): expected 0x00002100",
            "check_bss: 2 modules, 1 problems",
        ])


if __name__ == "__main__":
    unittest.main()
