"""Host regression tests for the decompilation progress CLI."""

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from subprocess import CompletedProcess
from unittest.mock import call, patch

import progress


class ProgressTests(unittest.TestCase):
    def test_missing_build_directory(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "--json"]
            ), redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            self.assertEqual(json.loads(stdout.getvalue()), {})
            self.assertFalse((root / "build").exists())

    def test_single_region_json(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            us_elf = root / "build/us/alpha.elf"
            jp_elf = root / "build/jp/alpha.elf"
            symbols = {
                us_elf: "1: 00000000 16 FUNC GLOBAL DEFAULT 1 us_func\n",
                jp_elf: "1: 00000000 12 FUNC GLOBAL DEFAULT 1 jp_func\n",
            }
            for elf in symbols:
                elf.parent.mkdir(parents=True)
                elf.touch()
                elf.with_suffix(".ok").touch()

            def readelf(args, **kwargs):
                return CompletedProcess(args, 0, stdout=symbols[Path(args[-1])])

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "jp", "--json"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            report = json.loads(stdout.getvalue())
            self.assertEqual(set(report), {"jp"})
            self.assertIs(report["jp"]["alpha"]["verified"], True)
            self.assertEqual(report["jp"]["alpha"]["code"], 12)
            run.assert_called_once_with(
                [str(progress.READELF), "-sW", str(jp_elf)],
                capture_output=True, text=True, check=True,
            )

    def test_verified_region_totals(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text(
                "alpha:\n  - names: [handwritten_func]\n", encoding="utf-8"
            )

            symbols = {
                root / "build/us/alpha.elf": (
                    "1: 00000000 16 FUNC   GLOBAL DEFAULT 1 c_func\n"
                    "2: 00000010  8 FUNC   GLOBAL DEFAULT 1 handwritten_func\n"
                    "3: 00000010  0 NOTYPE GLOBAL DEFAULT 1 handwritten_func.NON_MATCHING\n"
                    "4: 00000018  8 FUNC   GLOBAL DEFAULT 1 asm_func\n"
                    "5: 00000018  0 NOTYPE GLOBAL DEFAULT 1 asm_func.NON_MATCHING\n"
                    "6: 00000020 32 OBJECT GLOBAL DEFAULT 2 data_object\n"
                ),
                root / "build/us/beta.elf": (
                    "1: 00000000 8 FUNC GLOBAL DEFAULT 1 c_func\n"
                ),
                root / "build/jp/alpha.elf": (
                    "1: 00000000  4 FUNC   GLOBAL DEFAULT 1 c_func\n"
                    "2: 00000004 12 FUNC   GLOBAL DEFAULT 1 asm_func\n"
                    "3: 00000004  0 NOTYPE GLOBAL DEFAULT 1 asm_func.NON_MATCHING\n"
                ),
            }
            for elf in symbols:
                elf.parent.mkdir(parents=True, exist_ok=True)
                elf.touch()
                elf.with_suffix(".ok").touch()
            (root / "build/jp/unverified.elf").touch()

            def readelf(args, **kwargs):
                return CompletedProcess(args, 0, stdout=symbols[Path(args[-1])])

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "us", "jp"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout), redirect_stderr(io.StringIO()):
                self.assertEqual(progress.main(), 0)

            self.assertEqual(
                run.call_args_list,
                [
                    call(
                        [str(progress.READELF), "-sW", str(elf)],
                        capture_output=True, text=True, check=True,
                    )
                    for elf in symbols
                ],
            )
            region_totals = [
                line.split()
                for line in stdout.getvalue().splitlines()
                if line.startswith(("== ", "TOTAL "))
            ]
            self.assertEqual(
                region_totals,
                [
                    ["==", "us", "=="],
                    ["TOTAL", "2/4", "24/40", "60.00%", "80.00%"],
                    ["==", "jp", "=="],
                    ["TOTAL", "1/2", "4/16", "25.00%", "25.00%"],
                ],
            )


if __name__ == "__main__":
    unittest.main()
