#!/usr/bin/env python3
"""Exercise xmodcheck's nm handling and owner selection with temporary module trees."""

import io
import subprocess
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import xmodcheck


class NmHandling(unittest.TestCase):
    def setUp(self):
        repo = Path(xmodcheck.__file__).resolve().parent.parent
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=repo)))
        for directory in ("config/us/symbols", "asm/us/main/data", "build/us", "tools"):
            (self.root / directory).mkdir(parents=True)
        self.elf = self.root / "build/us/main.elf"
        self.elf.touch()
        (self.root / "tools/xmodcheck_allow.txt").touch()
        self.enterContext(patch.object(xmodcheck, "ROOT", self.root))
        self.enterContext(patch.object(
            xmodcheck.pc_link, "module_images", return_value={"main": (0x1000, 0x2000)},
        ))
        self.enterContext(patch("sys.argv", ["xmodcheck.py", "--ver", "us"]))

    def run_check(self, **run_mock):
        output = io.StringIO()
        with patch.object(xmodcheck.subprocess, "run", **run_mock) as run, redirect_stdout(output):
            status = xmodcheck.main()
        run.assert_called_once_with([xmodcheck.NM, str(self.elf)], capture_output=True, text=True)
        return status, output.getvalue()

    def assert_nm_error(self, error, **run_mock):
        status, output = self.run_check(**run_mock)
        self.assertNotEqual(status, 0)
        self.assertEqual(len(output.splitlines()), 1)
        self.assertIn("build/us/main.elf", output)
        self.assertIn(error, output)
        self.assertNotIn("cross-module data references", output)

    def test_nm_nonzero_exit(self):
        error = "file format not recognized"
        result = subprocess.CompletedProcess(
            [], 1, "", f"{error}\nCould not read symbol table\n",
        )
        self.assert_nm_error(error, return_value=result)

    def test_nm_launch_failure(self):
        error = "nm executable missing"
        self.assert_nm_error(error, side_effect=FileNotFoundError(error))

    def test_nm_success_without_cross_module_references(self):
        result = subprocess.CompletedProcess([], 0, "00001000 D local_data\n", "")
        status, output = self.run_check(return_value=result)
        self.assertEqual(status, 0)
        self.assertEqual(
            output,
            "xmodcheck us: 0 cross-module data references, 0 named otherwise, "
            "0 allowed, 0 stale allow entries\n",
        )


class OwnerHosts(unittest.TestCase):
    def setUp(self):
        repo = Path(xmodcheck.__file__).resolve().parent.parent
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=repo)))
        (self.root / "tools").mkdir()
        (self.root / "tools/xmodcheck_allow.txt").touch()
        self.images = {
            "battle": (0x1000, 0x2000),
            "field": (0x1000, 0x2000),
            "field_debug": (0x3000, 0x4000),
        }
        self.rows = {
            "battle": [(0x3020, "A", "old_name")],
            "field_debug": [(0x3020, "D", "new_name")],
        }
        hosts = {"field_debug": "field", "battle_event": "battle"}
        self.enterContext(patch.object(xmodcheck, "ROOT", self.root))
        self.enterContext(patch.dict(xmodcheck.pc_link.SUB_MODULES, hosts, clear=True))
        self.enterContext(patch.object(xmodcheck.pc_link, "module_images", return_value=self.images))
        self.enterContext(patch.object(
            xmodcheck, "nm", side_effect=lambda elf: self.rows.get(elf.stem, []),
        ))

    def assert_references(self, checked, *differences):
        for ver in ("us", "jp"):
            with self.subTest(ver=ver):
                build = self.root / "build" / ver
                build.mkdir(parents=True)
                for mod in self.images:
                    (build / f"{mod}.elf").touch()
                output = io.StringIO()
                with patch("sys.argv", ["xmodcheck.py", "--ver", ver]), redirect_stdout(output):
                    status = xmodcheck.main()
                self.assertEqual(status, len(differences), output.getvalue())
                *lines, summary = output.getvalue().splitlines()
                self.assertEqual([" ".join(line.split()) for line in lines], list(differences))
                self.assertEqual(
                    summary,
                    f"xmodcheck {ver}: {checked} cross-module data references, "
                    f"{len(differences)} named otherwise, 0 allowed, 0 stale allow entries",
                )

    def test_conflicting_owner_host(self):
        self.assert_references(0)

    def test_conflicting_owner_cannot_hide_difference(self):
        self.images["battle_event"] = (0x3000, 0x4000)
        self.rows["battle_event"] = [(0x3020, "D", "new_name")]
        self.rows["field_debug"] = [(0x3020, "D", "old_name")]
        self.assert_references(1, "battle old_name 0x00003020 -> battle_event: new_name")

    def test_matching_owner(self):
        self.images["battle_event"] = (0x3000, 0x4000)
        self.rows["battle_event"] = [(0x3020, "D", "old_name")]
        self.assert_references(1)

    def test_referrer_can_see_its_host_but_not_overlapping_overlays(self):
        self.images["battle_event"] = (0x3000, 0x3800)
        self.rows = {
            "battle_event": [(0x1020, "A", "old_name"), (0x3820, "A", "other")],
            "battle": [(0x1020, "D", "new_name")],
            "field": [(0x1020, "D", "old_name")],
            "field_debug": [(0x3820, "D", "other")],
        }
        self.assert_references(1, "battle_event old_name 0x00001020 -> battle: new_name")


if __name__ == "__main__":
    unittest.main()
